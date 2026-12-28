"""Synthetic controls for the content ledger; no repository files or disc data are read."""

from __future__ import annotations

import csv
import io
import json
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import content  # noqa: E402
from gates import VERIFY_FIELDS, read_csv  # noqa: E402

TIM_TEST = content.EVIDENCE["tim-png"][0]
FILES = [
    ("BG/001OP01A.FAR", 780, "raw"),
    ("BG/001OP01A.TIM", 33312, "raw"),
    ("EFFECT/PLG000.BIN", 0, "raw"),
    ("ENDING/ENDING.XA", 1024, "stream"),
    ("MAP/MAP001.MPD", 4096, "raw"),
    ("SYSTEM.CNF", 68, "raw"),
]
OUTPUT = {
    "id": "image.bg.001op01a", "source": "BG/001OP01A.TIM", "source_sha256": "0" * 64, "converter": "tim-png",
    "files": ["textures/bg/001OP01A.png", "textures/bg/001OP01A.image.json"],
    "dependencies": [{"source": "BG/001OP01A.FAR", "source_sha256": "1" * 64}],
}


class Fixture:
    def __init__(self, root: Path) -> None:
        self.root = root
        self.write("Docs/pipeline/MANIFEST_AND_TRACKING.md", f"# Pipeline\n\n{content.SUMMARY_BEGIN}\n\n{content.SUMMARY_END}\n")
        self.write("Native/Content/include/Content/ConversionManifest.hpp",
                   'inline constexpr std::array kRequiredConverters{\n'
                   '    ConverterVersion{.name = "tim-png", .version = 1},\n};\n')
        self.write("Native/Tests/src/ImageTests.cpp", f'TEST_CASE("{TIM_TEST}", "[extract]") {{}}\n')
        self.verify("pass")
        self.data(FILES, [OUTPUT])

    def write(self, path: str, text: str) -> None:
        target = self.root / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(text, encoding="utf-8")

    def verify(self, outcome: str) -> None:
        record = {name: "x" for name in VERIFY_FIELDS}
        record.update(record="VR-TIM", references=f"test:{TIM_TEST}", outcome=outcome)
        buffer = io.StringIO()
        writer = csv.DictWriter(buffer, fieldnames=VERIFY_FIELDS, lineterminator="\n")
        writer.writeheader()
        writer.writerow(record)
        self.write("Docs/ledgers/VERIFY_LEDGER.csv", buffer.getvalue())

    def data(self, files: list[tuple[str, int, str]], outputs: list[dict]) -> None:
        listing = "lba\tsize\tform\tpath\n" + "".join(f"{index}\t{size}\t{form}\t{path}\n"
                                                     for index, (path, size, form) in enumerate(files))
        self.write("Native/data/files.tsv", listing)
        self.write("Native/data/manifest.json", json.dumps({"schema_version": 1, "outputs": outputs}))

    def rows(self) -> dict[str, dict[str, str]]:
        return {row["path"]: row for row in read_csv(content.ledger_path(self.root))}

    def edit(self, path: str, changes: dict[str, str]) -> None:
        rows = list(self.rows().values())
        for row in rows:
            if row["path"] == path:
                row.update(changes)
        content.write_ledger(self.root, rows)

    def rules(self) -> list[str]:
        return sorted(issue.rule for issue in content.check(self.root))


class ContentLedgerTests(unittest.TestCase):
    def setUp(self) -> None:
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.fixture = Fixture(Path(directory.name))

    def test_sync_gives_every_disc_file_a_status_and_reason(self) -> None:
        content.sync(self.fixture.root)
        rows = self.fixture.rows()
        self.assertEqual(list(rows), sorted(path for path, _, _ in FILES))
        tim = rows["BG/001OP01A.TIM"]
        self.assertEqual((tim["status"], tim["converter"], tim["decoder"], tim["round_trip"]),
                         ("converted", "tim-png", "Content::DecodeTim", "pass"))
        self.assertEqual(tim["output"], "textures/bg/001OP01A.png;textures/bg/001OP01A.image.json")
        layout = rows["BG/001OP01A.FAR"]
        self.assertEqual((layout["status"], layout["notes"]),
                         ("unconverted", "dependency of image.bg.001op01a; converts under #210"))
        placeholder = rows["EFFECT/PLG000.BIN"]
        self.assertEqual((placeholder["status"], placeholder["kind"], placeholder["converter"], placeholder["notes"]),
                         ("skipped", "placeholder", "n/a", "zero-byte placeholder"))
        self.assertEqual((rows["SYSTEM.CNF"]["status"], rows["SYSTEM.CNF"]["notes"]),
                         ("skipped", content.DROPPED["SYSTEM.CNF"]))
        self.assertIn("extracted in stream form", rows["ENDING/ENDING.XA"]["notes"])
        self.assertEqual((rows["MAP/MAP001.MPD"]["status"], rows["MAP/MAP001.MPD"]["round_trip"]),
                         ("unconverted", "pending"))
        self.assertEqual(self.fixture.rules(), [])

    def test_material_section_does_not_claim_whole_executable_conversion(self) -> None:
        material = {"id": "catalog.items.materials", "source": "SLUS_010.40",
                    "converter": "material-csv", "files": ["catalogs/items/materials.csv"]}
        self.fixture.data([*FILES, ("SLUS_010.40", 337920, "raw")], [OUTPUT, material])
        content.sync(self.fixture.root)
        row = self.fixture.rows()["SLUS_010.40"]
        self.assertEqual((row["status"], row["round_trip"], row["converter"], row["output"]),
                         ("unconverted", "pending", "", ""))
        self.assertIn("partial catalog.items.materials (material-csv; G01905 at 0x3F5DC, 240 bytes)", row["notes"])
        self.assertIn("converts under #500, #502", row["notes"])
        self.assertEqual(self.fixture.rules(), [])

    def test_shared_styles_and_plugin_templates_are_partial_sections(self) -> None:
        battle = "BATTLE/BATTLE.PRG"
        plugins = ["EFFECT/PLG073.BIN", "EFFECT/PLG074.BIN"]
        styles = {"id": "effects.styles", "converter": "effect-templates-json", "source": battle,
                  "files": ["effects/templates/styles.json"]}
        library = {"id": "effects.templates", "converter": "effect-templates-json", "source": plugins[0],
                   "dependencies": [{"source": plugins[1]}], "files": ["effects/templates/library.json"]}
        files = [(path, 8192, "raw") for path in [battle, *plugins]]
        self.fixture.data(files, [styles, library])
        content.sync(self.fixture.root)
        rows = self.fixture.rows()
        for path in [battle, *plugins]:
            self.assertEqual(rows[path]["status"], "unconverted")
            self.assertIn("partial effects.styles" if path == battle else "partial effects.templates", rows[path]["notes"])
        self.fixture.data(files, [dict(styles, source=plugins[0]), library])
        with self.assertRaisesRegex(SystemExit, "invalid shared effect styles registration"):
            content.sync(self.fixture.root)

    def test_learning_section_preserves_other_executable_owners_and_pending_status(self) -> None:
        learning = {"id": "catalog.battle.learning", "source": "SLUS_010.40",
                    "converter": "learning-csv", "files": ["catalogs/battle/break-art-learning.csv"]}
        material = {"id": "catalog.items.materials", "source": "SLUS_010.40",
                    "converter": "material-csv", "files": ["catalogs/items/materials.csv"]}
        self.fixture.data([("SLUS_010.40", 337920, "raw")], [learning, material])
        content.sync(self.fixture.root)
        row = self.fixture.rows()["SLUS_010.40"]
        self.assertEqual((row["status"], row["round_trip"], row["converter"]),
                         ("unconverted", "pending", ""))
        self.assertIn("G01916 at 0x405E4, 80 requirement bytes", row["notes"])
        self.assertIn("G01917 at 0x4065C, 44 requirement bytes", row["notes"])
        self.assertIn("partial catalog.items.materials", row["notes"])
        self.assertEqual(self.fixture.rules(), [])

    def test_iq_dis_images_and_challenge_table_complete_the_source(self) -> None:
        images = [
            {"id": f"image.cube-puzzle.{name}", "source": "SMALL/IQ.DIS",
             "converter": "dis-png",
             "files": [f"textures/dis/cube-puzzle-{name}.png",
                       f"textures/dis/cube-puzzle-{name}.image.json",
                       f"textures/dis/cube-puzzle-{name}.palettes.png"]}
            for name in ("labels", "rank-titles")
        ]
        challenges = {
            "id": "catalog.world.puzzle-challenges",
            "source": "SMALL/IQ.DIS",
            "converter": "dis-puzzle-challenges",
            "files": ["catalogs/world/puzzle-challenges.csv",
                      "catalogs/world/puzzle-challenges.schema.json",
                      "catalogs/world/import/puzzle-challenges.json"],
        }
        self.fixture.write(
            "Native/Content/include/Content/ConversionManifest.hpp",
            'inline constexpr std::array kRequiredConverters{\n'
            '    ConverterVersion{.name = "tim-png", .version = 1},\n'
            '    ConverterVersion{.name = "dis-png", .version = 1},\n'
            '    ConverterVersion{.name = "dis-puzzle-challenges", .version = 1},\n};\n',
        )
        self.fixture.data([*FILES, ("SMALL/IQ.DIS", 67136, "raw")], [OUTPUT, challenges, *images])
        content.sync(self.fixture.root)
        row = self.fixture.rows()["SMALL/IQ.DIS"]
        self.assertEqual((row["status"], row["decoder"], row["converter"], row["round_trip"]),
                         ("converted", "Extract::ConvertDisFile;Extract::DecodePuzzleChallengeRecords",
                          "dis-png;dis-puzzle-challenges", "pending"))
        self.assertEqual(
            row["output"],
            "catalogs/world/puzzle-challenges.csv;catalogs/world/puzzle-challenges.schema.json;"
            "catalogs/world/import/puzzle-challenges.json;"
            "textures/dis/cube-puzzle-labels.png;textures/dis/cube-puzzle-labels.image.json;"
            "textures/dis/cube-puzzle-labels.palettes.png;textures/dis/cube-puzzle-rank-titles.png;"
            "textures/dis/cube-puzzle-rank-titles.image.json;textures/dis/cube-puzzle-rank-titles.palettes.png"
        )
        self.assertNotIn("partial 2 image.cube-puzzle.* images", row["notes"])
        self.assertEqual(self.fixture.rules(), [])

    def test_iq_challenge_table_requires_the_complete_image_set(self) -> None:
        challenges = {
            "id": "catalog.world.puzzle-challenges",
            "source": "SMALL/IQ.DIS",
            "converter": "dis-puzzle-challenges",
            "files": ["catalogs/world/puzzle-challenges.csv"],
        }
        self.fixture.data([*FILES, ("SMALL/IQ.DIS", 67136, "raw")], [OUTPUT, challenges])
        with self.assertRaisesRegex(SystemExit, "challenge table requires its complete DIS image set"):
            content.sync(self.fixture.root)

    def test_only_iq_dis_images_are_section_only(self) -> None:
        attack = {
            "id": "image.time-attack.start-labels",
            "source": "SMALL/ATTACK.DIS",
            "converter": "dis-png",
            "files": ["textures/dis/time-attack-start-labels.png",
                      "textures/dis/time-attack-start-labels.image.json"],
        }
        iq = [
            {"id": f"image.cube-puzzle.{name}", "source": "SMALL/IQ.DIS",
             "converter": "dis-png",
             "files": [f"textures/dis/cube-puzzle-{name}.png",
                       f"textures/dis/cube-puzzle-{name}.image.json"]}
            for name in ("labels", "rank-titles")
        ]
        self.fixture.data([*FILES, ("SMALL/ATTACK.DIS", 66624, "raw"),
                           ("SMALL/IQ.DIS", 67136, "raw")], [OUTPUT, attack, *iq])
        content.sync(self.fixture.root)
        rows = self.fixture.rows()
        self.assertEqual((rows["SMALL/ATTACK.DIS"]["status"],
                          rows["SMALL/ATTACK.DIS"]["converter"],
                          rows["SMALL/ATTACK.DIS"]["output"]),
                         ("converted", "dis-png",
                          "textures/dis/time-attack-start-labels.png;"
                          "textures/dis/time-attack-start-labels.image.json"))
        self.assertEqual(rows["SMALL/IQ.DIS"]["status"], "unconverted")
        self.assertIn("partial 2 image.cube-puzzle.* images (dis-png;",
                      rows["SMALL/IQ.DIS"]["notes"])

    def test_bestiary_conversion_is_accounted_without_inventing_round_trip_evidence(self) -> None:
        bestiary = {"id": "catalog.enemies.bestiary", "source": "SMALL/MON.BIN",
                    "converter": "bestiary-csv", "files": ["catalogs/enemies/bestiary.csv",
                                                        "catalogs/enemies/import/bestiary.json"]}
        self.fixture.write("Native/Content/include/Content/ConversionManifest.hpp",
                           'ConverterVersion{.name = "bestiary-csv", .version = 1},\n')
        self.fixture.data([("SMALL/MON.BIN", 12782, "raw")], [bestiary])
        content.sync(self.fixture.root)
        row = self.fixture.rows()["SMALL/MON.BIN"]
        self.assertEqual((row["status"], row["converter"], row["decoder"], row["round_trip"]),
                         ("converted", "bestiary-csv", "Extract::DecodeBestiary", "pending"))
        self.assertEqual(row["output"],
                         "catalogs/enemies/bestiary.csv;catalogs/enemies/import/bestiary.json")
        self.assertEqual(self.fixture.rules(), [])

    def test_section_converters_refuse_mismatched_sources(self) -> None:
        material = {"id": "catalog.items.materials", "source": "BG/001OP01A.TIM",
                    "converter": "material-csv", "files": ["catalogs/items/materials.csv"]}
        self.fixture.data(FILES, [OUTPUT, material])
        with self.assertRaisesRegex(SystemExit, "invalid section-only conversion registration"):
            content.sync(self.fixture.root)

    def test_native_text_sections_do_not_claim_whole_font_or_text_sources(self) -> None:
        outputs = [{"id": identity, "source": source, "converter": "save-text-json",
                    "files": ["text/strings.en.json"]}
                   for identity, (source, _) in content.TEXT_SECTIONS.items()]
        outputs.append({"id": "text.catalog.en", "source": "MENU/MCMAN.BIN",
                        "converter": "text-catalog-json", "files": ["text/strings.en.json"]})
        self.fixture.data([*FILES, ("MENU/MCMAN.BIN", 3014, "raw"),
                           ("TITLE/TITLE.PRG", 554568, "raw")], [OUTPUT, *outputs])
        content.sync(self.fixture.root)
        for source in ("MENU/MCMAN.BIN", "TITLE/TITLE.PRG"):
            row = self.fixture.rows()[source]
            self.assertEqual((row["status"], row["converter"], row["output"]),
                             ("unconverted", "", ""))
            self.assertIn("partial", row["notes"])
        self.assertEqual(self.fixture.rules(), [])

    def test_complete_setup_text_owner_does_not_claim_the_other_programs(self) -> None:
        self.fixture.write("Native/Content/include/Content/TextCatalogRegistration.hpp",
                           'inline constexpr std::string_view kNativeTextCatalogConverter{"text-catalog-json"};')
        setup = {"source": "MENU/MENU12.BIN", "source_sha256": "a" * 64}
        owner = {**setup, "ids": [f"text.setup.example-{i}" for i in range(87)]}
        path = "Native/data/text/strings.import.json"
        self.fixture.write(path, json.dumps({"owners": {"menu-setup": owner}}))
        shared = {"id": "text.catalog.en", "source": "MENU/MCMAN.BIN", "converter": "text-catalog-json",
                  "files": ["text/strings.en.json", "text/strings.import.json"],
                  "dependencies": [setup, {"source": "MENU/MENU4.PRG"}]}
        self.fixture.data([*FILES, ("MENU/MCMAN.BIN", 3014, "raw"), ("MENU/MENU12.BIN", 2448, "raw"),
                           ("MENU/MENU4.PRG", 23048, "raw")], [OUTPUT, shared])
        content.sync(self.fixture.root)
        rows = self.fixture.rows()
        self.assertEqual(rows["MENU/MENU12.BIN"]["status"], "converted")
        self.assertEqual(rows["MENU/MENU12.BIN"]["round_trip"], "pending")
        self.assertEqual(rows["MENU/MENU4.PRG"]["status"], "unconverted")
        self.assertEqual(self.fixture.rules(), [])
        owner["ids"].pop()
        self.fixture.write(path, json.dumps({"owners": {"menu-setup": owner}}))
        with self.assertRaisesRegex(SystemExit, "incomplete or stale MENU12"):
            content.sync(self.fixture.root)

    def test_item_tables_need_both_contributors_and_their_own_source_hashes(self) -> None:
        self.fixture.write("Native/Content/include/Content/ItemCatalog.hpp",
                           'inline constexpr std::string_view kItemConverterName = "item-csv";')
        self.fixture.write("Native/Content/src/DataStore.cpp",
                           "CatalogRegistration{kItemConverterName, kItemConverterVersion}")
        names = {"source": "MENU/ITEMNAME.BIN", "source_sha256": "a" * 64}
        help_source = {"source": "MENU/ITEMHELP.BIN", "source_sha256": "b" * 64}
        path = "catalogs/items/import/items.json"
        items = {**names, "id": "catalog.items.definitions", "converter": "item-csv", "files": [path]}
        shared = {"id": "text.catalog.en", "converter": "text-catalog-json", "source": "MENU/MCMAN.BIN",
                  "files": ["text/strings.en.json", "text/strings.import.json"], "dependencies": [names, help_source]}
        files = [*FILES, ("MENU/MCMAN.BIN", 3014, "raw"), (names["source"], 12288, "raw"),
                 (help_source["source"], 27580, "raw")]
        self.fixture.data(files, [OUTPUT, items, shared])
        self.fixture.write("Native/data/" + path, json.dumps({**names, "help": help_source}))
        owners = {
            name: {**source, "ids": [f"text.{prefix}.{name}-{i}" for i in range(count)]}
            for name, source, prefix, count in (("items", names, "item", 394),
                                                ("equipment-names", names, "equipment", 118),
                                                ("item-help", help_source, "item", 314),
                                                ("equipment-help", help_source, "equipment", 365))}
        ownership = "Native/data/text/strings.import.json"
        self.fixture.write(ownership, json.dumps({"owners": owners}))
        content.sync(self.fixture.root)
        rows = self.fixture.rows()
        self.assertIn("item-csv", content.runtime_converters(self.fixture.root))
        for source in (names, help_source):
            self.assertEqual(rows[source["source"]]["status"], "converted")
            self.assertIn(path, rows[source["source"]]["output"])
        owners["equipment-help"]["ids"].pop()
        self.fixture.write(ownership, json.dumps({"owners": owners}))
        with self.assertRaisesRegex(SystemExit, "incomplete or stale ITEMHELP"):
            content.sync(self.fixture.root)
        self.fixture.write("Native/data/" + path, json.dumps({**names, "source_sha256": "b" * 64}))
        with self.assertRaisesRegex(SystemExit, "stale item provenance for MENU/ITEMNAME"):
            content.sync(self.fixture.root)

    def test_mcman_requires_the_complete_card_owner_and_matching_provenance(self) -> None:
        source = {"source": "MENU/MCMAN.BIN", "source_sha256": "a" * 64}
        shared = {**source, "id": "text.catalog.en", "converter": "text-catalog-json",
                  "files": ["text/strings.en.json", "text/strings.import.json"]}
        card = {**source, "id": "text.ui.save-screen", "converter": "save-screen",
                "files": ["text/save-screen.import.json"]}
        files = [*FILES, ("MENU/MCMAN.BIN", 3014, "raw")]
        self.fixture.data(files, [OUTPUT, shared, card])
        path = "Native/data/text/strings.import.json"
        owner = {**source, "ids": [f"text.save.screen.example-{i}" for i in range(137)]}
        self.fixture.write(path, json.dumps({"owners": {"save-screen": owner}}))
        content.sync(self.fixture.root)
        row = self.fixture.rows()["MENU/MCMAN.BIN"]
        self.assertEqual(row["status"], "converted")
        self.assertIn("text/strings.en.json", row["output"])
        owner["ids"].pop()
        self.fixture.write(path, json.dumps({"owners": {"save-screen": owner}}))
        with self.assertRaisesRegex(SystemExit, "incomplete or stale MCMAN"):
            content.sync(self.fixture.root)
        card["source_sha256"] = "b" * 64
        self.fixture.data(files, [OUTPUT, shared, card])
        with self.assertRaisesRegex(SystemExit, "stale shared MCMAN"):
            content.sync(self.fixture.root)

    def test_round_trip_passes_only_with_a_passing_record_for_an_existing_test(self) -> None:
        self.fixture.verify("partial")
        content.sync(self.fixture.root)
        self.assertEqual(self.fixture.rows()["BG/001OP01A.TIM"]["round_trip"], "pending")
        self.assertEqual(self.fixture.rules(), [])
        self.fixture.edit("BG/001OP01A.TIM", {"round_trip": "pass"})
        self.assertIn("round-trip-unbacked", self.fixture.rules())
        self.fixture.verify("pass")
        self.fixture.write("Native/Tests/src/ImageTests.cpp", "")
        self.assertIn("round-trip-unbacked", self.fixture.rules())

    def test_check_without_extracted_data_still_enforces_the_row_rules(self) -> None:
        content.sync(self.fixture.root)
        shutil.rmtree(self.fixture.root / "Native" / "data")
        self.assertEqual(self.fixture.rules(), [])
        cases = [
            ("MAP/MAP001.MPD", {"status": "skipped", "decoder": "n/a", "converter": "n/a", "output": "n/a",
                                "round_trip": "n/a"}, "skip-unexplained"),
            ("EFFECT/PLG000.BIN", {"status": "unconverted"}, "skip-missing"),
            ("MAP/MAP001.MPD", {"kind": "zone"}, "kind-mismatch"),
            ("MAP/MAP001.MPD", {"status": "done"}, "status-unknown"),
            ("BG/001OP01A.TIM", {"converter": "gim-png"}, "converter-unknown"),
            ("BG/001OP01A.TIM", {"output": ""}, "output-missing"),
            ("BG/001OP01A.FAR", {"converter": "tim-png"}, "unconverted-resolved"),
        ]
        for path, changes, rule in cases:
            with self.subTest(rule=rule):
                original = dict(self.fixture.rows()[path])
                self.fixture.edit(path, changes)
                self.assertIn(rule, self.fixture.rules())
                self.fixture.edit(path, original)

    def test_check_fails_on_a_ledger_or_summary_the_data_no_longer_gives(self) -> None:
        content.sync(self.fixture.root)
        self.fixture.data([*FILES, ("MAP/MAP002.MPD", 4096, "raw")], [OUTPUT])
        self.assertEqual(self.fixture.rules(), ["ledger-stale"])
        content.sync(self.fixture.root)
        self.fixture.write("Docs/pipeline/MANIFEST_AND_TRACKING.md",
                           f"# Pipeline\n\n{content.SUMMARY_BEGIN}\n\nold\n\n{content.SUMMARY_END}\n")
        self.assertEqual(self.fixture.rules(), ["tracker-stale"])

    def test_a_runtime_converter_without_a_decoder_or_evidence_fails(self) -> None:
        content.sync(self.fixture.root)
        self.fixture.write("Native/Content/include/Content/ConversionManifest.hpp",
                           'ConverterVersion{.name = "tim-png", .version = 1},\n'
                           'ConverterVersion{.name = "gim-png", .version = 1},\n')
        self.assertEqual(self.fixture.rules(), ["converter-untracked"])

    def test_runtime_converters_include_named_required_converter_constants(self) -> None:
        self.fixture.write(
            "Native/Content/include/Content/ConversionManifest.hpp",
            'inline constexpr ConverterVersion kGimCompositionConverter{\n'
            '    .name = "gim-composition", .version = 2,\n'
            '};\n'
            'inline constexpr std::array kRequiredConverters{\n'
            '    ConverterVersion{.name = "tim-png", .version = 2},\n'
            '    kGimCompositionConverter,\n'
            '};\n',
        )
        self.assertEqual(
            content.runtime_converters(self.fixture.root),
            {"gim-composition", "tim-png"},
        )

    def test_an_alias_lists_its_targets_files(self) -> None:
        alias = {"id": "image.bg.002op01a", "source": "BG/002OP01A.TIM", "source_sha256": "0" * 64,
                 "converter": "tim-png", "files": [], "dependencies": [], "alias_of": OUTPUT["id"]}
        self.fixture.data([*FILES, ("BG/002OP01A.TIM", 33312, "raw")], [OUTPUT, alias])
        content.sync(self.fixture.root)
        row = self.fixture.rows()["BG/002OP01A.TIM"]
        self.assertEqual((row["status"], row["output"], row["notes"]),
                         ("converted", "textures/bg/001OP01A.png;textures/bg/001OP01A.image.json",
                          "image.bg.002op01a (alias of image.bg.001op01a)"))
        self.assertEqual(self.fixture.rules(), [])

    def test_an_alias_from_its_targets_file_lists_the_files_once(self) -> None:
        alias = {**OUTPUT, "id": "image.bg.legacy", "files": [], "alias_of": OUTPUT["id"]}
        self.fixture.data(FILES, [OUTPUT, alias])
        content.sync(self.fixture.root)
        rows = self.fixture.rows()
        self.assertEqual(rows["BG/001OP01A.TIM"]["output"],
                         "textures/bg/001OP01A.png;textures/bg/001OP01A.image.json")
        self.assertEqual(rows["BG/001OP01A.FAR"]["notes"], "dependency of image.bg.001op01a; converts under #210")
        self.assertEqual(self.fixture.rules(), [])

    def test_sync_refuses_a_file_no_rule_covers(self) -> None:
        self.fixture.data([*FILES, ("NEW/THING.XYZ", 4, "raw")], [OUTPUT])
        with self.assertRaises(SystemExit):
            content.sync(self.fixture.root)

    def test_only_one_zero_byte_is_a_one_byte_placeholder(self) -> None:
        single = {"SE/EFFECT00.DAT": b"\0", "SE/EFFECT01.DAT": b"\1", "ENDING/NULL.DAT": b"\0"}
        self.fixture.data([*FILES, *((path, 1, "raw") for path in single)], [OUTPUT])
        for path, byte in single.items():
            target = self.fixture.root / "Native" / "data" / "disc" / path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(byte)
        content.sync(self.fixture.root)
        rows = self.fixture.rows()
        self.assertEqual([(rows[path]["status"], rows[path]["kind"], rows[path]["notes"]) for path in single], [
            ("skipped", "placeholder", "one-byte zero placeholder"),
            ("unconverted", "sound-effect sequences", "converts under #501"),
            ("skipped", "filler", content.DROPPED["ENDING/NULL.DAT"]),
        ])
        self.assertEqual(self.fixture.rules(), [])
        shutil.rmtree(self.fixture.root / "Native" / "data")
        self.assertEqual(self.fixture.rules(), [])

    def test_only_empty_help_atlas_banks_are_skipped(self) -> None:
        page = "SMALL/HELP05.HF0"
        atlas = "SMALL/HELP05.HF1"
        unpaired_atlas = "SMALL/HELP06.HF1"
        self.fixture.data(
            [*FILES, (page, 1368, "raw"), (atlas, 8, "raw"),
             (unpaired_atlas, 8, "raw")], [OUTPUT]
        )
        disc = self.fixture.root / "Native" / "data" / "disc"
        (disc / page).parent.mkdir(parents=True, exist_ok=True)
        (disc / page).write_bytes(b"page")
        (disc / atlas).write_bytes(b"\0" * 8)
        (disc / unpaired_atlas).write_bytes(b"\0" * 8)

        content.sync(self.fixture.root)
        row = self.fixture.rows()[atlas]
        self.assertEqual(
            (row["status"], row["kind"], row["notes"]),
            ("skipped", "placeholder", content.HELP_ATLAS_EMPTY_REASON),
        )
        self.assertEqual(self.fixture.rows()[unpaired_atlas]["status"],
                         "unconverted")

        (disc / atlas).write_bytes(b"\0" * 4 + b"\1\0\0\0")
        content.sync(self.fixture.root)
        row = self.fixture.rows()[atlas]
        self.assertEqual((row["status"], row["notes"]),
                         ("unconverted", "converts under #213"))
        self.assertEqual(self.fixture.rules(), [])

    def test_only_an_all_zero_event_slot_is_skipped_and_the_subroutine_is_a_section(self) -> None:
        slots = {"EVENT/0000.EVT": b"\0" * content.EVENT_SLOT_BYTES,
                 "EVENT/0001.EVT": b"\1" + b"\0" * (content.EVENT_SLOT_BYTES - 1)}
        subroutine = {"id": "events.subroutine", "source": "BATTLE/BATTLE.PRG", "converter": "evt-json",
                      "files": ["events/subroutine.json"]}
        self.fixture.data([*FILES, *((path, content.EVENT_SLOT_BYTES, "raw") for path in slots),
                           ("BATTLE/BATTLE.PRG", 600000, "raw")], [OUTPUT, subroutine])
        for path, data in slots.items():
            target = self.fixture.root / "Native" / "data" / "disc" / path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
        content.sync(self.fixture.root)
        rows = self.fixture.rows()
        self.assertEqual([(rows[path]["status"], rows[path]["kind"], rows[path]["notes"]) for path in slots], [
            ("skipped", "placeholder", content.EVENT_SLOT_REASON),
            ("unconverted", "event script", "converts under #202"),
        ])
        program = rows["BATTLE/BATTLE.PRG"]
        self.assertEqual((program["status"], program["converter"]), ("unconverted", ""))
        self.assertIn("partial events.subroutine (evt-json; the built-in event subroutine", program["notes"])
        self.assertEqual(self.fixture.rules(), [])
        shutil.rmtree(self.fixture.root / "Native" / "data")
        self.assertEqual(self.fixture.rules(), [])


if __name__ == "__main__":
    unittest.main()
