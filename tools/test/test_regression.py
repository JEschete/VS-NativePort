"""Synthetic controls for the behavior-loss check; no build, disc data or live baseline."""

from __future__ import annotations

import itertools
import json
import re
import sys
import tempfile
import types
import unittest
from collections.abc import Mapping
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
import regression  # noqa: E402

REPORT = """<?xml version="1.0" encoding="UTF-8"?>
<Catch2TestRun name="VS.Tests.exe">
  <TestCase name="alpha" tags="[a]"><OverallResult success="true" skips="0"/></TestCase>
  <TestCase name="beta" tags="[b]"><OverallResult success="{beta}" skips="{skips}"/></TestCase>
  <OverallResults successes="{assertions}" failures="0" expectedFailures="0" skips="0"/>
</Catch2TestRun>
"""


def report(beta: str = "true", skips: str = "0", assertions: str = "100") -> str:
    return REPORT.format(beta=beta, skips=skips, assertions=assertions)


def frame(tick: int, hp: int = 50) -> str:
    return json.dumps({
        "sequence": tick * 3, "tick": tick, "elapsed_us": tick * 7919 + 13, "category": "frame",
        "data": {"actors": [{"slot": 0, "hp": hp}]},
    })


def trace(frames: int, change_at: int | None = None) -> str:
    lines = [json.dumps({"sequence": 0, "tick": 0, "elapsed_us": 5, "category": "session.begin", "data": {}})]
    lines += [frame(tick, 49 if change_at is not None and tick >= change_at else 50) for tick in range(frames)]
    return "\n".join(lines) + "\n"


class ReportTests(unittest.TestCase):
    def test_parse_reads_every_case_and_the_run_total(self) -> None:
        result = regression.parse_report(report())
        self.assertEqual(result.passed, {"alpha", "beta"})
        self.assertEqual(result.failed, set())
        self.assertEqual(result.assertions, 100)

    def test_parse_separates_failed_and_skipped_cases(self) -> None:
        self.assertEqual(regression.parse_report(report(beta="false")).failed, {"beta"})
        self.assertEqual(regression.parse_report(report(skips="1")).skipped, {"beta"})


class TestPartTests(unittest.TestCase):
    """The test parts run as separate processes, each with the whole time limit (#561, #590)."""

    def setUp(self) -> None:
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)
        root = mock.patch.object(regression, "ROOT", self.root)
        root.start()
        self.addCleanup(root.stop)

    @staticmethod
    def part_report(index: int, beta: str = "true") -> str:
        """A report whose cases only part `index` holds."""
        text = report(beta=beta, assertions=str(10 + index))
        return text.replace('"alpha"', f'"alpha{index}"').replace('"beta"', f'"beta{index}"')

    @staticmethod
    def fake_run(reports: Mapping[str, str | None], calls: list[tuple[str, int]], returncode: int = 0):
        """Stands in for VS.Tests.exe: each test spec writes its report, or runs past the limit when it has none."""
        def run(command: list[str], **kwargs) -> types.SimpleNamespace:
            calls.append((command[1], kwargs["timeout"]))
            text = reports[command[1]]
            if text is None:
                raise regression.subprocess.TimeoutExpired(command, kwargs["timeout"])
            Path(command[command.index("--out") + 1]).write_text(text, encoding="utf-8")
            if kwargs["stdout"] != regression.subprocess.DEVNULL:
                kwargs["stdout"].write("native diagnostic output\n")
            return types.SimpleNamespace(returncode=returncode)

        return mock.patch.object(regression.subprocess, "run", run)

    def test_every_part_runs_and_merges_into_one_run(self) -> None:
        parts = regression.TEST_PARTS
        last = len(parts) - 1
        reports = {spec: self.part_report(index, "false" if index == last else "true")
                   for index, spec in enumerate(parts)}
        calls: list[tuple[str, int]] = []
        with self.fake_run(reports, calls):
            run = regression.run_tests(Path("VS.Tests.exe"))
        limit = regression.TEST_TIMEOUT_SECONDS
        self.assertEqual(calls, [(spec, limit) for spec in parts])
        cases = {f"{case}{index}" for index in range(len(parts)) for case in ("alpha", "beta")}
        self.assertEqual(run.passed, cases - {f"beta{last}"})
        self.assertEqual(run.failed, {f"beta{last}"})
        self.assertEqual(run.assertions, sum(10 + index for index in range(len(parts))))

    def test_corpus_binary_does_not_replace_the_selected_native_configuration(self) -> None:
        debug = self.root / "Debug" / "VS.Tests.exe"
        release = self.root / "Release" / "VS.Tests.exe"
        with mock.patch.object(regression, "run_test_part", return_value=regression.TestRun()) as run:
            regression.run_tests(debug, release)
        native, *corpus = regression.TEST_PARTS
        self.assertEqual(run.call_args_list, [mock.call(debug, native)] +
                         [mock.call(release, spec) for spec in corpus])

    def test_a_part_past_the_time_limit_is_named(self) -> None:
        *finished, late = regression.TEST_PARTS
        reports: dict[str, str | None] = {spec: report() for spec in finished}
        reports[late] = None
        with self.fake_run(reports, []), \
                self.assertRaisesRegex(SystemExit, rf"^VS\.Tests\.exe {re.escape(late)} ran past 30 minutes; diagnostics:"):
            regression.run_tests(Path("VS.Tests.exe"))

    def test_crashed_part_retains_partial_xml_console_and_exit_status(self) -> None:
        partial = '<Catch2TestRun rng-seed="17"><TestCase name="last native case">'
        with self.fake_run({"[native]": partial}, [], 0xC0000374), \
                self.assertRaisesRegex(SystemExit, r"0xC0000374.*diagnostics:"):
            regression.run_test_part(Path("VS.Tests.exe"), "[native]")
        kept = list((self.root / "build" / "regression-failures").iterdir())
        self.assertEqual(len(kept), 1)
        self.assertEqual((kept[0] / "tests.xml").read_text(encoding="utf-8"), partial)
        self.assertIn("native diagnostic output", (kept[0] / "console.log").read_text(encoding="utf-8"))
        metadata = json.loads((kept[0] / "failure.json").read_text(encoding="utf-8"))
        self.assertEqual(metadata["returncode"], 0xC0000374)
        self.assertEqual(metadata["command"][:2], ["VS.Tests.exe", "[native]"])

    def test_passing_xml_cannot_hide_a_nonzero_native_exit(self) -> None:
        with self.fake_run({"[native]": report()}, [], 1), \
                self.assertRaisesRegex(SystemExit, r"exited 1 .*passing test report"):
            regression.run_test_part(Path("VS.Tests.exe"), "[native]")

    def test_assertion_failures_still_reach_the_regression_comparison(self) -> None:
        with self.fake_run({"[native]": report(beta="false")}, [], 1):
            result = regression.run_test_part(Path("VS.Tests.exe"), "[native]")
        self.assertEqual(result.failed, {"beta"})
        self.assertEqual(result.passed, {"alpha"})

    def test_zero_exit_with_incomplete_xml_is_not_success(self) -> None:
        with self.fake_run({"[native]": "<Catch2TestRun>"}, []), \
                self.assertRaisesRegex(SystemExit, r"exited 0 .*invalid test report"):
            regression.run_test_part(Path("VS.Tests.exe"), "[native]")

    def test_success_leaves_no_persistent_diagnostics(self) -> None:
        with self.fake_run({"[native]": report()}, []):
            result = regression.run_test_part(Path("VS.Tests.exe"), "[native]")
        self.assertEqual(result.passed, {"alpha", "beta"})
        self.assertFalse((self.root / "build" / "regression-failures").exists())


class CompareTests(unittest.TestCase):
    baseline = {"cases": ["alpha", "beta"], "assertions": 100}

    def rules(self, text: str) -> set[str]:
        return {problem.rule for problem in regression.compare_tests(self.baseline, regression.parse_report(text))}

    def test_an_equal_run_is_clean(self) -> None:
        self.assertEqual(self.rules(report()), set())

    def test_a_new_test_and_more_assertions_are_clean(self) -> None:
        text = report(assertions="150").replace(
            "<OverallResults", '<TestCase name="gamma"><OverallResult success="true" skips="0"/></TestCase>'
            "<OverallResults", 1)
        self.assertEqual(self.rules(text), set())

    def test_a_removed_test_is_lost(self) -> None:
        text = report().replace('name="beta"', 'name="renamed"')
        self.assertIn("test-lost", self.rules(text))

    def test_a_failed_test_is_reported(self) -> None:
        self.assertIn("test-failed", self.rules(report(beta="false")))

    def test_a_skipped_test_does_not_count_as_passing(self) -> None:
        self.assertIn("test-skipped", self.rules(report(skips="1")))

    def test_fewer_assertions_are_reported(self) -> None:
        self.assertIn("assertions-reduced", self.rules(report(assertions="99")))


class StaticTests(unittest.TestCase):
    def test_a_test_missing_from_source_is_lost(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            tests = Path(directory)
            (tests / "A.cpp").write_text('TEST_CASE("alpha", "[a]") {}\nTEST_CASE("be" "ta") {}\n', encoding="utf-8")
            self.assertEqual(regression.compare_source({"cases": ["alpha", "beta"]}, tests), [])
            lost = regression.compare_source({"cases": ["alpha", "gone"]}, tests)
            self.assertEqual([problem.subject for problem in lost], ["gone"])

    def test_a_template_case_matches_by_its_declared_name(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            tests = Path(directory)
            (tests / "A.cpp").write_text('TEMPLATE_TEST_CASE("sized", "[a]", int) {}\n', encoding="utf-8")
            self.assertEqual(regression.compare_source({"cases": ["sized - int"]}, tests), [])


class CoverageLossTests(unittest.TestCase):
    @staticmethod
    def row(identifier: str, tests: str, replays: str = "no") -> dict[str, str]:
        return {"id": identifier, "tests_execute": tests, "replay_execute": replays}

    def test_code_no_longer_executed_is_reported(self) -> None:
        losses = regression.coverage_losses([self.row("F1", "yes")], [self.row("F1", "no")])
        self.assertEqual([(loss.rule, loss.subject) for loss in losses], [("coverage-lost", "F1")])

    def test_code_still_reached_by_the_other_source_is_clean(self) -> None:
        self.assertEqual(regression.coverage_losses([self.row("F1", "yes")], [self.row("F1", "no", "yes")]), [])

    def test_gaining_or_first_measuring_coverage_is_clean(self) -> None:
        self.assertEqual(regression.coverage_losses([self.row("F1", "no")], [self.row("F1", "yes")]), [])
        self.assertEqual(regression.coverage_losses([self.row("F1", "", "")], [self.row("F1", "no")]), [])

    def test_a_removed_row_is_not_a_coverage_loss(self) -> None:
        self.assertEqual(regression.coverage_losses([self.row("F1", "yes")], []), [])

    def test_every_coverage_project_is_cleaned_before_any_is_built(self) -> None:
        # The hazard refresh replaces every compiler row from this log, so it must hold the whole warning set (#469).
        commands = regression.coverage_builds("msbuild")
        targets = [(command[1], command[2]) for command in commands]
        cleaned = [index for index, (_project, target) in enumerate(targets) if target == "/t:Clean"]
        built = [index for index, (_project, target) in enumerate(targets) if target == "/t:Build"]
        self.assertEqual([targets[index][0] for index in cleaned], regression.COVERAGE_PROJECTS)
        self.assertEqual([targets[index][0] for index in built], regression.COVERAGE_PROJECTS)
        self.assertLess(max(cleaned), min(built))
        self.assertTrue(all("/p:VSCoverage=true" in command for command in commands))


class ReplayTests(unittest.TestCase):
    def test_fingerprint_ignores_wall_clock_and_sequence_fields(self) -> None:
        other = trace(250).replace('"elapsed_us": 7932', '"elapsed_us": 1').replace('"sequence": 3,', '"sequence": 9,')
        self.assertNotEqual(trace(250), other)
        self.assertEqual(regression.fingerprint(trace(250)), regression.fingerprint(other))

    def test_fingerprint_has_one_hash_per_window_including_the_tail(self) -> None:
        result = regression.fingerprint(trace(250))
        self.assertEqual(result["frames"], 250)
        self.assertEqual(len(result["windows"]), 3)

    def test_fingerprint_ignores_non_frame_records(self) -> None:
        extra = trace(120) + json.dumps({"tick": 5, "category": "engine", "elapsed_us": 1, "data": {"x": 1}}) + "\n"
        self.assertEqual(regression.fingerprint(trace(120)), regression.fingerprint(extra))

    def test_a_state_change_names_its_first_window(self) -> None:
        baseline = regression.fingerprint(trace(350))
        changed = regression.fingerprint(trace(350, change_at=215))
        problems = regression.compare_replay("wolves", baseline, changed)
        self.assertEqual([problem.rule for problem in problems], ["replay-diverged"])
        self.assertIn("200", problems[0].message)

    def test_a_shorter_run_is_reported(self) -> None:
        problems = regression.compare_replay("wolves", regression.fingerprint(trace(350)), regression.fingerprint(trace(200)))
        self.assertIn("replay-frames", {problem.rule for problem in problems})

    def test_an_identical_run_is_clean(self) -> None:
        fingerprint = regression.fingerprint(trace(350))
        self.assertEqual(regression.compare_replay("wolves", fingerprint, fingerprint), [])

    @staticmethod
    def effect_trace(*requests: tuple[int | None, int | None]) -> str:
        frames = [{"tick": tick, "category": "frame",
                   "data": {"scene": {"effects": {"busy": 1, "request": primary, "secondary_request": secondary}}}}
                  for tick, (primary, secondary) in enumerate(requests)]
        return "".join(json.dumps(frame) + "\n" for frame in frames)

    def test_requested_effects_of_both_queues_are_listed(self) -> None:
        result = regression.fingerprint(self.effect_trace((43, 56), (None, None), (43, 1)))
        self.assertEqual(result["effects"], [1, 43, 56])

    def test_a_replay_that_misses_its_effect_is_reported(self) -> None:
        scenario = regression.Scenario("spell.json", 3, "150:Triangle", (43,))
        played = regression.fingerprint(self.effect_trace((43, 56)))
        missed = regression.fingerprint(self.effect_trace((None, None), (171, 56)))
        self.assertEqual(regression.missing_effects("spell", scenario, played), [])
        self.assertEqual([problem.rule for problem in regression.missing_effects("spell", scenario, missed)],
                         ["replay-effect-missing"])

    def test_controller_actions_reach_the_replay_command(self) -> None:
        pressed = regression.replay_command(Path("lab.exe"), regression.Scenario("a.json", 9, "150:Triangle"))
        self.assertEqual(pressed[-2:], ["--press", "150:Triangle"])
        self.assertNotIn("--press", regression.replay_command(Path("lab.exe"), regression.Scenario("a.json", 9)))

    @staticmethod
    def event_trace(*cursors: dict | None) -> str:
        threads = [{"thread": index, "cursor": cursor} for index, cursor in enumerate(cursors)]
        return json.dumps({"tick": 1, "category": "frame", "data": {"scene": {"event": {"threads": threads}}}}) + "\n"

    @staticmethod
    def cursor(region: str = "event_script", index: int = 16, generation: int = 3, mounted: bool = True) -> dict:
        return {"region": region, "index": index, "generation": generation, "mounted": mounted}

    def test_event_script_cursors_keep_existing_fingerprints(self) -> None:
        # Before canonical cursors, a thread recorded its pc relative to the event-script buffer.
        legacy = {"tick": 1, "category": "frame", "data": {"scene": {"event": {"threads": [
            {"thread": 0, "pc": 16, "script_base_delta": 16}, {"thread": 1, "pc": 0}, {"thread": 2, "pc": 0}]}}}}
        expected = regression.fingerprint(json.dumps(legacy) + "\n")
        self.assertEqual(expected["windows"], ["b116e8eec004f54f"])
        self.assertEqual(regression.fingerprint(
            self.event_trace(self.cursor(), None, self.cursor(mounted=False))), expected)

    def test_a_script_at_another_position_changes_its_fingerprint(self) -> None:
        self.assertNotEqual(regression.fingerprint(self.event_trace(self.cursor(index=16))),
                            regression.fingerprint(self.event_trace(self.cursor(index=24))))

    def test_cursors_in_other_regions_keep_their_location(self) -> None:
        subroutine = regression.fingerprint(self.event_trace(self.cursor(region="subroutine")))
        self.assertNotEqual(subroutine, regression.fingerprint(self.event_trace(self.cursor())))
        self.assertNotEqual(subroutine, regression.fingerprint(self.event_trace(self.cursor("subroutine", 24))))
        self.assertNotEqual(subroutine, regression.fingerprint(self.event_trace(self.cursor("subroutine", 16, 4))))

    @staticmethod
    def camera_trace(camera: dict) -> str:
        return json.dumps({"tick": 42, "category": "frame", "data": {"scene": {"camera": camera}}}) + "\n"

    def test_camera_label_repairs_preserve_existing_fingerprints(self) -> None:
        old = {"delta_yaw": 2, "delta_pitch": 1234, "delta_distance": 31}
        new = {"turn": 2, "target_yaw": 1234, "turn_speed": 31}
        expected = regression.fingerprint(self.camera_trace(old))
        self.assertEqual(expected["windows"], ["43ab91d563b7d83e"])
        self.assertEqual(regression.fingerprint(self.camera_trace(new)), expected)
        self.assertEqual(regression.fingerprint(self.camera_trace(old | new)), expected)

    def test_camera_value_changes_still_change_fingerprints(self) -> None:
        old = {"delta_yaw": 2, "delta_pitch": 1234, "delta_distance": 31}
        new = {"turn": 2, "target_yaw": 1234, "turn_speed": 31}
        expected = regression.fingerprint(self.camera_trace(old))
        for name, value in new.items():
            with self.subTest(field=name):
                changed = new | {name: value + 1}
                self.assertNotEqual(regression.fingerprint(self.camera_trace(changed)), expected)

    def test_conflicting_camera_labels_are_reported(self) -> None:
        for old, new in (("delta_yaw", "turn"), ("delta_pitch", "target_yaw"),
                         ("delta_distance", "turn_speed")):
            with self.subTest(field=new), self.assertRaisesRegex(ValueError, "Conflicting camera trace fields"):
                regression.fingerprint(self.camera_trace({old: 1, new: 2}))

    @staticmethod
    def learned_trace(learned: list) -> str:
        return json.dumps({"tick": 3, "category": "frame", "data": {"learned_actions": learned}}) + "\n"

    def test_learned_action_identities_keep_existing_fingerprints(self) -> None:
        numbers = {"action.normal": 1, "action.pincer": 2, "action.heal": 43}
        with mock.patch.object(regression, "action_numbers", return_value=numbers):
            expected = regression.fingerprint(self.learned_trace([1, 2, 43]))
            self.assertEqual(regression.fingerprint(
                self.learned_trace(["action.heal", "action.normal", "action.pincer"])), expected)
            self.assertNotEqual(regression.fingerprint(self.learned_trace(["action.normal", "action.heal"])), expected)
            self.assertNotEqual(regression.fingerprint(
                self.learned_trace(["action.normal", "action.pincer", "action.heal", "action.authored"])), expected)

    def test_learned_action_identities_need_the_extracted_catalog(self) -> None:
        regression.action_numbers.cache_clear()
        self.addCleanup(regression.action_numbers.cache_clear)
        with mock.patch.object(regression, "ACTION_CATALOG", Path(tempfile.gettempdir()) / "missing-actions.csv"), \
                self.assertRaisesRegex(FileNotFoundError, "learned action identities"):
            regression.fingerprint(self.learned_trace(["action.normal"]))

    def test_configurations_that_disagree_are_reported(self) -> None:
        same = regression.fingerprint(trace(120))
        other = regression.fingerprint(trace(120, change_at=50))
        self.assertEqual(regression.compare_configurations({"Debug": {"w": same}, "Release": {"w": same}}), [])
        problems = regression.compare_configurations({"Debug": {"w": same}, "Release": {"w": other}})
        self.assertEqual([problem.rule for problem in problems], ["replay-configurations-differ"])

    def test_a_configuration_not_yet_recorded_is_not_a_difference(self) -> None:
        same = regression.fingerprint(trace(120))
        self.assertEqual(regression.compare_configurations({"Debug": {"w": same}}), [])

    def test_a_truncated_last_line_is_ignored(self) -> None:
        text = trace(120) + '{"tick": 120, "category": "fra'
        self.assertEqual(regression.fingerprint(text), regression.fingerprint(trace(120)))


REPLAY_MANIFEST = {"frames": 120, "scripts": 0, "sequence": "", "devices": False, "speed": 1}


class ReplayRunTests(unittest.TestCase):
    """#339: a matching replay deletes its Combat Lab run; anything to diagnose, or not provably its own, stays."""

    def setUp(self) -> None:
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.build = Path(folder.name) / "Debug"
        self.runs = self.build / "combat-lab" / "runs"
        self.runs.mkdir(parents=True)
        self.interactive = self.make_run("interactive", trace(120), REPLAY_MANIFEST | {"devices": True})
        self.counter = 0
        for target, value in (("build_directory", lambda config: self.build),
                              ("SCENARIOS", {"w": regression.Scenario("w.json", 120)}),
                              ("run_tests", lambda executable, corpus_executable=None:
                               regression.parse_report(report()))):
            patcher = mock.patch.object(regression, target, value)
            patcher.start()
            self.addCleanup(patcher.stop)
        printer = mock.patch("builtins.print")
        printer.start()
        self.addCleanup(printer.stop)

    def make_run(self, name: str, events: str, manifest: dict) -> Path:
        directory = self.runs / name
        directory.mkdir()
        (directory / "events.jsonl").write_text(events, encoding="utf-8")
        (directory / "manifest.json").write_text(json.dumps(manifest), encoding="utf-8")
        return directory

    def combat_lab(self, *events: str, manifest: dict = REPLAY_MANIFEST, runs: int = 1, code: int = 0):
        """Stands in for VS.CombatLab.exe: each launch writes `runs` run directories with the next trace."""
        traces = itertools.cycle(events)

        def run(command: list[str], **kwargs) -> types.SimpleNamespace:
            self.assertIn("--trace-frames", command)
            text = next(traces)
            for _ in range(runs):
                self.counter += 1
                self.make_run(f"run-{self.counter}", text, manifest)
            return types.SimpleNamespace(returncode=code)

        return mock.patch.object(regression.subprocess, "run", run)

    def baseline(self, events: str):
        return mock.patch.object(regression, "read_baseline", lambda: {
            "tests": {"cases": ["alpha", "beta"], "assertions": 100},
            "replays": {"Debug": {"w": regression.fingerprint(events)}}})

    def remaining(self) -> list[str]:
        return sorted(path.name for path in self.runs.iterdir())

    def test_a_matching_replay_deletes_its_run(self) -> None:
        with self.baseline(trace(120)), self.combat_lab(trace(120)):
            self.assertEqual(regression.check("Debug"), [])
        self.assertEqual(self.remaining(), ["interactive"])

    def test_debug_check_selects_release_corpus(self) -> None:
        with self.baseline(trace(120)), self.combat_lab(trace(120)), \
                mock.patch.object(regression, "build_directory", lambda config: self.build.parent / config), \
                mock.patch.object(regression, "run_tests", return_value=regression.parse_report(report())) as tests:
            self.assertEqual(regression.check("Debug"), [])
        tests.assert_called_once_with(self.build / "VS.Tests.exe", self.build.parent / "Release" / "VS.Tests.exe")

    def test_a_differing_replay_keeps_and_cites_its_run(self) -> None:
        with self.baseline(trace(120)), self.combat_lab(trace(120, change_at=50)):
            problems = regression.check("Debug")
        self.assertEqual([problem.rule for problem in problems], ["replay-diverged"])
        self.assertIn(f"run kept at {self.runs / 'run-1'}", problems[0].message)
        self.assertEqual(self.remaining(), ["interactive", "run-1"])

    def test_a_run_that_is_not_a_scripted_replay_is_never_deleted(self) -> None:
        for manifest in (REPLAY_MANIFEST | {"devices": True}, REPLAY_MANIFEST | {"scripts": 1},
                         REPLAY_MANIFEST | {"sequence": "s.json"}, REPLAY_MANIFEST | {"frames": 999}):
            with self.baseline(trace(120)), self.combat_lab(trace(120), manifest=manifest):
                self.assertEqual(regression.check("Debug"), [])
        self.assertEqual(len(self.remaining()), 5)

    def test_two_new_runs_are_never_deleted(self) -> None:
        with self.baseline(trace(120)), self.combat_lab(trace(120), runs=2):
            self.assertEqual(regression.check("Debug"), [])
        self.assertEqual(self.remaining(), ["interactive", "run-1", "run-2"])

    def test_a_failed_replay_cites_its_run(self) -> None:
        with self.baseline(trace(120)), self.combat_lab(trace(120), code=3), \
                self.assertRaisesRegex(SystemExit, "exited 3; run kept at .*run-1"):
            regression.check("Debug")
        self.assertEqual(self.remaining(), ["interactive", "run-1"])

    def test_record_deletes_a_stable_pair_and_keeps_an_unstable_one(self) -> None:
        with self.baseline(trace(120)), self.combat_lab(trace(120)), \
                mock.patch.object(regression, "write_baseline") as write:
            self.assertEqual(regression.record(["Debug"]), [])
        write.assert_called_once()
        self.assertEqual(self.remaining(), ["interactive"])

        with self.baseline(trace(120)), self.combat_lab(trace(120), trace(120, change_at=50)):
            problems = regression.record(["Debug"])
        self.assertEqual([problem.rule for problem in problems], ["replay-unstable"])
        self.assertIn(f"run kept at {self.runs / 'run-3'} and {self.runs / 'run-4'}", problems[0].message)
        self.assertEqual(self.remaining(), ["interactive", "run-3", "run-4"])

    def test_record_refuses_a_replay_that_misses_its_effect(self) -> None:
        with self.baseline(trace(120)), self.combat_lab(trace(120)), \
                mock.patch.object(regression, "SCENARIOS", {"w": regression.Scenario("w.json", 120, "9:Circle", (43,))}), \
                mock.patch.object(regression, "write_baseline") as write:
            problems = regression.record(["Debug"])
        self.assertEqual([problem.rule for problem in problems], ["replay-effect-missing"])
        write.assert_not_called()
        self.assertIn(f"run kept at {self.runs / 'run-1'}", problems[0].message)
        self.assertEqual(self.remaining(), ["interactive", "run-1"])

    def test_a_replay_change_both_configurations_make_is_recorded_together(self) -> None:
        old = regression.fingerprint(trace(120))
        both = {"tests": {"cases": ["alpha", "beta"], "assertions": 100},
                "replays": {"Debug": {"w": old}, "Release": {"w": old}}}
        with mock.patch.object(regression, "read_baseline", lambda: json.loads(json.dumps(both))), \
                self.combat_lab(trace(120, change_at=50)), \
                mock.patch.object(regression, "write_baseline") as write:
            problems = regression.record(["Debug"])
            self.assertEqual([problem.rule for problem in problems], ["replay-configurations-differ"])
            write.assert_not_called()
            self.assertEqual(regression.record(["Debug", "Release"]), [])
        written = write.call_args.args[0]["replays"]
        self.assertEqual(written["Debug"], written["Release"])
        self.assertNotEqual(written["Debug"]["w"], old)


if __name__ == "__main__":
    unittest.main()
