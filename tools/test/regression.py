"""Catch lost behavior while functions are modernized (Docs\\MODERNIZATION.md).

  python tools\\test\\regression.py check [--config Debug]     run the tests and scenario replays against the baseline
  python tools\\test\\regression.py record [--config Debug]    replace that configuration's baseline with a passing run
  python tools\\test\\regression.py record --config both      record Debug and Release together, for a replay change
                                                              that both configurations make (they must still agree)
  python tools\\test\\regression.py static                     no build needed: every baseline test still exists in source
  python tools\\test\\regression.py coverage                   measure what the tests and replays execute, per function,
                                                              from a clean instrumented build whose warnings refresh
                                                              the hazard ledger's compiler rows

Checks and recordings use the selected configuration for non-corpus tests and replays, and Release for corpus
preservation. Build both Debug and Release before a Debug check. All cases and assertion floors are still required.

tools\\test\\regression_baseline.json holds test names, the assertion total and per-window hashes of each replay's frame
state: no disc data. Replays request snapshots (--trace-frames) and step the frame counter (--fixed-frame-ticks),
the wall-clock input to the AI's randomness.
Recording is a reviewed change: its diff is the list of behavior someone chose to give up.
"""
from __future__ import annotations

import argparse
import csv
import functools
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
from dataclasses import dataclass, field
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "ledger"))
import gates  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
BASELINE = ROOT / "tools" / "test" / "regression_baseline.json"
TESTS = ROOT / "Native" / "Tests" / "src"
# Extracted action catalog (disc-derived, not committed); replays already need the extracted data.
ACTION_CATALOG = ROOT / "Native" / "data" / "catalogs" / "battle" / "actions.csv"


@dataclass(frozen=True)
class Scenario:
    path: str
    frames: int
    presses: str = ""  # CombatLab --press schedule: the controller actions of the replay
    effects: tuple[int, ...] = ()  # effect packages the replay must request, so a missed input cannot pass silently


SCENARIOS = {
    "silver_wolves": Scenario("tools/test/scenarios/silver_wolves.json", 2400),
    "first_lever_room": Scenario("tools/test/scenarios/first_lever_room.json", 900),
    # #216: real effects started through the game's own controls. A weapon attack on the wolves.
    "effect_attack": Scenario("tools/test/scenarios/silver_wolves.json", 900, "140:Circle,180:Circle,400:Circle",
                              (1,)),
    # Triangle, Magic, the second spell class, the first spell, cast on Ashley.
    "effect_spell": Scenario("tools/test/scenarios/effect_spell.json", 900,
                             "150:Triangle,210:Circle,270:Down,310:Circle,370:Circle,430:Circle,490:Circle", (43,)),
    # L2+Up opens the consumable shortcut; the first item is used on Ashley.
    "effect_item": Scenario("tools/test/scenarios/effect_item.json", 700,
                            "150:L2,152:L2,154:L2,156:L2,158:L2+Up,160:L2+Up,240:Circle,300:Circle,360:Circle",
                            (171,)),
    # Event 68 requests its effect from the script (play_actor_effect); no input.
    "effect_event": Scenario("tools/test/scenarios/effect_event.json", 900, effects=(239,)),
}
# Odd, because the AI masks its random state with a power of two; an even step would freeze the low bits.
FIXED_FRAME_TICKS = "7"
WINDOW_FRAMES = 100
VOLATILE_FIELDS = {"elapsed_us", "sequence"}
HASH_CHARACTERS = 16
TEST_TIMEOUT_SECONDS = 1800
# Catch2 test specs that together select every case once: the cases without extracted data, the model and room
# corpus cases, and the other corpus cases (#561, #590).
TEST_PARTS = ("~[extract]", "[extract][content-models],[extract][mpd]", "[extract]~[content-models]~[mpd]")
REPLAY_TIMEOUT_SECONDS = 600
COVERAGE_CONFIG = "Debug"
COVERAGE_PROJECTS = [r"Native\Tests\VS.Tests.vcxproj", r"Native\Tools\CombatLab\VS.CombatLab.vcxproj"]


@dataclass(frozen=True)
class Problem:
    rule: str
    subject: str
    message: str


@dataclass
class TestRun:
    passed: set[str] = field(default_factory=set)
    failed: set[str] = field(default_factory=set)
    skipped: set[str] = field(default_factory=set)
    assertions: int = 0


def parse_report(text: str) -> TestRun:
    root = ET.fromstring(text)
    run = TestRun()
    for case in root.findall("TestCase"):
        result = case.find("OverallResult")
        name = case.attrib["name"]
        if result is None or result.attrib.get("success") != "true":
            run.failed.add(name)
        elif int(result.attrib.get("skips", "0")) > 0:
            run.skipped.add(name)
        else:
            run.passed.add(name)
    total = root.find("OverallResults")
    run.assertions = int(total.attrib["successes"]) if total is not None else 0
    return run


def compare_tests(baseline: dict, run: TestRun) -> list[Problem]:
    problems = [Problem("test-failed", name, "test failed") for name in sorted(run.failed)]
    for name in baseline["cases"]:
        if name in run.skipped:
            problems.append(Problem("test-skipped", name, "skipped, so it no longer protects this behavior"))
        elif name not in run.passed and name not in run.failed:
            problems.append(Problem("test-lost", name, "in the baseline but no longer in the test run"))
    if run.assertions < baseline["assertions"]:
        problems.append(Problem(
            "assertions-reduced", "total", f"{run.assertions:,} assertions, baseline {baseline['assertions']:,}"))
    return problems


def declared_tests(directory: Path) -> set[str]:
    names: set[str] = set()
    for path in directory.rglob("*.cpp"):
        code = gates.strip_source(path.read_text(encoding="utf-8-sig", errors="replace"), keep_strings=True)
        names |= {gates.test_case_name(match) for match in gates.TEST_CASE.findall(code)}
    return names


def compare_source(baseline: dict, directory: Path) -> list[Problem]:
    declared = declared_tests(directory)
    return [
        Problem("test-lost", name, "in the baseline but no test declares it")
        for name in baseline["cases"]
        if name not in declared and name.rsplit(" - ", 1)[0] not in declared
    ]


def legacy_cursor(cursor: dict | None) -> dict:
    """Event-script cursors were buffer-relative pc/script_base_delta values; other regions only had allocation
    distances, so they keep their canonical location. Since #202 a cursor is an instruction index of its region's
    typed program, which takes the place of the byte offset."""
    if not cursor or not cursor["mounted"]:
        return {"pc": 0}
    if cursor["region"] == "event_script":
        return {"pc": cursor["index"], "script_base_delta": cursor["index"]}
    return {"cursor": cursor}


@functools.cache
def action_numbers() -> dict[str, int]:
    """Semantic action identity -> original action number, from the extracted catalog's import mapping."""
    if not ACTION_CATALOG.is_file():
        raise FileNotFoundError(f"{ACTION_CATALOG} is needed to map learned action identities (extract the disc)")
    with ACTION_CATALOG.open(encoding="utf-8", newline="") as stream:
        return {row["id"]: int(row["legacy_id"]) for row in csv.DictReader(stream) if row.get("legacy_id")}


def legacy_learned_actions(learned: list) -> list:
    """Since #646 the trace lists unlocked action identities; before, the original numbers in ascending order.
    Native-only identities have no number and stay as names, after the numbered actions."""
    if not any(isinstance(action, str) for action in learned):
        return learned
    numbers = action_numbers()
    numbered = [numbers.get(action, action) if isinstance(action, str) else action for action in learned]
    return sorted(a for a in numbered if isinstance(a, int)) + sorted(a for a in numbered if isinstance(a, str))


def canonical_frame(frame: dict) -> dict:
    """Map script cursors, camera label repairs and learned action identities to the existing fingerprint schema."""
    data = frame.get("data", {})
    if isinstance(data.get("learned_actions"), list):
        data["learned_actions"] = legacy_learned_actions(data["learned_actions"])
    scene = data.get("scene", {})
    event = scene.get("event")
    if isinstance(event, dict):
        for thread in event.get("threads", []):
            if "cursor" in thread:
                thread.update(legacy_cursor(thread.pop("cursor")))
    camera = scene.get("camera")
    if isinstance(camera, dict):
        for current, legacy in (("turn", "delta_yaw"), ("target_yaw", "delta_pitch"),
                                ("turn_speed", "delta_distance")):
            if current in camera:
                value = camera.pop(current)
                if legacy in camera and (camera[legacy] != value or type(camera[legacy]) is not type(value)):
                    raise ValueError(f"Conflicting camera trace fields: {current} and {legacy}")
                camera[legacy] = value
    return frame


def requested_effects(record: dict) -> set[int]:
    effects = record.get("data", {}).get("scene", {}).get("effects")
    if not isinstance(effects, dict):
        return set()
    return {effects[key] for key in ("request", "secondary_request") if isinstance(effects.get(key), int)}


def fingerprint(text: str) -> dict:
    """Hash each window of per-tick game state; wall-clock fields and non-frame records do not count. The effect
    packages requested while an effect instance plays are listed in the clear, so a diff names them."""
    frames = 0
    windows: list[str] = []
    effects: set[int] = set()
    digest = hashlib.sha256()
    for line in text.splitlines():
        try:
            record = json.loads(line)
        except json.JSONDecodeError:
            continue
        if record.get("category") != "frame":
            continue
        effects |= requested_effects(record)
        kept = canonical_frame({key: value for key, value in record.items() if key not in VOLATILE_FIELDS})
        digest.update(json.dumps(kept, sort_keys=True, separators=(",", ":")).encode())
        frames += 1
        if frames % WINDOW_FRAMES == 0:
            windows.append(digest.hexdigest()[:HASH_CHARACTERS])
            digest = hashlib.sha256()
    if frames % WINDOW_FRAMES:
        windows.append(digest.hexdigest()[:HASH_CHARACTERS])
    return {"effects": sorted(effects), "frames": frames, "windows": windows}


def missing_effects(name: str, scenario: Scenario, actual: dict) -> list[Problem]:
    """A replay whose inputs no longer reach its effect still plays deterministically; this names the lost effect."""
    return [Problem("replay-effect-missing", name, f"effect {effect} was never requested")
            for effect in scenario.effects if effect not in actual.get("effects", [])]


def compare_replay(name: str, baseline: dict, actual: dict) -> list[Problem]:
    problems = []
    if actual["frames"] != baseline["frames"]:
        problems.append(Problem("replay-frames", name, f"{actual['frames']} frames, baseline {baseline['frames']}"))
    for index, (expected, found) in enumerate(zip(baseline["windows"], actual["windows"], strict=False)):
        if expected != found:
            start = index * WINDOW_FRAMES
            problems.append(Problem(
                "replay-diverged", name, f"game state first differs in frames {start}-{start + WINDOW_FRAMES - 1}"))
            break
    return problems


def compare_configurations(replays: dict) -> list[Problem]:
    """Debug and Release must play the same, so a difference is a build-specific value or a real defect."""
    if len(replays) < 2:
        return []
    first, *others = sorted(replays)
    return [
        Problem("replay-configurations-differ", name, f"{first} and {other} differ")
        for other in others for name in sorted(replays[first].keys() & replays[other].keys())
        if replays[first][name] != replays[other][name]
    ]


def run_tests(executable: Path, corpus_executable: Path | None = None) -> TestRun:
    """Each part runs as its own process, so each has the whole time limit (#561, #590)."""
    run = TestRun()
    for index, spec in enumerate(TEST_PARTS):
        binary = corpus_executable if index > 0 and corpus_executable is not None else executable
        part = run_test_part(binary, spec)
        run.passed |= part.passed
        run.failed |= part.failed
        run.skipped |= part.skipped
        run.assertions += part.assertions
    return run


def preserve_test_failure(directory: Path, command: list[str], returncode: int | None, reason: str) -> Path:
    failures = ROOT / "build" / "regression-failures"
    failures.mkdir(parents=True, exist_ok=True)
    kept = Path(tempfile.mkdtemp(prefix=f"{Path(command[0]).stem}-", dir=failures))
    for name in ("tests.xml", "console.log"):
        source = directory / name
        if source.is_file():
            shutil.copyfile(source, kept / name)
    (kept / "failure.json").write_text(
        json.dumps({"command": command, "returncode": returncode, "reason": reason}, indent=2) + "\n",
        encoding="utf-8",
    )
    return kept


def run_test_part(executable: Path, spec: str) -> TestRun:
    label = f"{executable} {spec}"
    print(f"Running {label}", flush=True)
    with tempfile.TemporaryDirectory() as directory:
        temporary = Path(directory)
        report = temporary / "tests.xml"
        command = [str(executable), spec, "--reporter", "xml", "--out", str(report)]
        try:
            with (temporary / "console.log").open("w", encoding="utf-8") as console:
                result = subprocess.run(
                    command, cwd=ROOT, check=False, timeout=TEST_TIMEOUT_SECONDS,
                    stdout=console, stderr=subprocess.STDOUT,
                )
        except subprocess.TimeoutExpired:
            reason = f"ran past {TEST_TIMEOUT_SECONDS // 60} minutes"
            kept = preserve_test_failure(temporary, command, None, reason)
            raise SystemExit(f"{label} {reason}; diagnostics: {kept}") from None
        status = f"exited {result.returncode} (0x{result.returncode & 0xFFFFFFFF:08X})"
        if not report.is_file():
            kept = preserve_test_failure(temporary, command, result.returncode, "no test report")
            raise SystemExit(f"{label} {status} with no test report; diagnostics: {kept}")
        try:
            run = parse_report(report.read_text(encoding="utf-8", errors="replace"))
        except (ET.ParseError, ValueError) as error:
            kept = preserve_test_failure(temporary, command, result.returncode, f"invalid test report: {error}")
            raise SystemExit(f"{label} {status} with an invalid test report; diagnostics: {kept}") from None
        if result.returncode and (not run.failed or not 0 <= result.returncode <= 255):
            reason = "passing test report" if not run.failed else "unexpected native process status"
            kept = preserve_test_failure(temporary, command, result.returncode, reason)
            raise SystemExit(f"{label} {status} with a {reason}; diagnostics: {kept}")
        if run.failed:
            kept = preserve_test_failure(temporary, command, result.returncode, "test assertions failed")
            print(f"{label} failed tests; diagnostics: {kept}", flush=True)
        return run


@dataclass(frozen=True)
class Replay:
    fingerprint: dict
    directory: Path
    owned: bool  # only this replay could have created the directory, so it may be deleted


def replay_command(executable: Path, scenario: Scenario) -> list[str]:
    command = [str(executable), "--scenario", str(ROOT / scenario.path), "--start", "--scripted", "--frames",
               str(scenario.frames), "--fixed-frame-ticks", FIXED_FRAME_TICKS, "--trace-frames"]
    return command + ["--press", scenario.presses] if scenario.presses else command


def run_replay(executable: Path, scenario: Scenario) -> Replay:
    runs = executable.parent / "combat-lab" / "runs"
    before = set(runs.iterdir()) if runs.is_dir() else set()
    completed = subprocess.run(
        replay_command(executable, scenario),
        cwd=ROOT, check=False, timeout=REPLAY_TIMEOUT_SECONDS, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
    )
    created = sorted(set(runs.iterdir()) - before) if runs.is_dir() else []
    if completed.returncode != 0 or not created:
        kept = f"; run kept at {created[-1]}" if created else ""
        raise SystemExit(f"{scenario.path}: {executable.name} exited {completed.returncode}{kept}")
    directory = created[-1]
    owned = len(created) == 1 and is_replay_run(directory, scenario.frames)
    return Replay(fingerprint((directory / "events.jsonl").read_text(encoding="utf-8", errors="replace")), directory,
                  owned)


def is_replay_run(directory: Path, frames: int) -> bool:
    """The manifest of a scripted replay: no device input, scripts or sequence, and exactly the requested frames."""
    try:
        manifest = json.loads((directory / "manifest.json").read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return False
    return (manifest.get("frames") == frames and manifest.get("scripts") == 0 and not manifest.get("sequence")
            and manifest.get("devices") is False)


def discard(replay: Replay) -> None:
    """A matching replay leaves nothing to diagnose (#339); a run this replay may not own is never deleted."""
    if replay.owned:
        shutil.rmtree(replay.directory)
    else:
        print(f"kept {replay.directory}: not provably this replay's run")


def kept(problems: list[Problem], *replays: Replay) -> list[Problem]:
    where = " and ".join(str(replay.directory) for replay in replays)
    return [Problem(problem.rule, problem.subject, f"{problem.message}; run kept at {where}") for problem in problems]


def read_baseline() -> dict:
    return json.loads(BASELINE.read_text(encoding="utf-8")) if BASELINE.is_file() else {"tests": {}, "replays": {}}


def write_baseline(baseline: dict) -> None:
    BASELINE.write_text(json.dumps(baseline, indent=1, sort_keys=True) + "\n", encoding="utf-8")


def build_directory(config: str) -> Path:
    return ROOT / "build" / config


def check(config: str) -> list[Problem]:
    baseline = read_baseline()
    if not baseline["tests"]:
        return [Problem("baseline-missing", str(BASELINE), "run regression.py record")]
    directory = build_directory(config)
    run = run_tests(directory / "VS.Tests.exe", build_directory("Release") / "VS.Tests.exe")
    print(f"{config} non-corpus + Release corpus: {len(run.passed):,} passed, "
          f"{len(run.failed)} failed, {len(run.skipped)} skipped, "
          f"{run.assertions:,} assertions")
    problems = compare_tests(baseline["tests"], run)
    replays = baseline["replays"].get(config, {})
    for name, scenario in SCENARIOS.items():
        if name not in replays:
            problems.append(Problem("baseline-missing", name, f"no {config} replay baseline"))
            continue
        replay = run_replay(directory / "VS.CombatLab.exe", scenario)
        found = compare_replay(name, replays[name], replay.fingerprint) + missing_effects(
            name, scenario, replay.fingerprint)
        print(f"{config} replay {name}: {replay.fingerprint['frames']} frames, "
              f"{'differs' if found else 'matches baseline'}")
        if found:
            problems += kept(found, replay)
        else:
            discard(replay)
    return problems


def record(configs: list[str]) -> list[Problem]:
    """Nothing is written unless every configuration passes, replays twice identically and agrees with the others."""
    baseline = read_baseline()
    for config in configs:
        directory = build_directory(config)
        run = run_tests(directory / "VS.Tests.exe", build_directory("Release") / "VS.Tests.exe")
        if run.failed:
            return [Problem("test-failed", name, "a failing run cannot become the baseline")
                    for name in sorted(run.failed)]
        baseline["tests"] = {"cases": sorted(run.passed | run.skipped), "assertions": run.assertions}
        replays = baseline["replays"].setdefault(config, {})
        for name, scenario in SCENARIOS.items():
            first = run_replay(directory / "VS.CombatLab.exe", scenario)
            second = run_replay(directory / "VS.CombatLab.exe", scenario)
            repeat = compare_replay(name, first.fingerprint, second.fingerprint)
            if repeat:
                return kept([Problem("replay-unstable", name, f"two identical runs differ: {repeat[0].message}")],
                            first, second)
            discard(second)
            missing = missing_effects(name, scenario, first.fingerprint)
            if missing:
                return kept(missing, first)
            discard(first)
            replays[name] = first.fingerprint
        print(f"{config} non-corpus + Release corpus: {len(baseline['tests']['cases']):,} tests, "
              f"{run.assertions:,} assertions, "
              f"{len(replays)} replays")
    differences = compare_configurations(baseline["replays"])
    if differences:
        return differences
    write_baseline(baseline)
    print(f"recorded {' and '.join(configs)}")
    return []


def tool(name: str) -> str:
    return subprocess.run(
        [os.path.expandvars(r"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"), "-latest", "-products",
         "*", "-find", rf"VC\Tools\Llvm\x64\bin\{name}"],
        capture_output=True, text=True, check=True,
    ).stdout.splitlines()[0]


def msbuild() -> str:
    return subprocess.run(
        [os.path.expandvars(r"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"), "-latest", "-products",
         "*", "-requires", "Microsoft.Component.MSBuild", "-find", r"MSBuild\**\Bin\MSBuild.exe"],
        capture_output=True, text=True, check=True,
    ).stdout.splitlines()[0]


def executed(row: dict[str, str]) -> bool:
    return "yes" in (row["tests_execute"], row["replay_execute"])


def coverage_losses(before: list[dict[str, str]], after: list[dict[str, str]]) -> list[Problem]:
    """A function that ran before and runs no longer: its behavior can now change unnoticed."""
    previous = {row["id"]: row for row in before}
    return [
        Problem("coverage-lost", row["id"], "executed at the last measurement, not now")
        for row in after
        if row["id"] in previous and executed(previous[row["id"]]) and not executed(row)
    ]


def export_coverage(directory: Path, name: str, raw: Path, objects: list[Path]) -> Path:
    merged = directory / f"{name}.profdata"
    subprocess.run([tool("llvm-profdata.exe"), "merge", "-sparse", str(raw), "-o", str(merged)], check=True)
    output = directory / f"{name}.json"
    command = [tool("llvm-cov.exe"), "export", "--format=text", "--skip-expansions", f"-instr-profile={merged}",
               str(objects[0]), *[f"-object={item}" for item in objects[1:]]]
    with output.open("w", encoding="utf-8") as stream:
        subprocess.run(command, check=True, stdout=stream)
    return output


def coverage_builds(msbuild_path: str) -> list[list[str]]:
    """Clean every coverage project, then build them all. An incremental build logs warnings only for the files it
    recompiles, and the hazard refresh replaces every compiler row from this log (#469)."""
    common = ["/m", "/restore", "/nologo", "/v:minimal", f"/p:Configuration={COVERAGE_CONFIG}", "/p:Platform=x64",
              "/p:VSCoverage=true"]
    return [[msbuild_path, project, f"/t:{target}", *common]
            for target in ("Clean", "Build") for project in COVERAGE_PROJECTS]


def coverage() -> list[Problem]:
    directory = ROOT / "build" / "Coverage"
    ledger = ROOT / "Docs" / "ledgers" / "MODERNIZATION_LEDGER.csv"
    before = gates.read_csv(ledger)
    directory.mkdir(parents=True, exist_ok=True)
    log = directory / "build.log"
    with log.open("w", encoding="utf-8") as stream:
        for command in coverage_builds(msbuild()):
            subprocess.run(command, cwd=ROOT, check=True, stdout=stream, stderr=subprocess.STDOUT)
    objects = [directory / "VS.Tests.exe", directory / "VS.CombatLab.exe"]
    environment = dict(os.environ)
    raw_tests = directory / "tests.profraw"
    raw_replays = directory / "replays-%p.profraw"
    subprocess.run(
        [str(objects[0]), "--reporter", "xml", "--out", str(directory / "coverage-tests.xml")], cwd=ROOT, check=False,
        env={**environment, "LLVM_PROFILE_FILE": str(raw_tests)}, timeout=TEST_TIMEOUT_SECONDS * 3,
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
    )
    for scenario in SCENARIOS.values():
        subprocess.run(
            replay_command(objects[1], scenario),
            cwd=ROOT, check=False, env={**environment, "LLVM_PROFILE_FILE": str(raw_replays)},
            timeout=REPLAY_TIMEOUT_SECONDS * 3, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )
    tests = export_coverage(directory, "tests", raw_tests, objects)
    replays = export_coverage(directory, "replays", directory / "replays-*.profraw", objects)
    subprocess.run(
        [sys.executable, str(ROOT / "tools" / "ledger" / "modernization.py"), "--sync", "--coverage", str(tests),
         "--replay-coverage", str(replays)],
        cwd=ROOT, check=True,
    )
    subprocess.run(
        [sys.executable, str(ROOT / "tools" / "ledger" / "hazards.py"), "--sync", "--compiler-log", str(log)],
        cwd=ROOT, check=True,
    )
    return coverage_losses(before, gates.read_csv(ledger))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("command", choices=["check", "record", "static", "coverage"])
    parser.add_argument("--config", default="Debug", choices=["Debug", "Release", "both"])
    arguments = parser.parse_args()
    configs = ["Debug", "Release"] if arguments.config == "both" else [arguments.config]
    if arguments.command == "check":
        problems = [problem for config in configs for problem in check(config)]
    elif arguments.command == "record":
        problems = record(configs)
    elif arguments.command == "coverage":
        problems = coverage()
    else:
        baseline = read_baseline()["tests"]
        problems = compare_source(baseline, TESTS) if baseline else [Problem("baseline-missing", str(BASELINE), "")]
    for problem in problems:
        print(f"{problem.rule}: {problem.subject}: {problem.message}")
    print(f"{len(problems)} regressions")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
