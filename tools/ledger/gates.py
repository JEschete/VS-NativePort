"""Report the separately tracked native-port gates (#46) and reject inconsistent ledgers.

  python tools\\ledger\\gates.py                 write build\\quality\\gates.{json,md} and gates-rows.csv
  python tools\\ledger\\gates.py --check         the same, then exit 1 on any gate violation
  python tools\\ledger\\gates.py --sync          refresh machine-checked ledger columns and the summary block

Ownership, C++ promotion, quality, behavior verification and compatibility retirement are independent: no gate reads
another gate's pass as evidence. Every claim is re-verified from the ledgers, the generated project files and the source
on each run; a stored marker is not a fresh build or test run. Reports never touch tools\\lint\\baseline.json.
"""
from __future__ import annotations

import argparse
import csv
import io
import json
import os
import re
import sys
import xml.etree.ElementTree as ET
from collections import Counter, defaultdict, deque
from collections.abc import Callable
from dataclasses import asdict, dataclass, field
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "lint"))
from quality import RETIRING_NATIVE  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
SOURCE_SUFFIXES = {".c", ".cpp"}
# The owner's rule (2026-10-31): the port is C++. The disc's original C and assembly stay under resources\ as reference.
FORBIDDEN_SUFFIXES = {".c", ".s", ".asm"}
INLINE_ASSEMBLY = re.compile(r"\b(?:__asm__|__asm|_asm|asm)\b\s*(?:volatile\s*)?[({]|\b(?:__asm|_asm)\b\s+\w")
# Options that relax a strict compile: the retired copied-code property, plain char made unsigned, C/MS dialect
# semantics (wrapping overflow, kept null checks, falling off a function, non-finite loops) and demoted errors.
RELAXED_OPTION = re.compile(
    r"\$\(VSCopiedCOptions\)|(?<!\S)/J(?!\S)|-funsigned-char|-fwrapv|-fno-strict-overflow|-fno-delete-null-pointer-checks"
    r"|-fno-strict-return|-fno-finite-loops|-fms-extensions|-Wno-error|/permissive(?!-)")
NATIVE_SUFFIXES = SOURCE_SUFFIXES | {".h", ".hpp", ".inl"}

COPIED_VALUES = {"", "x", "stub", "retired"}
STATUS_VALUES = {"", "wip", "x"}
VERIFIED_VALUES = {"", "x"}
CLAIM_VALUES = {"", "x"}

# Plan §8.2, one column per step. Machine steps are measured and synchronized; the others stay explicit reviewed claims.
STEPS = ["source_cpp", "vs_namespace", "typed_interface", "no_bridge", "strict_clean", "behavior_evidence"]
MACHINE_STEPS = {"source_cpp", "vs_namespace", "strict_clean"}
PROMOTION_FIELDS = ["id", "path", *STEPS, "evidence", "reviewed", "notes"]
VERIFY_FIELDS = ["record", "ids", "kind", "references", "revision", "configurations", "command", "dirty",
                 "expected", "outcome", "limits", "notes"]
BRIDGE_FIELDS = ["ec", "path", "kind"]
SLICE_FIELDS = ["slice", "ids", "old_bridges", "ec", "before", "after", "before_revision", "evidence", "notes"]

VERIFY_KINDS = {"unit-test", "replay", "reference-capture", "device", "visual", "output"}
BOTH_CONFIGURATIONS_KINDS = {"unit-test", "replay"}
CONFIGURATIONS = {"Debug", "Release"}
CHECKABLE_REFERENCES = {"test", "replay", "capture"}
CONTEXT_REFERENCES = {"issue", "ci", "commit"}
# Names and headers of deleted compatibility bridges, with the issue that deleted them; code may not bring them back.
RETIRED_BRIDGE_TOKENS = dict.fromkeys((
    "SpuRegisters", "SpuWrite", "SpuRead", "SpuSetTransferStartAddr", "SpuSetTransferCallback",
    "SpuTransferCallbackProc", "SpuStart", "SpuSetNoiseClock", "SpuSetReverb", "SpuGetVoiceEnvelope",
    "SpuSetCommonMasterVolume", "SpuSetReverbModeType", "SpuSetReverbModeDepth", "SpuGetReverbModeType",
    "SsUtReverbOn", "SsUtReverbOff", "SpuVolume", "kSpuRegisterBytes", "kSpuRamBytes", "kSpuMallocRecordSize",
    "spuRam", "legacySpuEvent", "legacySpuFlushBytes", "kLegacySpuFlushByteCount", "legacySpuAllocatorTable",
    "legacySpuAllocationTable", "legacySpuTransferBusy", "LegacyCommandArguments", "LegacyBankStreamState",
    "bankChunkHeader", "kChunkHeaderWords",
), "#253")
RETIRED_BRIDGE_TOKENS.update(dict.fromkeys((
    "LegacyControllerPort", "controllerPorts", "releasedButtons", "buttonHeldFrames", "stickPosBuf",
    "buttonRepeat", "previousButtons", "buttonsPressed", "buttonsState",
), "#489"))
RETIRED_BRIDGE_TOKENS.update(dict.fromkeys((
    "ActionDefinition", "ActionDefinitionTable", "ActionDefinitionAt", "actionDefinitions",
    "nativeActionDefinitions", "BuildActionTable", "ActionHitParams", "actionEffectMediators",
    "ActionEffectMediatorTable",
), "#647"))
RETIRED_BRIDGE_INCLUDES = {
    "Legacy/Audio/LibSpu.hpp": "#253", "Audio/Legacy.hpp": "#253",
    "Input/ControllerLiveState.hpp": "#489", "Input/Controllers.hpp": "#489", "Input/Buttons.hpp": "#489",
    "Battle/ActionTable.hpp": "#647",
}

LEGACY_SIGNATURE_TYPES = re.compile(r"\b(?:u_char|u_short|u_int|u_long|ushort|uint|quad)\b|\bvoid\s*\*")
SIGNATURE_TOKEN = re.compile(r"[A-Za-z_]\w*|::|&&|\S")
# A type word before the last identifier means that identifier is still part of the type: `const quad`.
TYPE_PREFIX_WORDS = {"const", "volatile", "struct", "class", "union", "enum", "typename", "signed", "unsigned", "::"}
REVISION = re.compile(r"^[0-9a-f]{7,40}$")
SUMMARY_BEGIN = "<!-- gates:begin (generated by tools/ledger/gates.py --sync) -->"
SUMMARY_END = "<!-- gates:end -->"

SOURCE_TOKEN = re.compile(
    r'//[^\n]*|/\*.*?\*/|R"(?P<delim>\w*)\(.*?\)(?P=delim)"|"(?:[^"\\\n]|\\.)*"|\'(?:[^\'\\\n]|\\.)\'', re.S)
INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*[<"]([^">]+)[">]', re.M)
PREPROCESSOR_LINE = re.compile(r"^[ \t]*#(?:[^\n]*\\\n)*[^\n]*", re.M)
IDENTIFIER = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
TEST_CASE = re.compile(r'\b(?:TEMPLATE_)?TEST_CASE\s*\(\s*((?:"(?:[^"\\]|\\.)*"\s*)+)')
STRING_LITERAL = re.compile(r'"((?:[^"\\]|\\.)*)"')
QUALIFIED_NAME = re.compile(r"((?:::)?[A-Za-z_]\w*(?:::~?[A-Za-z_]\w*)*)\s*$")
# Expression keywords and unbraced control statements are not callees (#338, #354).
# Redundant parentheses around a returned call (`return (Foo(a));`) still forward.
FORWARD_CALL = re.compile(
    r"^\s*(?:return\b\s*)?\(*\s*"
    r"((?:::)?(?!(?:if|for|while|switch|return|sizeof|alignof|decltype|noexcept|typeid)\b)"
    r"[A-Za-z_][\w:]*)\s*\(.*\)\s*;\s*$", re.S)
LOCAL_TYPE = re.compile(r"\b(?:class|struct)\s+([A-Za-z_]\w*)\s*(?:final\s*)?(?::[^;{}()]*)?\{")
# A body that only logs (Core/Log.hpp) implements the function; it forwards no behavior.
LOGGING_CALL = re.compile(r"^Log(?:Trace|Debug|Info|Warn|Error)$")
# tools\naming\trace_queue.py CITATION; that module loads libclang, so it is not imported. Its refresh only updates
# a citation that starts the notes (#471).
NATIVE_CITATION = re.compile(r"native-refs:(?P<use>[\w-]+);source:native:[^;]+:\d+")


@dataclass(frozen=True)
class Issue:
    gate: str
    rule: str
    subject: str
    message: str


@dataclass(frozen=True)
class Definition:
    qualified: str
    signature: str
    body: str
    c_linkage: bool


@dataclass
class Report:
    issues: list[Issue] = field(default_factory=list)
    ownership_states: dict[str, str] = field(default_factory=dict)
    ownership_counts: dict[str, int] = field(default_factory=dict)
    row_status: dict[str, dict[str, str]] = field(default_factory=dict)
    status_counts: dict[str, dict[str, int]] = field(default_factory=dict)
    derived_cpp: dict[str, str] = field(default_factory=dict)
    promotion_inventory: dict = field(default_factory=dict)
    source_classes: dict[str, dict] = field(default_factory=dict)
    class_counts: dict[str, int] = field(default_factory=dict)
    behavior: dict = field(default_factory=dict)
    bridge_consumers: dict[str, dict] = field(default_factory=dict)
    legacy_consumers: dict[str, dict] = field(default_factory=dict)
    slices: list[dict] = field(default_factory=list)

    def add(self, gate: str, rule: str, subject: str, message: str) -> None:
        self.issues.append(Issue(gate, rule, subject, message))


class Workspace:
    """Every gate input, rooted so synthetic fixtures use the same paths as the repository."""

    def __init__(self, root: Path = ROOT) -> None:
        self.root = Path(root)
        ledgers = self.root / "Docs" / "ledgers"
        self.catalog = ledgers / "FUNCTION_CATALOG.csv"
        self.data_ledger = ledgers / "DATA_LEDGER.csv"
        self.type_ledger = ledgers / "TYPE_LEDGER.csv"
        self.field_ledger = ledgers / "FIELD_LEDGER.csv"
        self.promotion = ledgers / "CPP_PROMOTION.csv"
        self.verify = ledgers / "VERIFY_LEDGER.csv"
        self.bridges = ledgers / "EC_BRIDGES.csv"
        self.slices = ledgers / "GATE_SLICES.csv"
        self.summary = ledgers / "SUMMARY.md"
        self.owned = self.root / "tools" / "port" / "owned.csv"
        self.manifest = self.root / "tools" / "port" / "copy_manifest.json"
        self.relaxed_sources = self.root / "tools" / "port" / "relaxed_sources.txt"
        self.baseline = self.root / "tools" / "lint" / "baseline.json"
        self.native = self.root / "Native"
        self.props = self.root / "Directory.Build.props"


def read_csv(path: Path) -> list[dict[str, str]]:
    if not path.is_file():
        return []
    with path.open(encoding="utf-8-sig", newline="") as stream:
        rows = list(csv.DictReader(stream))
    # DictReader files surplus fields under None and fills missing ones with
    # None; either means an unquoted comma or a lost field (#508).
    for line, row in enumerate(rows, 2):
        if None in row or None in row.values():
            identifier = next(iter(row.values()), "")
            raise SystemExit(f"{path.name}: row {identifier} (record {line}) has a field count that differs from the header")
    return rows


def read_tracker(path: Path) -> str:
    """A tracker document with LF line endings, whatever the checkout wrote."""
    return path.read_bytes().decode("utf-8").replace("\r\n", "\n")


def replace_tracker_block(current: str, begin: str, end: str, block: str) -> str:
    """`current` with its generated block, between the `begin` and `end` markers, replaced by `block`."""
    start = current.find(begin)
    finish = current.find(end)
    if start < 0 or finish < 0:
        raise SystemExit(f"tracker has no {begin!r} block")
    return f"{current[:start]}{begin}\n\n{block}\n\n{current[finish:]}"


def write_tracker_block(path: Path, begin: str, end: str, block: str) -> None:
    path.write_bytes(replace_tracker_block(read_tracker(path), begin, end, block).encode("utf-8"))


def stale_tracker(tool: str, path: Path, begin: str, end: str, block: str) -> list[Issue]:
    current = read_tracker(path)
    if replace_tracker_block(current, begin, end, block) == current:
        return []
    return [Issue(tool, "tracker-stale", str(path), "tracker block differs from the ledger; run --sync")]


def ledger_tool_main(description: str, sync: Callable[[Path], None], check: Callable[[Path], list[Issue]],
                     report: Callable[[Path, list[Issue]], str]) -> int:
    """The `--sync`/`--check` command line shared by the single-ledger tools; `report` writes the closing count."""
    parser = argparse.ArgumentParser(description=description, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--sync", action="store_true")
    parser.add_argument("--check", action="store_true")
    arguments = parser.parse_args()
    if arguments.sync:
        sync(ROOT)
    issues = check(ROOT)
    for found in issues[:50]:
        print(f"{found.rule}: {found.subject}: {found.message}")
    print(report(ROOT, issues))
    return 1 if issues and arguments.check else 0


def slash(path: str) -> str:
    return path.replace("\\", "/")


def split_list(value: str) -> list[str]:
    return [item.strip() for item in value.split(";") if item.strip()]


def c_symbol(final_name: str) -> str:
    return final_name.replace("::", "_")


def defines_global(code: str, final_name: str) -> bool:
    """Whether comment-free `code` still spells the global `final_name` (#466): fully qualified, as its C symbol, or
    as its last name inside the namespace that owns it."""
    if not final_name:
        return False
    if f"VS::{final_name}" in code or re.search(rf"\b{re.escape(c_symbol(final_name))}\b", code):
        return True
    space, _, leaf = final_name.rpartition("::")
    return bool(space) and f"namespace VS::{space}" in code and re.search(rf"\b{re.escape(leaf)}\b", code) is not None


def strip_source(text: str, *, keep_strings: bool = False) -> str:
    """Remove comments (and optionally string/character contents) so braces and identifiers can be trusted."""
    def replace(match: re.Match[str]) -> str:
        token = match.group(0)
        if token.startswith(("//", "/*")):
            return " "
        if keep_strings:
            return token
        return '""' if not token.startswith("'") else "' '"
    return SOURCE_TOKEN.sub(replace, text)


def find_definitions(text: str) -> list[Definition]:
    """Function definitions at namespace scope with their complete enclosing scope and linkage."""
    source = PREPROCESSOR_LINE.sub("", strip_source(text))
    definitions: list[Definition] = []
    scopes: list[tuple[list[str], bool]] = []
    buffer_start = 0
    index = 0

    def matching_brace(opening: int) -> int:
        depth = 0
        for position in range(opening, len(source)):
            if source[position] == "{":
                depth += 1
            elif source[position] == "}":
                depth -= 1
                if depth == 0:
                    return position
        return len(source) - 1

    while index < len(source):
        character = source[index]
        if character == "(":
            # Defaults and noexcept expressions may contain braces or semicolons.
            index = closing_parenthesis(source, index)
        elif character == ";":
            buffer_start = index + 1
        elif character == "}":
            if scopes:
                scopes.pop()
            buffer_start = index + 1
        elif character == "{":
            head = source[buffer_start:index].strip()
            namespace = re.fullmatch(r"(?:inline\s+)?namespace\s*([\w:]*)", head)
            if namespace:
                scopes.append((namespace.group(1).split("::") if namespace.group(1) else ["(anonymous)"], False))
                buffer_start = index + 1
            elif re.fullmatch(r'extern\s*""', head):
                scopes.append(([], True))
                buffer_start = index + 1
            else:
                end = matching_brace(index)
                definition = parse_definition(head, source[index + 1:end], scopes)
                if definition:
                    definitions.append(definition)
                index = end
                buffer_start = end + 1
        index += 1
    return definitions


def parse_definition(head: str, body: str, scopes: list[tuple[list[str], bool]]) -> Definition | None:
    cleaned = re.sub(r"__attribute__\s*\(\(.*?\)\)|__declspec\s*\(.*?\)|\[\[.*?\]\]", " ", head, flags=re.S)
    opening = cleaned.find("(")
    if opening < 0 or "=" in cleaned[:opening]:
        return None
    # One name after the keyword declares a type. A second is a function with a C-style return type: `enum X Poll(`.
    if re.match(r"\s*(?:template\s*<[^()]*>\s*)?(?:struct|class|union|enum)(?:\s+(?:struct|class))?\s*[\w:]*\s*(?::[^()]*)?$",
                cleaned[:opening]):
        return None
    name = QUALIFIED_NAME.search(cleaned[:opening])
    if not name or name.group(1) in {"if", "for", "while", "switch", "return"}:
        return None
    parts = [part for names, _ in scopes for part in names]
    qualified = "::".join([*parts, name.group(1).removeprefix("::")])
    return Definition(qualified, cleaned, body, any(linkage for _, linkage in scopes) or 'extern ""' in cleaned)


def closing_parenthesis(text: str, opening: int) -> int:
    depth = 0
    for position in range(opening, len(text)):
        if text[position] == "(":
            depth += 1
        elif text[position] == ")":
            depth -= 1
            if depth == 0:
                return position
    return len(text)


def split_parameters(text: str) -> list[str]:
    """Top-level comma-separated parameters; commas inside template arguments or nested lists stay together."""
    parameters, depth, start = [], 0, 0
    for position, character in enumerate(text):
        if character in "(<[{":
            depth += 1
        elif character in ")>]}":
            depth -= 1
        elif character == "," and depth == 0:
            parameters.append(text[start:position])
            start = position + 1
    parameters.append(text[start:])
    return [parameter for parameter in parameters if parameter.strip()]


def parameter_types(parameter: str) -> list[str]:
    """The type text of one parameter, without its name, default value or array extent (#390)."""
    depth = 0
    for position, character in enumerate(parameter):
        depth += character in "(<[{"
        depth -= character in ")>]}"
        if character == "=" and depth == 0:
            parameter = parameter[:position]
            break
    pointer = re.fullmatch(r"(.*?)\(\s*[*&]+\s*(?:[A-Za-z_]\w*)?\s*\)\s*\((.*)\)\s*", parameter, re.S)
    if pointer:
        return [pointer.group(1), *(text for inner in split_parameters(pointer.group(2))
                                    for text in parameter_types(inner))]
    tokens = SIGNATURE_TOKEN.findall(re.sub(r"(?:\s*\[[^\]]*\])+\s*$", "", parameter))
    if len(tokens) >= 2 and IDENTIFIER.fullmatch(tokens[-1]) and tokens[-2] not in TYPE_PREFIX_WORDS:
        tokens.pop()
    return [" ".join(tokens)]


def legacy_signature_type(signature: str) -> str | None:
    """The first legacy type spelled in a type position of `signature`; function and parameter names are not types."""
    opening = signature.find("(")
    if opening < 0:
        match = LEGACY_SIGNATURE_TYPES.search(signature)
        return match.group() if match else None
    closing = closing_parenthesis(signature, opening)
    types = [QUALIFIED_NAME.sub("", signature[:opening])]
    trailing = re.search(r"->(.*)", signature[closing + 1:], re.S)
    if trailing:
        types.append(re.split(r"(?<!:):(?!:)", trailing.group(1))[0])
    types += [text for parameter in split_parameters(signature[opening + 1:closing])
              for text in parameter_types(parameter)]
    for text in types:
        match = LEGACY_SIGNATURE_TYPES.search(text)
        if match:
            return match.group()
    return None


def find_local_types(text: str) -> set[str]:
    """Class and struct names given a body in this file; constructing one runs behavior defined here."""
    return set(LOCAL_TYPE.findall(PREPROCESSOR_LINE.sub("", strip_source(text))))


def is_forwarding_wrapper(definition: Definition, siblings: list[Definition],
                          local_types: frozenset[str] | set[str] = frozenset()) -> bool:
    """One statement that only calls something defined elsewhere: a new name, not moved behavior."""
    match = FORWARD_CALL.match(definition.body)
    if not match or definition.body.count(";") != 1:
        return False
    callee = match.group(1).rsplit("::", 1)[-1]
    if LOGGING_CALL.match(callee) or callee in local_types:
        return False
    return not any(
        other is not definition and other.qualified.rsplit("::", 1)[-1] == callee for other in siblings
    )


class Sources:
    """The native tree as read once per report: text, tokens, includes and the resolved include graph."""

    def __init__(self, workspace: Workspace) -> None:
        self.workspace = workspace
        self.text: dict[str, str] = {}
        self.code: dict[str, str] = {}
        self.includes: dict[str, list[str]] = {}
        native = workspace.native
        for directory, folders, files in os.walk(native):
            folders[:] = [name for name in folders if name not in {"data", "__pycache__", "node_modules"}
                          and not name.startswith(".")]
            for name in files:
                if Path(name).suffix.lower() in NATIVE_SUFFIXES:
                    path = Path(directory) / name
                    relative = path.relative_to(workspace.root).as_posix()
                    text = path.read_text(encoding="utf-8-sig", errors="replace")
                    self.text[relative] = text
                    kept = strip_source(text, keep_strings=True)
                    self.includes[relative] = INCLUDE.findall(kept)
                    self.code[relative] = strip_source(text)
        self.roots = self.include_roots()
        self.edges: dict[str, set[str]] = {path: self.resolve(path) for path in self.includes}
        self.reverse: dict[str, set[str]] = defaultdict(set)
        for path, targets in self.edges.items():
            for target in targets:
                self.reverse[target].add(path)
        self.tokens: dict[str, set[str]] = defaultdict(set)
        for path, code in self.code.items():
            for token in set(IDENTIFIER.findall(code)):
                self.tokens[token].add(path)
        self.definition_cache: dict[str, list[Definition]] = {}

    def include_roots(self) -> list[str]:
        projects = []
        native = self.workspace.native
        if native.is_dir():
            for child in sorted(native.iterdir()):
                if child.is_dir() and child.name not in {"data", "Tools"}:
                    projects.append(child)
            tools = native / "Tools"
            if tools.is_dir():
                projects += sorted(child for child in tools.iterdir() if child.is_dir())
        return [
            (project / suffix).relative_to(self.workspace.root).as_posix()
            for project in projects for suffix in ("", "include", "src")
        ]

    def resolve(self, path: str) -> set[str]:
        found: set[str] = set()
        directory = path.rsplit("/", 1)[0]
        for spelling in self.includes[path]:
            sibling = os.path.normpath(f"{directory}/{spelling}").replace("\\", "/")
            if sibling in self.text:
                found.add(sibling)
                continue
            found |= {f"{root}/{spelling}" for root in self.roots if f"{root}/{spelling}" in self.text}
        return found

    def closure(self, path: str) -> set[str]:
        seen: set[str] = set()
        queue = deque(self.edges.get(path, ()))
        while queue:
            current = queue.popleft()
            if current not in seen:
                seen.add(current)
                queue.extend(self.edges.get(current, ()))
        return seen

    def consumers(self, path: str) -> tuple[set[str], set[str]]:
        direct = set(self.reverse.get(path, ()))
        seen: set[str] = set()
        queue = deque(direct)
        while queue:
            current = queue.popleft()
            if current not in seen:
                seen.add(current)
                queue.extend(self.reverse.get(current, ()))
        return direct, seen - direct

    def definitions(self, path: str) -> list[Definition]:
        if path not in self.definition_cache:
            self.definition_cache[path] = find_definitions(self.text.get(path, ""))
        return self.definition_cache[path]

    def local_types(self, path: str) -> set[str]:
        return find_local_types(self.text.get(path, ""))


def compile_settings(workspace: Workspace) -> dict[str, dict]:
    """Actual per-file compile mode from the generated projects; no extension inference."""
    defaults = relaxation_of(xml_root(workspace.props))
    entries: dict[str, dict] = {}
    for directory, folders, files in os.walk(workspace.native):
        folders[:] = [name for name in folders if name != "data" and not name.startswith(".")]
        for name in files:
            if not name.endswith(".vcxproj"):
                continue
            project = Path(directory) / name
            root = xml_root(project)
            project_relaxed = defaults or relaxation_of(root)
            for item in root.iter():
                tag = local(item.tag)
                if tag not in {"ClCompile", "ClInclude"} or "Include" not in item.attrib:
                    continue
                full = project.parent / item.attrib["Include"].replace("\\", "/")
                relative = slash(os.path.relpath(full, workspace.root))
                entry = entries.setdefault(relative, {"compile": "header", "projects": []})
                entry["projects"].append(project.stem)
                if tag == "ClCompile":
                    relaxed = project_relaxed or metadata_relaxed(item)
                    if entry["compile"] != "relaxed":
                        entry["compile"] = "relaxed" if relaxed else "strict"
    return entries


def xml_root(path: Path) -> ET.Element:
    if not path.is_file():
        return ET.Element("Project")
    return ET.fromstring(path.read_text(encoding="utf-8-sig"))


def local(tag: str) -> str:
    return tag.rsplit("}", 1)[-1]


def relaxation_of(root: ET.Element) -> bool:
    for group in root.iter():
        # The instrumented coverage build reports warnings instead of failing on them; it is not a product build.
        if local(group.tag) == "ItemDefinitionGroup" and "$(VSCoverage)" not in group.attrib.get("Condition", ""):
            for child in group:
                if local(child.tag) == "ClCompile" and metadata_relaxed(child):
                    return True
    return False


def metadata_relaxed(element: ET.Element) -> bool:
    for child in element:
        tag, value = local(child.tag), (child.text or "").strip()
        if tag == "TreatWarningAsError" and value.lower() == "false":
            return True
        if tag == "WarningLevel" and value not in {"Level4", "EnableAllWarnings"}:
            return True
        if tag == "ConformanceMode" and value.lower() == "false":
            return True
        if tag == "AdditionalOptions" and RELAXED_OPTION.search(value):
            return True
    return False


class Gates:
    def __init__(self, workspace: Workspace, retiring: dict[str, str] | None) -> None:
        self.workspace = workspace
        self.retiring = RETIRING_NATIVE if retiring is None else retiring
        self.report = Report()
        self.catalog = read_csv(workspace.catalog)
        self.by_id = {row["id"]: row for row in self.catalog}
        self.owned = read_csv(workspace.owned)
        self.owned_by_id = {row["id"]: row for row in self.owned}
        self.promotion = read_csv(workspace.promotion)
        self.verify = read_csv(workspace.verify)
        self.bridges = read_csv(workspace.bridges)
        self.slices = read_csv(workspace.slices)
        self.manifest = {slash(path) for path in json.loads(workspace.manifest.read_text(encoding="utf-8"))}
        self.owned_paths = {slash(row[column]) for row in self.owned for column in ("path", "header") if row[column]}
        baseline = json.loads(workspace.baseline.read_text(encoding="utf-8"))
        self.debt: Counter[str] = Counter()
        for item in baseline["findings"]:
            self.debt[item["path"]] += int(item["count"])
        self.sources = Sources(workspace)
        self.compile = compile_settings(workspace)
        self.test_cases = self.find_test_cases()
        self.bridge_headers = {row["path"] for row in self.bridges if row["kind"] == "header"}
        self.bridge_files = {row["path"] for row in self.bridges}
        self.passing_records: dict[str, set[str]] = defaultdict(set)

    def find_test_cases(self) -> set[str]:
        names = set()
        for path, text in self.sources.text.items():
            if path.startswith("Native/Tests/") and path.endswith(".cpp"):
                for match in TEST_CASE.finditer(strip_source(text, keep_strings=True)):
                    names.add(test_case_name(match.group(1)))
        return names

    def bridge_dependency(self, path: str) -> set[str]:
        return {item for item in self.sources.closure(path)
                if "/Legacy/" in item or item in self.bridge_headers}

    # Ownership (#246) ---------------------------------------------------------------------------------------------

    def ownership(self) -> None:
        report = self.report
        seen: set[str] = set()
        for row in self.owned:
            identifier = row["id"]
            if identifier in seen:
                report.add("ownership", "owned-id-duplicate", identifier, "registered more than once in owned.csv")
            seen.add(identifier)
            ledger_row = self.ledger_row(identifier)
            if ledger_row is None:
                report.add("ownership", "owned-id-missing", identifier, "owned ID is absent from its ledger")
            elif ledger_row.get("final_location", "") != row["path"]:
                report.add("ownership", "owned-location-mismatch", identifier,
                           f"ledger location {ledger_row.get('final_location')!r} differs from {row['path']!r}")
            for column in ("path", "header"):
                relative = slash(row[column])
                if not relative or not (self.workspace.root / relative).is_file():
                    report.add("ownership", "owned-path-missing", identifier, f"{column} {row[column]!r} does not exist")
                if relative in self.manifest:
                    report.add("ownership", "owned-path-generated", identifier,
                               f"{column} {row[column]!r} is listed in copy_manifest.json")
        registered_files = {row["path"] for row in self.owned}
        for row in self.catalog:
            identifier = row["id"]
            status = {column: row.get(column, "") for column in ("cpp", "modernized", "verified")}
            report.row_status[identifier] = status
            report.ownership_states[identifier] = self.ownership_state(row)
            if row["copied"] not in COPIED_VALUES:
                report.add("ownership", "invalid-copied", identifier, f"copied value {row['copied']!r} is not recognized")
            if row["copy"] == "yes" and not row["copied"]:
                report.add("ownership", "invalid-copied", identifier, "port target has a blank copied value")
            if row["copied"] == "retired" and (row["copy"] != "no" or "retired-by:" not in row["notes"]):
                report.add("ownership", "retired-without-evidence", identifier,
                           "a retired row requires copy=no and a retired-by: note")
            if (identifier not in self.owned_by_id and row["copied"] != "retired"
                    and row["final_location"] in registered_files):
                report.add("ownership", "unregistered-row-in-owned-file", identifier,
                           f"{row['final_location']} is owned but the row is neither registered nor retired")
        report.ownership_counts = dict(sorted(Counter(report.ownership_states.values()).items()))
        data_rows, type_rows = read_csv(self.workspace.data_ledger), read_csv(self.workspace.type_ledger)
        for row in (*data_rows, *type_rows):
            if row.get("copied") == "retired" and "retired-by:" not in row.get("notes", ""):
                report.add("ownership", "retired-without-evidence", row["id"],
                           "a retired data or type row requires a retired-by: note")
        self.ledger_references(data_rows, type_rows)
        for column in ("copied", "compiles", "named", "understood", "modernized", "cpp", "verified"):
            report.status_counts[column] = dict(sorted(Counter(row.get(column, "") for row in self.catalog).items()))

    def ledger_references(self, data_rows: list[dict[str, str]], type_rows: list[dict[str, str]]) -> None:
        """A live type row names an existing file, a copied global is still defined where its row says (#466), and a
        native finding leads its row's notes (#471). Retired rows keep the location and evidence they were retired
        with."""
        report = self.report
        retired_types = {row["id"] for row in type_rows if row.get("copied") == "retired"}
        for row in type_rows:
            location = row.get("final_location", "")
            if row.get("copied") != "retired" and location and not (self.workspace.root / slash(location)).is_file():
                report.add("ownership", "type-location-missing", row["id"],
                           f"final_location {location!r} does not exist; point the row at its native type or retire it")
        for row in data_rows:
            if row.get("copied") != "x":
                continue
            location, name = row.get("final_location", ""), row.get("final_name", "")
            code = self.sources.code.get(slash(location))
            if code is None:
                report.add("ownership", "data-global-missing", row["id"],
                           f"final_location {location!r} is not a native source; correct it or retire the row")
            elif not defines_global(code, name):
                report.add("ownership", "data-global-missing", row["id"],
                           f"{name!r} is not defined in {location!r}; correct the location or retire the row")
        cited = [(row, row.get("type_id") in retired_types) for row in read_csv(self.workspace.field_ledger)]
        cited += [(row, row.get("copied") == "retired") for row in data_rows]
        for row, retired in cited:
            match = NATIVE_CITATION.search(row.get("notes", ""))
            if match and match.start() and not retired:
                report.add("ownership", "native-citation-not-leading", row["id"],
                           f"{match[0]!r} must start the notes, where trace_queue.py refreshes it")

    def ledger_row(self, identifier: str) -> dict[str, str] | None:
        if identifier.startswith("F"):
            return self.by_id.get(identifier)
        ledger = self.workspace.data_ledger if identifier.startswith("G") else self.workspace.type_ledger
        return next((row for row in read_csv(ledger) if row["id"] == identifier), None)

    def ownership_state(self, row: dict[str, str]) -> str:
        owned = self.owned_by_id.get(row["id"])
        if owned:
            return "owned-cpp"
        if row["copied"] == "retired":
            return "retired"
        return "excluded" if row["copy"] == "no" else "generated"

    # C++ promotion (#247) -----------------------------------------------------------------------------------------

    def native_implementation(self, path: str, definition: Definition,
                              visiting: frozenset[tuple[str, str]]) -> bool:
        identity = (path, definition.qualified)
        if identity in visiting:
            return False
        match = FORWARD_CALL.match(definition.body)
        if not match or definition.body.count(";") != 1:
            return True
        callee = match.group(1)
        leaf = callee.rsplit("::", 1)[-1]
        if LOGGING_CALL.match(leaf) or leaf in self.sources.local_types(path):
            return True
        scope = definition.qualified.split("::")[:-1]
        names = ([callee.removeprefix("::")] if callee.startswith("::") else
                 ["::".join([*scope[:size], callee]) for size in range(len(scope), -1, -1)])
        included = self.sources.closure(path) | {path}
        candidates: dict[str, list[tuple[str, Definition]]] = defaultdict(list)
        for target in self.sources.tokens.get(leaf, ()):
            strict = self.compile.get(target, {}).get("compile") == "strict"
            if not strict and not (target in included and Path(target).suffix == ".hpp"):
                continue
            for other in self.sources.definitions(target):
                if other.qualified in names:
                    candidates[other.qualified].append((target, other))
        for name in names:
            if name in candidates:
                return all(
                    other.qualified.startswith("VS::") and not other.c_linkage
                    and legacy_signature_type(other.signature) is None
                    and not self.bridge_dependency(target)
                    and self.native_implementation(target, other, visiting | {identity})
                    for target, other in candidates[name]
                )
        return False

    def measure_steps(self, identifier: str, record: dict[str, str]) -> dict[str, bool]:
        row = self.by_id.get(identifier, {})
        owned = self.owned_by_id.get(identifier)
        path = slash(owned["path"]) if owned else ""
        compile_mode = self.compile.get(path, {}).get("compile")
        strict = path.endswith(".cpp") and compile_mode == "strict"
        expected = f"VS::{row.get('final_name', '')}"
        definitions = self.sources.definitions(path) if path else []
        definition = next((item for item in definitions if item.qualified == expected and not item.c_linkage), None)
        namespace = definition is not None and (
            not is_forwarding_wrapper(definition, definitions, self.sources.local_types(path))
            or self.native_implementation(path, definition, frozenset())
        )
        return {
            "source_cpp": strict,
            "vs_namespace": namespace,
            "typed_interface": (
                definition is not None and bool(record.get("reviewed"))
                and legacy_signature_type(definition.signature) is None
            ),
            "no_bridge": row.get("modernized") == "x" and bool(path) and not self.bridge_dependency(path),
            "strict_clean": strict and self.debt[path] == 0,
            "behavior_evidence": self.behavior_evidence_holds(identifier, record),
        }

    def behavior_evidence_holds(self, identifier: str, record: dict[str, str]) -> bool:
        if not REVISION.match(record.get("reviewed", "")):
            return False
        links = 0
        for reference in split_list(record.get("evidence", "")):
            kind, _, value = reference.partition(":")
            if kind == "test":
                if value not in self.test_cases:
                    return False
                links += 1
            elif kind == "verify":
                if value not in self.passing_records.get(identifier, ()):
                    return False
                links += 1
        return links > 0

    def legacy_symbol_consumers(self, identifier: str) -> set[str]:
        row = self.by_id[identifier]
        names = {c_symbol(row["final_name"])}
        owned = self.owned_by_id.get(identifier)
        if owned:
            names.add(owned["name"])
        return {path for name in names for path in self.sources.tokens.get(name, ())}

    def promotion_gate(self) -> None:
        report = self.report
        records: dict[str, dict[str, str]] = {}
        for record in self.promotion:
            identifier = record["id"]
            if identifier in records:
                report.add("promotion", "promotion-duplicate", identifier, "more than one promotion record")
            records[identifier] = record
        step_counts = Counter({step: 0 for step in STEPS})
        files: dict[str, dict] = {}
        for identifier, record in records.items():
            owned = self.owned_by_id.get(identifier)
            if identifier not in self.by_id or owned is None:
                report.add("promotion", "promotion-not-owned", identifier, "a promotion record requires an owned row")
                continue
            if record["path"] != owned["path"]:
                report.add("promotion", "promotion-path-mismatch", identifier,
                           f"record path {record['path']!r} differs from owned path {owned['path']!r}")
            measured = self.measure_steps(identifier, record)
            file_entry = files.setdefault(record["path"], {"rows": 0, **{step: 0 for step in STEPS}})
            file_entry["rows"] += 1
            verified_steps = 0
            for step in STEPS:
                claim = record[step]
                if claim not in CLAIM_VALUES:
                    report.add("promotion", "invalid-claim", identifier, f"{step} value {claim!r} is not recognized")
                holds = claim == "x" and measured[step]
                if claim == "x" and not measured[step]:
                    report.add("promotion", f"claim-{step}", identifier, f"claimed {step} does not verify")
                if step in MACHINE_STEPS and claim != "x" and measured[step]:
                    report.add("promotion", "promotion-sync-stale", identifier, f"{step} verifies; run gates.py --sync")
                if holds:
                    verified_steps += 1
                    step_counts[step] += 1
                    file_entry[step] += 1
            complete = verified_steps == len(STEPS)
            consumers = self.legacy_symbol_consumers(identifier) if complete else set()
            if consumers:
                report.add("promotion", "legacy-symbol-consumers", identifier,
                           f"callers not adopted: {sorted(consumers)[:5]}")
            report.derived_cpp[identifier] = "x" if complete and not consumers else "wip"
        for row in self.owned:
            if row["kind"] == "function" and row["path"].lower().endswith(".cpp") and row["id"] not in records:
                report.add("promotion", "promotion-record-missing", row["id"],
                           "owned C++ function has no promotion record; run gates.py --sync")
        for row in self.catalog:
            if row["cpp"] not in STATUS_VALUES:
                report.add("promotion", "invalid-cpp", row["id"], f"cpp value {row['cpp']!r} is not recognized")
            derived = report.derived_cpp.get(row["id"], "")
            if row["cpp"] != derived:
                report.add("promotion", "cpp-mismatch", row["id"],
                           f"catalog cpp {row['cpp']!r} differs from derived {derived!r}; run gates.py --sync")
        report.promotion_inventory = {
            "records": len(records), "steps": dict(step_counts), "files": dict(sorted(files.items())),
            "cpp": dict(sorted(Counter(report.derived_cpp.values()).items())),
        }

    # Language: no C or assembly in the port --------------------------------------------------------------------------

    def language_gate(self) -> None:
        for path in sorted(self.workspace.native.rglob("*")):
            relative = path.relative_to(self.workspace.root).as_posix()
            if not path.is_file() or "data" in path.relative_to(self.workspace.native).parts:
                continue
            if path.suffix.lower() in FORBIDDEN_SUFFIXES:
                self.report.add("language", "non-cpp-source", relative, "the port is C++: no C or assembly source files")
            elif path.suffix.lower() in {".cpp", ".hpp", ".h", ".inl"}:
                code = strip_source(path.read_text(encoding="utf-8", errors="replace"))
                if INLINE_ASSEMBLY.search(code):
                    self.report.add("language", "inline-assembly", relative, "the port is C++: no inline assembly")

    # Quality and strict compilation (#248) -------------------------------------------------------------------------

    def source_class(self, path: str) -> str:
        if path in self.retiring or "/Legacy/" in path:
            return "replacement-legacy"
        return "strict-cpp"

    def quality_gate(self) -> None:
        """Every source compiles with the strict settings (#483): a relaxed compile, or a list that grants one, fails."""
        report = self.report
        for path, entry in sorted(self.compile.items()):
            report.source_classes[path] = {
                "class": self.source_class(path), "compile": entry["compile"],
                "projects": sorted(set(entry["projects"])), "baseline_findings": self.debt[path],
            }
            if entry["compile"] == "relaxed":
                report.add("quality", "relaxed-compile", path,
                           "compiled with relaxed settings; every source compiles strictly")
        if self.workspace.relaxed_sources.is_file():
            report.add("quality", "relaxed-list", slash(os.path.relpath(self.workspace.relaxed_sources,
                                                                        self.workspace.root)),
                       "relaxed compilation is retired; no list may grant it")
        report.class_counts = dict(sorted(Counter(item["class"] for item in report.source_classes.values()).items()))
        for record in self.promotion:
            owned = self.owned_by_id.get(record["id"])
            path = slash(owned["path"]) if owned else slash(record["path"])
            claims = [step for step in STEPS if record[step] == "x"]
            if claims and self.compile.get(path, {}).get("compile") == "relaxed":
                report.add("quality", "promotion-claim-relaxed", record["id"], f"{path} is compiled relaxed")
            if record["strict_clean"] == "x" and self.debt[path]:
                report.add("quality", "strict-clean-with-debt", record["id"],
                           f"{path} has {self.debt[path]} baseline findings")

    # Behavior verification (#249) -----------------------------------------------------------------------------------

    def collect_verification(self) -> None:
        for record in self.verify:
            if record.get("outcome") == "pass" and self.record_resolves(record):
                for identifier in split_list(record["ids"]):
                    self.passing_records[identifier].add(record["record"])

    def record_resolves(self, record: dict[str, str]) -> bool:
        checkable = 0
        for reference in split_list(record["references"]):
            kind, _, value = reference.partition(":")
            if kind == "test":
                if value not in self.test_cases:
                    return False
                checkable += 1
            elif kind in {"replay", "capture"}:
                if not (self.workspace.root / value).exists():
                    return False
                checkable += 1
        return checkable > 0

    def behavior_gate(self) -> None:
        report = self.report
        seen: set[str] = set()
        for record in self.verify:
            name = record["record"]
            if name in seen:
                report.add("behavior", "record-duplicate", name, "record ID used more than once")
            seen.add(name)
            self.check_record(name, record)
        for row in self.catalog:
            marker = row["verified"]
            if marker not in VERIFIED_VALUES:
                report.add("behavior", "invalid-verified", row["id"], f"verified value {marker!r} is not recognized")
            elif marker == "x" and not self.passing_records.get(row["id"]):
                report.add("behavior", "verified-without-record", row["id"],
                           "verified=x has no passing record with resolving references")
        report.behavior = {
            "records": len(self.verify),
            "kinds": dict(sorted(Counter(record["kind"] for record in self.verify).items())),
            "markers": sum(row["verified"] == "x" for row in self.catalog),
            "markers_owned": sum(row["verified"] == "x" and row["id"] in self.owned_by_id for row in self.catalog),
        }

    def check_record(self, name: str, record: dict[str, str]) -> None:
        report = self.report
        if record["kind"] not in VERIFY_KINDS:
            report.add("behavior", "invalid-kind", name, f"kind {record['kind']!r} is not recognized")
        if not REVISION.match(record["revision"]):
            report.add("behavior", "invalid-revision", name, "a commit revision is required")
        configurations = set(split_list(record["configurations"]))
        required = CONFIGURATIONS if record["kind"] in BOTH_CONFIGURATIONS_KINDS else set()
        if configurations - CONFIGURATIONS or not configurations or required - configurations:
            report.add("behavior", "missing-configuration", name,
                       f"{record['kind']} requires {sorted(required) or 'a configuration'}; has {sorted(configurations)}")
        for column, rule in (("limits", "missing-limits"), ("expected", "missing-expected"), ("dirty", "missing-dirty")):
            if not record[column].strip():
                report.add("behavior", rule, name, f"{column} must be recorded")
        if record["outcome"] not in {"pass", "fail", "partial"}:
            report.add("behavior", "invalid-outcome", name, f"outcome {record['outcome']!r} is not recognized")
        for identifier in split_list(record["ids"]):
            if identifier not in self.by_id:
                report.add("behavior", "record-unknown-id", name, f"{identifier} is not in the catalog")
        checkable = 0
        for reference in split_list(record["references"]):
            kind, _, value = reference.partition(":")
            if kind in CHECKABLE_REFERENCES:
                checkable += 1
                exists = value in self.test_cases if kind == "test" else (self.workspace.root / value).exists()
                if not exists:
                    report.add("behavior", "unresolved-reference", name, f"{reference} does not resolve")
            elif kind not in CONTEXT_REFERENCES:
                report.add("behavior", "unresolved-reference", name, f"{reference} has an unknown reference kind")
        if not checkable:
            report.add("behavior", "no-checkable-reference", name, "needs a test, replay or capture reference")

    # Compatibility retirement (#250) -------------------------------------------------------------------------------

    def consumer_groups(self, paths: set[str]) -> dict[str, list[str]]:
        groups: dict[str, list[str]] = {"owned": [], "generated": [], "other": []}
        for path in sorted(paths):
            if path in self.bridge_files or "/Legacy/" in path:
                continue
            if path in self.owned_paths:
                groups["owned"].append(path)
            elif path in self.manifest:
                groups["generated"].append(path)
            else:
                groups["other"].append(path)
        return groups

    def retirement_gate(self) -> None:
        report = self.report
        by_ec: dict[str, list[dict[str, str]]] = defaultdict(list)
        for bridge in self.bridges:
            if not re.fullmatch(r"EC-\d\d", bridge["ec"]) or bridge["kind"] not in {"header", "source"}:
                report.add("retirement", "invalid-bridge-entry", bridge["path"], f"{bridge['ec']}/{bridge['kind']}")
            if not (self.workspace.root / bridge["path"]).is_file():
                report.add("retirement", "bridge-path-missing", bridge["path"],
                           "listed bridge does not exist; update EC_BRIDGES.csv for the moved or renamed file")
            by_ec[bridge["ec"]].append(bridge)
        for token, issue in RETIRED_BRIDGE_TOKENS.items():
            for path in sorted(self.sources.tokens.get(token, ())):
                report.add("retirement", "retired-bridge-name", path, f"{token} belongs to a bridge deleted by {issue}")
        for path, spellings in sorted(self.sources.includes.items()):
            for spelling in spellings:
                for header, issue in RETIRED_BRIDGE_INCLUDES.items():
                    if spelling.replace("\\", "/").endswith(header):
                        report.add("retirement", "retired-bridge-include", path,
                                   f"includes {spelling}, a bridge deleted by {issue}")
        for ec, entries in sorted(by_ec.items()):
            direct: set[str] = set()
            transitive: set[str] = set()
            for bridge in entries:
                if bridge["kind"] == "header":
                    near, far = self.sources.consumers(bridge["path"])
                    direct |= near
                    transitive |= far
            near_groups = self.consumer_groups(direct)
            far_groups = self.consumer_groups(transitive - direct)
            report.bridge_consumers[ec] = {
                "bridges": sorted(bridge["path"] for bridge in entries),
                "direct": near_groups, "transitive": far_groups,
                "direct_counts": {key: len(value) for key, value in near_groups.items()},
                "transitive_counts": {key: len(value) for key, value in far_groups.items()},
            }
        for path in sorted(self.sources.text):
            if "/Legacy/" in path and path.endswith((".h", ".hpp")):
                near, _ = self.sources.consumers(path)
                report.legacy_consumers[path] = self.consumer_groups(near)
        sliced_ids = {
            identifier for record in self.slices for identifier in split_list(record["ids"])
        }
        for row in self.catalog:
            if row["copy"] == "yes" and row["cpp"] == "x" and row["id"] not in sliced_ids:
                report.add(
                    "retirement", "slice-missing-promoted-copy", row["id"],
                    "copy=yes/cpp=x requires GATE_SLICES.csv membership",
                )
        for row in self.catalog:
            marker = row["modernized"]
            identifier = row["id"]
            if marker not in STATUS_VALUES:
                report.add("retirement", "invalid-modernized", identifier, f"modernized value {marker!r} is not recognized")
                continue
            if marker and identifier not in self.owned_by_id:
                report.add("retirement", "modernized-not-owned", identifier, f"modernized={marker} requires ownership")
            elif marker == "x":
                dependency = self.bridge_dependency(slash(self.owned_by_id[identifier]["path"]))
                if dependency:
                    report.add("retirement", "modernized-with-bridge", identifier,
                               f"still reaches {sorted(dependency)[:3]}")
        for record in self.slices:
            self.check_slice(record)

    def old_bridge_consumers(self, reference: str) -> set[str]:
        kind, _, value = reference.partition(":")
        if kind == "symbol":
            return set(self.sources.tokens.get(value, ()))
        if kind == "header":
            return {path for path, spellings in self.sources.includes.items() if value in spellings}
        return set()

    def check_slice(self, record: dict[str, str]) -> None:
        report = self.report
        name = record["slice"]
        for identifier in split_list(record["ids"]):
            if identifier not in self.owned_by_id:
                report.add("retirement", "slice-not-owned", name, f"{identifier} is not owned")
        consumers: set[str] = set()
        for reference in split_list(record["old_bridges"]):
            if reference.partition(":")[0] not in {"symbol", "header"}:
                report.add("retirement", "slice-invalid-bridge", name, f"{reference} must be symbol: or header:")
            consumers |= self.old_bridge_consumers(reference)
        measured = len(consumers)
        if str(measured) != record["after"]:
            report.add("retirement", "slice-consumer-mismatch", name,
                       f"recorded after={record['after']} but measured {measured}: {sorted(consumers)[:5]}")
        report.slices.append({
            "slice": name, "ids": split_list(record["ids"]), "ec": record["ec"],
            "old_bridges": split_list(record["old_bridges"]), "before": int(record["before"]), "after": measured,
            "before_revision": record["before_revision"], "consumers": sorted(consumers),
        })

    # Summary ---------------------------------------------------------------------------------------------------------

    def summary_block(self) -> str:
        report = self.report
        states = report.ownership_counts
        owned = [row for row in self.owned if row["kind"] == "function"]
        inventory = report.promotion_inventory
        lines = [
            SUMMARY_BEGIN, "",
            "| Count | Ownership state |", "| ---: | --- |",
            f"| {len(owned)} | owned functions |",
            f"| {states.get('owned-cpp', 0)} | owned functions in C++ sources |",
            f"| {states.get('generated', 0)} | generated function rows |",
            f"| {states.get('retired', 0)} | retired function rows |",
            f"| {states.get('excluded', 0)} | excluded function rows |",
            "", "| Column | `x` | Other non-blank | Blank |", "| --- | ---: | ---: | ---: |",
        ]
        for column, counts in report.status_counts.items():
            other = sum(count for value, count in counts.items() if value not in {"", "x"})
            names = ", ".join(f"`{value}`" for value in counts if value not in {"", "x"})
            lines.append(f"| `{column}` | {counts.get('x', 0):,} | {other:,}{f' ({names})' if names else ''} "
                         f"| {counts.get('', 0):,} |")
        lines += ["", "| §8.2 promotion step | Verified records |", "| --- | ---: |"]
        lines += [f"| `{step}` | {count} |" for step, count in inventory["steps"].items()]
        derived = inventory["cpp"]
        lines += [
            "", f"Promotion records: {inventory['records']}; derived `cpp=x`: {derived.get('x', 0)}, "
            f"`cpp=wip`: {derived.get('wip', 0)}. Verification records: {report.behavior['records']}; "
            f"`verified=x` markers: {report.behavior['markers']}.", "", SUMMARY_END,
        ]
        return "\n".join(lines)

    def check_summary(self) -> None:
        text = self.workspace.summary.read_text(encoding="utf-8") if self.workspace.summary.is_file() else ""
        if self.summary_block() not in text.replace("\r\n", "\n"):
            self.report.add("ownership", "summary-stale", "SUMMARY.md", "generated block differs; run gates.py --sync")

    def run(self) -> Report:
        self.collect_verification()
        self.ownership()
        self.language_gate()
        self.promotion_gate()
        self.quality_gate()
        self.behavior_gate()
        self.retirement_gate()
        self.check_summary()
        return self.report


def test_case_name(literals: str) -> str:
    joined = "".join(STRING_LITERAL.findall(literals))
    return joined.replace('\\"', '"').replace("\\\\", "\\")


def build_report(workspace: Workspace, retiring: dict[str, str] | None = None) -> Report:
    return Gates(workspace, retiring).run()


def csv_line_terminator(path: Path) -> str:
    with path.open("rb") as stream:
        return "\r\n" if b"\r\n" in stream.readline() else "\n"


def write_rows(path: Path, rows: list[list[str]], terminator: str) -> None:
    buffer = io.StringIO(newline="")
    csv.writer(buffer, lineterminator=terminator).writerows(rows)
    data = buffer.getvalue().encode("utf-8")
    if not path.is_file() or path.read_bytes() != data:
        path.write_bytes(data)


def sync(workspace: Workspace) -> None:
    """Refresh tool-owned facts only: machine step columns, record paths, derived cpp and the summary block."""
    gates = Gates(workspace, None)
    gates.collect_verification()
    records = {row["id"]: dict(row) for row in gates.promotion}
    for owned in gates.owned:
        if owned["kind"] == "function" and owned["path"].lower().endswith(".cpp") and owned["id"] in gates.by_id:
            records.setdefault(owned["id"], {name: "" for name in PROMOTION_FIELDS} | {"id": owned["id"]})
    for identifier, record in records.items():
        owned = gates.owned_by_id.get(identifier)
        if owned:
            record["path"] = owned["path"]
        measured = gates.measure_steps(identifier, record)
        for step in MACHINE_STEPS:
            record[step] = "x" if measured[step] else ""
    ordered = [records[identifier] for identifier in sorted(records)]
    write_rows(workspace.promotion, [PROMOTION_FIELDS, *[[row[name] for name in PROMOTION_FIELDS] for row in ordered]], "\n")

    gates = Gates(workspace, None)
    gates.collect_verification()
    gates.ownership()
    gates.promotion_gate()
    derived = gates.report.derived_cpp
    terminator = csv_line_terminator(workspace.catalog)
    with workspace.catalog.open(encoding="utf-8-sig", newline="") as stream:
        table = list(csv.reader(stream))
    id_column, cpp_column = table[0].index("id"), table[0].index("cpp")
    for row in table[1:]:
        row[cpp_column] = derived.get(row[id_column], "")
    write_rows(workspace.catalog, table, terminator)
    write_summary(workspace)


def write_summary(workspace: Workspace) -> None:
    gates = Gates(workspace, None)
    gates.collect_verification()
    gates.ownership()
    gates.promotion_gate()
    gates.quality_gate()
    gates.behavior_gate()
    block = gates.summary_block()
    path = workspace.summary
    raw = path.read_bytes().decode("utf-8") if path.is_file() else ""
    terminator = "\r\n" if "\r\n" in raw else "\n"
    text = raw.replace("\r\n", "\n")
    pattern = re.compile(re.escape(SUMMARY_BEGIN.split(" (")[0]) + r".*?" + re.escape(SUMMARY_END), re.S)
    if pattern.search(text):
        text = pattern.sub(lambda _: block, text)
    else:
        text = text.rstrip("\n") + "\n\n" + block + "\n"
    path.write_bytes(text.replace("\n", terminator).encode("utf-8"))


def markdown(report: Report) -> str:
    lines = ["# Native-port gate report", "",
             "Each section is a separate gate. A stored ledger state is not a fresh build, test or gameplay run.", ""]
    lines += ["## Ownership", ""] + [f"- {state}: {count}" for state, count in report.ownership_counts.items()]
    inventory = report.promotion_inventory
    lines += ["", "## C++ promotion", "", f"- records: {inventory['records']}; derived cpp: {inventory['cpp']}"]
    lines += [f"- {step}: {count}" for step, count in inventory["steps"].items()]
    lines += ["", "| File | Rows | " + " | ".join(STEPS) + " |", "| --- | ---: |" + " ---: |" * len(STEPS)]
    for path, entry in inventory["files"].items():
        lines.append(f"| {path} | {entry['rows']} | " + " | ".join(str(entry[step]) for step in STEPS) + " |")
    lines += ["", "## Quality and compilation", ""]
    lines += [f"- {name}: {count} files" for name, count in report.class_counts.items()]
    lines += ["", "## Behavior verification", "", f"- {json.dumps(report.behavior)}", "",
              "## Compatibility retirement", "",
              "| EC | Direct owned | Direct generated | Direct other | Indirect owned | Indirect generated | Indirect other |",
              "| --- | ---: | ---: | ---: | ---: | ---: | ---: |"]
    for ec, entry in report.bridge_consumers.items():
        near, far = entry["direct_counts"], entry["transitive_counts"]
        lines.append(f"| {ec} | {near['owned']} | {near['generated']} | {near['other']} | "
                     f"{far['owned']} | {far['generated']} | {far['other']} |")
    lines += ["", "Slices:", ""]
    lines += [f"- {item['slice']} ({item['ec']}): {item['before']} old-bridge consumers at "
              f"{item['before_revision'][:8]}, {item['after']} now; rows {', '.join(item['ids'])}"
              for item in report.slices]
    lines += ["", f"## Violations: {len(report.issues)}", ""]
    lines += [f"- [{item.gate}] {item.rule} {item.subject}: {item.message}" for item in report.issues]
    return "\n".join(lines) + "\n"


def write_reports(report: Report, directory: Path) -> None:
    directory.mkdir(parents=True, exist_ok=True)
    payload = asdict(report)
    (directory / "gates.json").write_text(json.dumps(payload, indent=1), encoding="utf-8")
    (directory / "gates.md").write_text(markdown(report), encoding="utf-8")
    with (directory / "gates-rows.csv").open("w", encoding="utf-8", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["id", "ownership", "cpp", "derived_cpp", "modernized", "verified"])
        for identifier, state in report.ownership_states.items():
            status = report.row_status[identifier]
            writer.writerow([identifier, state, status["cpp"], report.derived_cpp.get(identifier, ""),
                             status["modernized"], status["verified"]])


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true", help="exit 1 on any gate violation")
    parser.add_argument("--sync", action="store_true", help="refresh machine-checked columns and the summary block")
    arguments = parser.parse_args()
    workspace = Workspace()
    if arguments.sync:
        sync(workspace)
    report = build_report(workspace)
    write_reports(report, workspace.root / "build" / "quality")
    for item in report.issues:
        print(f"[{item.gate}] {item.rule} {item.subject}: {item.message}")
    inventory = report.promotion_inventory
    print(f"ownership {report.ownership_counts}")
    print(f"promotion {inventory['cpp']} steps {inventory['steps']}")
    print(f"quality {report.class_counts}")
    print(f"behavior {report.behavior}")
    print(f"retirement {[(ec, entry['direct_counts']) for ec, entry in report.bridge_consumers.items()]}")
    print(f"{len(report.issues)} violations; reports in build/quality")
    return 1 if arguments.check and report.issues else 0


if __name__ == "__main__":
    raise SystemExit(main())
