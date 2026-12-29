"""Checks the content JSON Schemas against the fixtures the native writer produces."""

import copy
import csv
import hashlib
import json
import random
import re
import unittest
import zlib
from pathlib import Path

from jsonschema import Draft202012Validator
from referencing import Registry, Resource

ROOT = Path(__file__).resolve().parents[2]
SCHEMAS = ROOT / "Native" / "Content" / "schemas"
FIXTURES = ROOT / "Native" / "Tests" / "data"
# A string constant's value, which may wrap after a comment line.
WRAPPED_STRING = r' =\s+(?://[^\n]*\s+)?"([^"]+)"'


def load(path: Path) -> dict:
    return json.loads(path.read_text(encoding="utf-8"))


def schema_validator(
    schema_file: str, referenced: tuple[str, ...] = ()
) -> Draft202012Validator:
    """A validator of schema_file, resolving the schemas it references."""
    schema = load(SCHEMAS / schema_file)
    Draft202012Validator.check_schema(schema)
    registry = Registry()
    for name in referenced:
        other = load(SCHEMAS / name)
        registry = registry.with_resource(other["$id"], Resource.from_contents(other))
    return Draft202012Validator(schema, registry=registry)


class SchemaChecks:
    """Checks one schema against its native header and writer's fixture."""

    schema_file: str
    header: str
    constant: str
    fixture: str
    fixture_directory = "animation"
    referenced: tuple[str, ...] = ()

    @classmethod
    def setUpClass(cls) -> None:
        cls.validator = schema_validator(cls.schema_file, cls.referenced)
        cls.schema = cls.validator.schema
        cls.sample = load(FIXTURES / cls.fixture_directory / cls.fixture)

    def edits(self) -> dict:
        raise NotImplementedError

    def errors(self, document: dict) -> list[str]:
        return [error.message for error in self.validator.iter_errors(document)]

    def test_the_native_writers_fixture_is_valid(self) -> None:
        self.assertEqual(self.errors(self.sample), [])

    def test_the_schema_names_the_native_version(self) -> None:
        header = (
            ROOT / "Native" / "Content" / "include" / "Content" / self.header
        ).read_text(encoding="utf-8")
        name = re.search(self.constant + WRAPPED_STRING, header)
        version = re.search(self.constant + r"Version = (\d+);", header)
        self.assertIsNotNone(name)
        self.assertIsNotNone(version)
        self.assertEqual(self.schema["properties"]["schema"]["const"], name[1])
        self.assertEqual(
            self.schema["properties"]["schema_version"]["const"], int(version[1])
        )

    def test_edits_the_native_reader_rejects_are_invalid(self) -> None:
        for name, edit in self.edits().items():
            with self.subTest(name):
                document = copy.deepcopy(self.sample)
                edit(document)
                self.assertNotEqual(self.errors(document), [])


class ActorAnimationSchemaTests(SchemaChecks, unittest.TestCase):
    """vs.actor-animation (Content/ActorAnimation.hpp)."""

    schema_file = "actor-animation.schema.json"
    header = "ActorAnimation.hpp"
    constant = "kActorAnimationSchema"
    fixture = "sample-bank.json"

    def edits(self) -> dict:
        def event(index: int, **changes):
            def edit(d: dict) -> None:
                d["bank"]["motion"][5]["events"][index].update(changes)

            return edit

        def without_sound(d: dict) -> None:
            d["bank"]["motion"][5]["events"][0].pop("sound")

        def gimmick(command) -> callable:
            return lambda d: d["bank"]["motion"][5]["events"].__setitem__(
                0, {"frame": 1, "op": "gimmick-interaction", "command": command}
            )

        return {
            "a newer version": lambda d: d.update(
                schema_version=d["schema_version"] + 1
            ),
            "the version with numbered gimmick commands": lambda d: d.update(
                schema_version=3
            ),
            "too many bones": lambda d: d.update(bones=42),
            "an uppercase hash": lambda d: d.update(
                source_sha256=d["source_sha256"].upper()
            ),
            "clip 255 in the map": lambda d: d["bank"]["map"].__setitem__(1, 255),
            "an unknown clip member": lambda d: d["bank"]["clips"][0].update(extra=1),
            "a reference without its command": lambda d: d["bank"]["clips"][1].update(
                root={"track": 7}
            ),
            "two initial keys": lambda d: d["bank"]["motion"][1].update(
                raw_scale=[1, 2, 3]
            ),
            "a raw scale past a byte": lambda d: d["bank"]["motion"][4][
                "raw_scale"
            ].__setitem__(1, 256),
            "an event as an array": lambda d: d["bank"]["motion"][5][
                "events"
            ].__setitem__(2, [5, 0]),
            "an unknown op name": event(0, op="play-sound"),
            "a named op as its number": event(0, op=4),
            "a sound past a byte": event(0, sound=256),
            "a field the op does not take": event(0, volume=1),
            "bytes beside a named field": event(0, bytes=[9]),
            "a named op without its field": without_sound,
            "a vertex delta past its range": event(
                2, op="move-vertex-y", vertex=1, delta=64
            ),
            "an argument byte past 255": event(1, bytes=[256]),
            "a named gimmick command as its number": gimmick(2),
            "an unknown gimmick command": gimmick("carry"),
            "a gimmick command past a byte": gimmick(256),
            "uppercase unread bytes": lambda d: d["bank"]["motion"][8].update(
                unread="ABCD"
            ),
            "half an unread byte": lambda d: d["bank"]["motion"][8].update(
                unread="abc"
            ),
            "a fractional delta": lambda d: d["bank"]["motion"][1]["commands"][0][
                "delta_per_frame"
            ].update(x=1.5),
            "a zero frame count": lambda d: d["bank"]["motion"][0]["commands"][0].update(frames=0),
            "legacy numeric flags": lambda d: d["bank"]["clips"][0].update(flags=3),
            "an unknown flag": lambda d: d["bank"]["clips"][0].update(flags=["unknown"]),
            "a repeated flag": lambda d: d["bank"]["clips"][0].update(flags=["scale_tracks", "scale_tracks"]),
            "a missing axis": lambda d: d["bank"]["motion"][0]["commands"][0]["delta_per_frame"].pop("x"),
        }

    def test_every_event_form_the_native_writer_uses_is_valid(self) -> None:
        events = [
            {"frame": 1, "op": "move-vertex", "vertex": 261, "x": -64, "y": -1, "z": -128},
            {"frame": 1, "op": "move-vertex-y", "vertex": 300, "delta": -3},
            {"frame": 9, "op": "shadow-radius", "expand_rate": 4660, "shrink_rate": 43981, "frames": 7},
            {"frame": 2, "op": "play-sound-pair", "bytes": []},
            {"frame": 2, "op": "initialize-pose", "bytes": [7]},
            {"frame": 3, "op": "gimmick-interaction", "command": "lift"},
            {"frame": 3, "op": "gimmick-interaction", "command": "drop"},
            {"frame": 3, "op": "gimmick-interaction", "command": "push"},
            {"frame": 3, "op": "gimmick-interaction", "command": 7},
            {"frame": 4, "op": 3},
            {"frame": 4, "op": 200, "bytes": [6]},
            {"frame": 5, "op": "end"},
        ]
        document = copy.deepcopy(self.sample)
        document["bank"]["motion"][5]["events"] = events
        self.assertEqual(self.errors(document), [])

    def test_the_event_ops_match_the_native_table(self) -> None:
        """Each op's name and named fields are those of Content/SeqEventForms.cpp."""
        source = (ROOT / "Native" / "Content" / "src" / "SeqEventForms.cpp").read_text(
            encoding="utf-8"
        )
        table = source[source.index("kForms{") : source.index("kNoForm =")]
        kinds = {
            "Byte": "byte",
            "SignedByte": "int8",
            "Word": "halfword",
            "GimmickCommand": "gimmickCommand",
        }
        native = {}
        for _kind, op, name, arguments in re.findall(
            r'(Form|Skipped)\((\d+),\s*"([^"]+)"((?:,\s*\w+\("[^"]+"\))*)\)', table
        ):
            fields = []
            for field_kind, field in re.findall(r'(\w+)\("([^"]+)"\)', arguments):
                if field_kind == "VertexMove":
                    fields += [("vertex", "vertex"), (field, "vertexDelta")]
                else:
                    fields.append((field, kinds[field_kind]))
            native[name] = (int(op), fields)
        defs = self.schema["$defs"]
        names, numbers = defs["eventOp"]["oneOf"]
        self.assertEqual(names["enum"], list(native))
        self.assertEqual(numbers["not"]["enum"], [op for op, _ in native.values()])
        schema = {name: [] for name in names["enum"]}
        for rule in defs["event"]["allOf"]:
            fields = [
                (field, value["$ref"].rsplit("/", 1)[1])
                for field, value in rule["then"]["properties"].items()
            ]
            self.assertEqual(rule["then"]["else"]["required"], [f for f, _ in fields])
            for name in rule["if"]["properties"]["op"]["enum"]:
                schema[name] = fields
        self.assertEqual(schema, {name: fields for name, (_, fields) in native.items()})


class AnimationSetSchemaTests(SchemaChecks, unittest.TestCase):
    """vs.animation-set (Content/AnimationSet.hpp)."""

    schema_file = "animation-set.schema.json"
    header = "AnimationSet.hpp"
    constant = "kAnimationSetSchema"
    fixture = "sample-set.json"
    referenced = ("actor-animation.schema.json",)

    def edits(self) -> dict:
        return {
            "a newer version": lambda d: d.update(
                schema_version=d["schema_version"] + 1
            ),
            "an older version": lambda d: d.update(schema_version=2),
            "an uppercase hash": lambda d: d.update(
                source_sha256=d["source_sha256"].upper()
            ),
            "selector 65535": lambda d: d["entries"][0].update(
                source_selector=65535
            ),
            "a legacy selector member": lambda d: d["entries"][0].update(
                selector=129
            ),
            "texture row 255": lambda d: d["entries"][1].update(
                source_texture_row=255
            ),
            "too many bones": lambda d: d["entries"][0].update(bones=42),
            "a missing skeleton": lambda d: d["entries"][0].pop("skeleton"),
            "a missing parent list": lambda d: d["entries"][0]["skeleton"].pop(
                "parent_joints"
            ),
            "a parent for the root": lambda d: d["entries"][0]["skeleton"].update(
                parent_joints=[0, 0]
            ),
            "a negative parent": lambda d: d["entries"][0]["skeleton"].update(
                parent_joints=[None, -1]
            ),
            "an unknown entry member": lambda d: d["entries"][0].update(extra=1),
            "a missing texture row": lambda d: d["entries"][0].pop(
                "source_texture_row"
            ),
            "a missing actor model list": lambda d: d["entries"][0].pop(
                "actor_models"
            ),
            "no actor models": lambda d: d["entries"][0].update(actor_models=[]),
            "an entry texture region": lambda d: d["entries"][0].update(
                texture_region=None
            ),
            "a missing texture binding": lambda d: d["entries"][0][
                "actor_models"
            ][0].pop("texture_region"),
            "a non-ID actor model": lambda d: d["entries"][0]["actor_models"][
                0
            ].update(model="Not An ID"),
            "a wide legacy model": lambda d: d["entries"][0]["actor_models"][
                0
            ].update(legacy_model_id=65536),
            "an empty region model": lambda d: d["entries"][1]["actor_models"][0][
                "texture_region"
            ].update(model=""),
            "a negative region origin": lambda d: d["entries"][1]["actor_models"][
                0
            ]["texture_region"].update(origin_y=-1),
            "an excessive region origin": lambda d: d["entries"][1][
                "actor_models"
            ][0]["texture_region"].update(origin_y=4294967296),
            "entries not an array": lambda d: d.update(entries={}),
            "clip 255 in a bank's map": lambda d: d["entries"][1]["bank"][
                "map"
            ].__setitem__(1, 255),
        }

    def test_unavailable_source_mappings_have_checked_provenance(self) -> None:
        document = copy.deepcopy(self.sample)
        document["entries"][0]["bank"]["map"][1] = {"unavailable_source_clip": 3}
        self.assertEqual(self.errors(document), [])
        for mapping in (
            {"unavailable_source_clip": 255},
            {"unavailable_source_clip": -1},
            {"unavailable_source_clip": None},
            {"unavailable_source_clip": 1.5},
            {"unavailable_source_clip": 3, "clip": 0},
            {},
        ):
            with self.subTest(mapping=mapping):
                document["entries"][0]["bank"]["map"][1] = mapping
                self.assertNotEqual(self.errors(document), [])

    def test_native_sets_can_exceed_the_legacy_entry_table(self) -> None:
        document = copy.deepcopy(self.sample)
        for selector in range(0x100, 0x114):
            entry = copy.deepcopy(self.sample["entries"][0])
            entry["source_selector"] = selector
            entry["actor_models"] = [
                {
                    "model": f"model.test.{selector:x}",
                    "legacy_model_id": selector,
                    "texture_region": None,
                }
            ]
            document["entries"].append(entry)
        self.assertEqual(self.errors(document), [])

    def test_natively_authored_entries_need_no_source_selector(self) -> None:
        document = copy.deepcopy(self.sample)
        document["entries"][1]["source_selector"] = None
        document["entries"][1]["source_texture_row"] = None
        self.assertEqual(self.errors(document), [])
        del document["entries"][1]["source_selector"]
        self.assertNotEqual(self.errors(document), [])

    def test_native_texture_regions_do_not_require_legacy_row_placement(self) -> None:
        document = copy.deepcopy(self.sample)
        document["entries"][1]["source_texture_row"] = None
        document["entries"][1]["actor_models"][0]["texture_region"] = {
            "model": "model.authored",
            "origin_y": 512,
        }
        self.assertEqual(self.errors(document), [])


class ActorArchetypeSchemaTests(SchemaChecks, unittest.TestCase):
    """vs.actor-archetype (Content/ActorArchetype.hpp)."""

    schema_file = "actor-archetype.schema.json"
    header = "ActorArchetype.hpp"
    constant = "kActorArchetypeSchema"
    fixture = "sample-archetype.json"
    referenced = ("actor-animation.schema.json",)

    def edits(self) -> dict:
        return {
            "a newer version": lambda d: d.update(
                schema_version=d["schema_version"] + 1
            ),
            "the version with numbered gimmick commands": lambda d: d.update(
                schema_version=4
            ),
            "an uppercase hash": lambda d: d.update(
                source_sha256=d["source_sha256"].upper()
            ),
            "header byte 256": lambda d: d["header"].update(model_id=256),
            "an unknown header member": lambda d: d["header"].update(extra=1),
            "a missing header member": lambda d: d["header"].pop("blade"),
            "a shield item number": lambda d: d["header"].update(shield=127),
            "an uppercase blade id": lambda d: d["header"].update(
                blade="Blade.Rapier"
            ),
            "a movement class number": lambda d: d["header"].update(
                movement_class=2
            ),
            "an unknown movement flag": lambda d: d["header"].update(
                movement_class="walk|hover"
            ),
            "no weapon category": lambda d: d["header"].update(
                weapon_category="none"
            ),
            "a material number": lambda d: d["header"].update(shield_material=4),
            "an uppercase id": lambda d: d.update(body={"model": "Model.OBJ.4F"}),
            "a body file in another directory": lambda d: d.update(
                body={"file": "../4F.gltf"}
            ),
            "a body both named and own": lambda d: d.update(
                body={"file": "Z.gltf", "model": "model.obj.4f"}
            ),
            "a weapon bank": lambda d: d.update(weapon={"animation": "m"}),
            "a shield number": lambda d: d.update(shield=1),
            "too many bones": lambda d: d["battle_animation"].update(bones=42),
            "clip 255 in a bank's map": lambda d: d["battle_animation"]["bank"][
                "map"
            ].__setitem__(1, 255),
            "an unknown member": lambda d: d.update(extra=1),
        }


class AudioSequenceSchemaTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.validator = schema_validator("audio/sequence.schema.json")

    def test_music_and_effect_oscillators_have_distinct_controls(self) -> None:
        event = {"op": "vibrato", "period_ticks": 512, "waveform": 4, "delay_ticks": 3}
        document = {
            "schema": "vs.audio-sequence",
            "schema_version": 1,
            "id": "sequence.test",
            "tracks": [{"events": [event, {"op": "finish"}]}],
            "music": {
                "sequence_id": 1, "sample_bank": 2, "reverb_mode": 0,
                "keyed": [], "allocated": [], "resume_key_on": [], "push_release": [],
                "patches": [], "drums": [],
            },
            "channels": [],
        }
        self.validator.validate(document)
        del document["music"], document["channels"]
        document["sounds"] = []
        self.assertFalse(self.validator.is_valid(document))
        del event["delay_ticks"]
        event.update(initial_depth=48, absolute_pitch_scale=True)
        self.validator.validate(document)

    def test_branch_offsets_and_anonymous_arguments_are_not_authoring(self) -> None:
        event = {"op": "jump", "target": "refrain", "label": "refrain"}
        document = {
            "schema": "vs.audio-sequence", "schema_version": 1, "id": "sequence.bell",
            "tracks": [{"events": [event]}], "sounds": [],
        }
        self.validator.validate(document)
        event["target"] = -2
        self.assertFalse(self.validator.is_valid(document))
        event.update(target="refrain", args=[2])
        self.assertFalse(self.validator.is_valid(document))


class AudioBankSchemaTests(SchemaChecks, unittest.TestCase):
    """vs.audio-bank (Content/AudioBankJson.hpp)."""

    schema_file = "audio-bank.schema.json"
    header = "AudioBankJson.hpp"
    constant = "kAudioBankSchema"
    fixture_directory = "audio"
    fixture = "sample-sound-bank.json"

    def edits(self) -> dict:
        def envelope(**changes):
            def edit(d: dict) -> None:
                d["instruments"][0]["envelope"].update(changes)

            return edit

        def articulation(**changes):
            def edit(d: dict) -> None:
                d["instruments"][2]["akao3_articulation"].update(changes)

            return edit

        return {
            "a newer version": lambda d: d.update(schema_version=3),
            "a version 1 bank": lambda d: d.update(version=1),
            "slot 256": lambda d: d.update(first_instrument=256),
            "a negative destination": lambda d: d.update(source_destination=-1),
            "no instruments": lambda d: d.update(instruments=[]),
            "a fine tune past a halfword": lambda d: d["instruments"][0].update(
                fine_tune=32768
            ),
            "a fractional root note": lambda d: d["instruments"][0].update(
                root_note=1.5
            ),
            "an ADSR word": lambda d: d["instruments"][0].update(adsr_upper=24516),
            "a disc record": lambda d: d["instruments"][0].update(
                source_record=[0] * 16
            ),
            "a numbered availability": lambda d: d["instruments"][0].update(
                available=1
            ),
            "an attack rate past 127": envelope(attack_rate=128),
            "a decay rate past 15": envelope(decay_rate=16),
            "a release rate past 31": envelope(release_rate=32),
            "an unknown curve": envelope(release_curve="logarithmic"),
            "a numbered direction": envelope(sustain_direction=1),
            "a missing envelope member": lambda d: d["instruments"][0][
                "envelope"
            ].pop("sustain_level"),
            "eleven pitches": articulation(pitch_table=[1048576] * 11),
            "a numbered mode": articulation(attack_mode=1),
            "an unknown mode": articulation(release_mode="fast"),
        }


class AudioStreamSchemaTests(SchemaChecks, unittest.TestCase):
    """vs.audio-stream (Content/AudioStreamJson.hpp)."""

    schema_file = "audio-stream.schema.json"
    header = "AudioStreamJson.hpp"
    constant = "kAudioStreamSchema"
    fixture_directory = "audio"
    fixture = "sample-audio-stream.json"

    def test_native_loops_use_pcm_frames(self) -> None:
        for channels, loop in ((1, 14), (2, 28)):
            with self.subTest(channels=channels):
                document = dict(self.sample, channels=channels, frames=3641, loop_frame=loop)
                self.assertEqual(self.errors(document), [])

    def edits(self) -> dict:
        return {
            "a newer version": lambda d: d.update(schema_version=3),
            "a version 1 stream": lambda d: d.update(version=1),
            "the header bytes": lambda d: d.update(source_header=[0] * 64),
            "an uppercase id": lambda d: d.update(id="04D33B9AC03EF31E"),
            "a short id": lambda d: d.update(id="04d33b9a"),
            "three channels": lambda d: d.update(channels=3),
            "empty stream": lambda d: d.update(frames=0),
            "a pitch past 16384": lambda d: d.update(spu_pitch=16385),
            "a zero pitch": lambda d: d.update(spu_pitch=0),
            "a numbered repeat": lambda d: d.update(repeat=1),
            "a fractional stereo loop": lambda d: d.update(loop_frame=28.5),
            "a loop without repeat": lambda d: d.update(repeat=False),
            "a negative mono loop": lambda d: d.update(
                channels=1, loop_frame=-1
            ),
            "no start page": lambda d: d.pop("start_page"),
        }


class RoomEffectsSchemaTests(SchemaChecks, unittest.TestCase):
    """The room effects member (Content/RoomEffects.hpp)."""

    schema_file = "rooms/room-effects.schema.json"
    header = "RoomEffects.hpp"
    constant = ""
    fixture_directory = "rooms"
    fixture = "room-effects.json"

    def test_the_schema_names_the_native_version(self) -> None:
        """A room member has no version of its own; the room document does."""

    def edits(self) -> dict:
        def set_command(index: int, **values) -> callable:
            return lambda d: d["effect_scripts"][0]["commands"][index].update(
                values
            )

        return {
            "an unknown member": lambda d: d.update(extra=1),
            "no texture effects": lambda d: d.pop("texture_effects"),
            "an unknown kind": lambda d: d["texture_effects"][0].update(
                kind="spin"
            ),
            "a polygon with a triangle and a quad": lambda d: d[
                "texture_effects"
            ][0]["polygon"].update(quad=0),
            "a polygon with neither": lambda d: d["texture_effects"][0][
                "polygon"
            ].pop("triangle"),
            "four corners on a triangle": lambda d: d["texture_effects"][0][
                "corners"
            ].append([1, 1]),
            "three corners on a quad": lambda d: d["texture_effects"][3][
                "corners"
            ].pop(),
            "frames with no columns": lambda d: d["texture_effects"][0].update(
                columns=0
            ),
            "images with cells and a band step": lambda d: d["texture_effects"][
                1
            ].update(band_step=2),
            "images with neither": lambda d: d["texture_effects"][2].pop(
                "band_step"
            ),
            "a step past a signed byte": lambda d: d["texture_effects"][3][
                "step"
            ].__setitem__(0, 200),
            "a swing member on a scroll": lambda d: d["texture_effects"][3].update(
                axis="x"
            ),
            "an unknown axis": lambda d: d["texture_effects"][4].update(axis="w"),
            "a short light triangle": lambda d: d["lighting"]["floor"][0][
                "corners"
            ].pop(),
            "a colour past a byte": lambda d: d["lighting"]["fallback"][
                "rgb"
            ].__setitem__(0, 256),
            "an authored fallback code": lambda d: d["lighting"]["fallback"].update(
                code=48
            ),
            "an unknown op": set_command(0, op="spin"),
            "a member another op takes": set_command(1, group=1),
            "a duration that is neither": set_command(1, duration="forever"),
            "an end label": set_command(2, label="end"),
            "an empty jump target": set_command(7, to=""),
            "an unknown motion": set_command(1, motion="float"),
            "an unknown sound mode": set_command(2, mode="loud"),
            "a sound past a halfword": set_command(2, sound=65536),
            "65 texture effects": lambda d: d["texture_effects"].extend(
                [d["texture_effects"][0]] * (65 - len(d["texture_effects"]))
            ),
            "37 scripts": lambda d: d["effect_scripts"].extend(
                [d["effect_scripts"][0]] * (37 - len(d["effect_scripts"]))
            ),
            "a start-effect of both kinds": set_command(4, script=0),
            "a negative object": lambda d: d["effect_scripts"][0][
                "objects"
            ].__setitem__(1, -1),
        }


class RoomEffectsImportSchemaTests(SchemaChecks, unittest.TestCase):
    """The room effects import member (Content/RoomEffects.hpp)."""

    schema_file = "rooms/room-effects-import.schema.json"
    header = "RoomEffects.hpp"
    constant = ""
    fixture_directory = "rooms"
    fixture = "room-effects-import.json"

    def test_the_schema_names_the_native_version(self) -> None:
        """A room member has no version of its own; the room document does."""

    def edits(self) -> dict:
        return {
            "an unknown member": lambda d: d.update(extra=1),
            "no script commands": lambda d: d.pop("script_commands"),
            "short padding": lambda d: d["texture_effects"][2]["padding"].pop(),
            "an unknown texture member": lambda d: d["texture_effects"][0].update(
                x=1
            ),
            "no slot": lambda d: d["texture_effects"][0].pop("slot"),
            "an unknown layer": lambda d: d["lighting_corner_tags"][0].update(
                layer="wall"
            ),
            "a tag past a byte": lambda d: d["lighting_corner_tags"][0][
                "tags"
            ].__setitem__(0, 256),
            "a fallback code past a byte": lambda d: d.update(
                lighting_fallback_code=256
            ),
            "a rotation half past a halfword": lambda d: d["script_commands"][0][
                "rotation_high"
            ].__setitem__(0, 70000),
            "band cells without columns": lambda d: d["texture_effects"][1][
                "band_cells"
            ].pop("columns"),
        }


class RoomGeometrySchemaTests(SchemaChecks, unittest.TestCase):
    """The room geometry member (Content/RoomGeometry.hpp RoomGeometryJson)."""

    schema_file = "rooms/room-geometry.schema.json"
    fixture_directory = "rooms"
    fixture = "room-geometry.json"

    def test_the_schema_names_the_native_version(self) -> None:
        """A member of the room document, which carries the version."""

    def edits(self) -> dict:
        return {
            "another model file": lambda d: d.update(model="other.gltf"),
            "a model number": lambda d: d.update(model=1),
            "no model": lambda d: d.pop("model"),
            "an unknown member": lambda d: d.update(extra=1),
        }


class RoomGeometryImportSchemaTests(SchemaChecks, unittest.TestCase):
    """The room geometry import member (RoomGeometryImportJson)."""

    schema_file = "rooms/room-geometry-import.schema.json"
    fixture_directory = "rooms"
    fixture = "room-geometry-import.json"

    def test_the_schema_names_the_native_version(self) -> None:
        """A member of the room import record, which carries the version."""

    def edits(self) -> dict:
        return {
            "another view": lambda d: d["groups"][2].update(view_init="other"),
            "a numbered flag": lambda d: d["groups"][0].update(flag_0200=1),
            "no view": lambda d: d["groups"][0].pop("view_init"),
            "an unknown group member": lambda d: d["groups"][0].update(extra=1),
            "groups as an object": lambda d: d.update(groups={}),
            "no groups": lambda d: d.pop("groups"),
        }


class RoomGeometryGltfSchemaTests(SchemaChecks, unittest.TestCase):
    """vs.room-geometry-gltf (Content/RoomGeometry.hpp RoomGeometryFiles)."""

    schema_file = "rooms/room-geometry-gltf.schema.json"
    fixture_directory = "rooms"
    fixture = "room-geometry.gltf"

    def test_the_schema_names_the_native_version(self) -> None:
        header = (
            ROOT / "Native" / "Content" / "include" / "Content" / "RoomGeometry.hpp"
        ).read_text(encoding="utf-8")
        name = re.search("kRoomGeometryGltfSchema" + WRAPPED_STRING, header)
        version = re.search(r"kRoomGeometryGltfSchemaVersion = (\d+);", header)
        self.assertIsNotNone(name)
        self.assertIsNotNone(version)
        payload = self.schema["properties"]["asset"]["properties"]["extras"][
            "properties"
        ]["vs"]["properties"]
        self.assertEqual(payload["schema"]["const"], name[1])
        self.assertEqual(payload["schema_version"]["const"], int(version[1]))

    def test_the_extractors_label_is_valid(self) -> None:
        # VS.Extract's labels pass names every glTF payload (#588).
        document = copy.deepcopy(self.sample)
        document["asset"]["extras"]["vs"]["display_name"] = (
            "Nature's Womb (MAP/MAP350.MPD)"
        )
        self.assertEqual(self.errors(document), [])

    def edits(self) -> dict:
        def group(**changes):
            return lambda d: d["nodes"][1]["extras"]["vs"].update(changes)

        def material(index: int, **changes):
            return lambda d: d["materials"][index]["extras"]["vs"].update(changes)

        def primitive(edit):
            return lambda d: edit(d["meshes"][0]["primitives"][0])

        return {
            "a newer version": lambda d: d["asset"]["extras"]["vs"].update(
                schema_version=3
            ),
            "the numbered facing mask version": lambda d: d["asset"]["extras"][
                "vs"
            ].update(schema_version=1),
            "a numeric label": lambda d: d["asset"]["extras"]["vs"].update(
                display_name=1
            ),
            "an unturned room": lambda d: d["nodes"][0].update(
                rotation=[0.0, 0.0, 0.0, 1.0]
            ),
            "subdivision 4": group(subdivision=4),
            "a culled yaw of 30": group(culled_camera_yaws=[30]),
            "a repeated culled yaw": group(culled_camera_yaws=[0, 0]),
            "the old facing mask": lambda d: (
                d["nodes"][1]["extras"]["vs"].pop("culled_camera_yaws"),
                group(facing_mask=15)(d),
            ),
            "an unknown group member": group(extra=1),
            "a fractional origin": lambda d: d["nodes"][1].update(
                translation=[0.5, 0, 0]
            ),
            "an opaque material that blends": material(1, blend="add"),
            "a blending material that does not": material(2, blend="opaque"),
            "an image and a page": material(1, page=8),
            "neither image nor page": lambda d: d["materials"][0]["extras"][
                "vs"
            ].pop("page"),
            "a page past 15": material(0, page=16),
            "a pentagon": primitive(
                lambda p: p["extras"]["vs"].update(polygons=[["pentagon", 0]])
            ),
            "lines": primitive(lambda p: p.update(mode=1)),
            "no colours": primitive(lambda p: p["attributes"].pop("COLOR_0")),
            "an unknown member": lambda d: d.update(extra=1),
        }


class RoomNavigationSchemaTests(SchemaChecks, unittest.TestCase):
    """The navigation member of vs.room (Content/RoomNavigation.hpp)."""

    schema_file = "rooms/room-navigation.schema.json"
    fixture_directory = "rooms"
    fixture = "room-navigation.json"

    def test_the_schema_names_the_native_version(self) -> None:
        """A room member has no version of its own; vs.room names it."""

    def edits(self) -> dict:
        def tile_cell(**changes):
            return lambda d: d["tiles"][0][0].update(changes)

        def end(**changes):
            return lambda d: d["ai"]["routes"][0]["ends"][0].update(changes)

        return {
            "an unknown member": lambda d: d.update(extra=1),
            "no locks": lambda d: d.pop("locks"),
            "a renamed floor PNG": lambda d: d["collision"].update(
                floor_samples="floor.png"
            ),
            "a zero-column grid": lambda d: d["collision"].update(columns=0),
            "an unknown passability": tile_cell(passability="half"),
            "an unknown cell member": tile_cell(extra=True),
            "a numeric slope": tile_cell(slope=1),
            "a tile with three axes": lambda d: d["camera_bounds"].update(
                min=[0, 0, 0]
            ),
            "both a step length and a gate": end(platform_gate=1),
            "a step kind past 3": end(step_kind=4),
            "a zero step length": end(step_length=0),
            "three route ends": lambda d: d["ai"]["routes"][0]["ends"].append(
                d["ai"]["routes"][0]["ends"][0]
            ),
            "link 2": lambda d: d["ai"]["platform_links"][0].update(link=2),
            "a direction past a byte": lambda d: d["ai"]["blocked_directions"][
                0
            ].__setitem__(0, 256),
            "a trap and a save point": lambda d: d["floor_triggers"][0].update(
                save_point=3
            ),
            "save point 0": lambda d: d["floor_triggers"][2].update(save_point=0),
            "an unknown AI mark": lambda d: d["floor_triggers"][0]["trap"].update(
                ai_mark="flag_400"
            ),
            "a numbered trap action": lambda d: d["floor_triggers"][0][
                "trap"
            ].update(action=9),
            "a trap kind": lambda d: d["floor_triggers"][0]["trap"].update(kind=3),
            "an item lock without an item": lambda d: d["locks"][0].update(
                item=None
            ),
            "a numbered item": lambda d: d["locks"][0].update(item=459),
            "an unknown companion": lambda d: d["locks"][0].update(
                companion="up"
            ),
            "a camera yaw of 30": lambda d: d["view_occlusion"][0].update(
                camera_yaw=30
            ),
            "the numbered facing": lambda d: (
                d["view_occlusion"][0].pop("camera_yaw"),
                d["view_occlusion"][0].update(facing=5),
            ),
            "a middle camera": lambda d: d["view_occlusion"][0].update(
                camera="middle"
            ),
            "a negative group": lambda d: d["view_occlusion"][0][
                "hide_groups"
            ].append(-1),
            "one waypoint": lambda d: d["platforms"][0]["waypoints"].pop(),
            "a two-axis position": lambda d: d["platforms"][0]["waypoints"][0].update(
                position=[1.0, 2.0]
            ),
            "a docked deck": lambda d: d["platforms"][0]["deck_cell"].update(
                door=True
            ),
            "the old terrain classes": tile_cell(ai_terrain_classes=1),
            "a numbered exposed flag": tile_cell(ai_target_exposed=1),
        }


class RoomNavigationImportSchemaTests(SchemaChecks, unittest.TestCase):
    """The navigation member of vs.room-import (Content/RoomNavigation.hpp)."""

    schema_file = "rooms/room-navigation-import.schema.json"
    fixture_directory = "rooms"
    fixture = "room-navigation-import.json"

    def test_the_schema_names_the_native_version(self) -> None:
        """A room member has no version of its own; vs.room-import names it."""

    def edits(self) -> dict:
        return {
            "an unknown member": lambda d: d.update(extra=1),
            "no cell bits": lambda d: d.pop("cell_bits"),
            "uppercase bytes": lambda d: d.update(ai_stale="FF"),
            "half a byte": lambda d: d.update(ai_tail="abc"),
            "bytes as numbers": lambda d: d.update(section7=[1, 0]),
            "a negative cell": lambda d: d["cell_bits"][0].update(cell=-1),
            "a reserved word past 16 bits": lambda d: d[
                "gate_end_reserved"
            ].__setitem__(0, 65536),
            "a fractional value": lambda d: d["lock_activations"][0].update(
                value=1.5
            ),
            "a platform without slots": lambda d: d["platforms"][0].pop(
                "unused_slots"
            ),
            "null unused slots": lambda d: d["platforms"][0].update(
                unused_slots=None
            ),
        }


class RoomGameplaySchemaTests(SchemaChecks, unittest.TestCase):
    """The room "gameplay" member (Content/RoomGameplay.hpp)."""

    schema_file = "rooms/room-gameplay.schema.json"
    fixture_directory = "rooms"
    fixture = "room-gameplay.json"
    referenced = ("events/event-script.schema.json",)

    def test_the_schema_names_the_native_version(self) -> None:
        pass

    def edits(self) -> dict:
        def door(d: dict) -> dict:
            return d["doors"][0]

        def container(d: dict) -> dict:
            return d["containers"][0]

        def condition(d: dict) -> dict:
            return d["triggers"][0]["when"][0]

        def enemy(d: dict) -> dict:
            return d["placements"][0]

        def untemplated(**changes):
            def edit(d: dict) -> None:
                enemy(d).update(enemy=None, **changes)
                enemy(d).pop("template")

            return edit

        def entry(d: dict) -> dict:
            return door(d)["entry"]

        def weather(d: dict) -> dict:
            return d["environment"]["weather"]

        return {
            "an unknown member": lambda d: d.update(extra=1),
            "no loot member": lambda d: d.pop("loot"),
            "a door without a gate member": lambda d: door(d).pop("gate"),
            "a negative door tile": lambda d: door(d)["tile"].update(x=-1),
            "a drop in on layer 2": lambda d: entry(d).update(drops_in=True),
            "an entry on layer 7": lambda d: entry(d)["tile"].update(layer=7),
            "an entry without drops_in": lambda d: entry(d).pop("drops_in"),
            "the numbered entry surface": lambda d: entry(d).update(surface=2),
            "the old wind strength": lambda d: weather(d).update(
                wind_strength=weather(d).pop("wind_elevation")
            ),
            "an uppercase colour": lambda d: d["environment"]["sky"].update(
                zenith="#ABCDEF"
            ),
            "two sky angles": lambda d: d["environment"]["sky"].update(
                rotation=[0, 0]
            ),
            "workshop 7": lambda d: d["environment"].update(workshop=7),
            "an unknown weather": lambda d: d["environment"]["weather"].update(
                kind="hail"
            ),
            "drift interval 4": lambda d: d["environment"]["weather"][
                "intensity"
            ].update(interval=4),
            "a two-corner triangle": lambda d: d["minimap"][0][
                "triangles"
            ].append([0, 1]),
            "an unknown door state": lambda d: d["minimap"][0]["doors"][0][
                "state"
            ].append("open"),
            "a keyed chest without its item": lambda d: container(d).update(
                required_item=None
            ),
            "an unlocked chest naming an item": lambda d: container(d).update(
                lock="none"
            ),
            "a loot chest on a storage flag": lambda d: container(d)[
                "contents"
            ].update(flag=64),
            "raw room sound programs": lambda d: d["sound_effects"].__setitem__(
                0, {"sample_bank": 200, "entries": 1, "programs": "04"}
            ),
            "a trigger on nothing": lambda d: d["triggers"][0].update(on=[]),
            "an unknown request": lambda d: d["triggers"][0].update(
                on=["door-open"]
            ),
            "a run with both targets": lambda d: d["triggers"][0]["run"].update(
                event=1
            ),
            "an unknown condition": lambda d: condition(d).update(
                condition="weather"
            ),
            "a player tile with one operand": lambda d: condition(d).update(
                operands=[3]
            ),
            "an operand past a byte": lambda d: condition(d).update(
                operands=[3, 256]
            ),
            "missing tile axis": lambda d: condition(d)["operands"].pop("tile_z"),
            "foreign trigger operand": lambda d: condition(d)["operands"].update(
                actor={"slot": 2}
            ),
            "unknown comparison": lambda d: condition(d).update(
                condition="flag-immediate",
                operands={"test": "near", "flag": 1, "immediate": 3},
            ),
            "actor slot past the roster": lambda d: condition(d).update(
                condition="actor-retention", operands={"actor": {"slot": 32}}
            ),
            "an unknown script operation": lambda d: d["entry_script"][
                "instructions"
            ][0].update(op="wait_forever"),
            "actor slot 1": lambda d: enemy(d).update(slot=1),
            "an enemy naming no definition": lambda d: enemy(d).pop("enemy"),
            "a numbered enemy": lambda d: enemy(d).update(enemy=1),
            "an enemy id with a space": lambda d: enemy(d).update(
                enemy="Zombie Fighter"
            ),
            "an untemplated enemy naming a template": lambda d: enemy(d).update(
                enemy=None, drops_in=True
            ),
            "a template past a byte": lambda d: enemy(d).update(template=256),
            "a templated enemy on layer 2": lambda d: enemy(d)["tile"].update(
                layer=2
            ),
            "a templated enemy dropping in": lambda d: enemy(d).update(
                drops_in=False
            ),
            "an untemplated enemy without drops_in": untemplated(),
            "an untemplated drop in on layer 1": untemplated(drops_in=True),
            "an untemplated enemy on layer 7": lambda d: (
                untemplated(drops_in=False)(d),
                enemy(d)["tile"].update(layer=7),
            ),
            "the numbered surface": lambda d: enemy(d).update(surface=1),
            "palette set 2": lambda d: enemy(d).update(palette_set=2),
            "the old variant": lambda d: enemy(d).update(
                variant=enemy(d).pop("palette_set")
            ),
            "a numbered combat pose": lambda d: enemy(d).update(combat_pose=2),
            "an unknown combat pose": lambda d: enemy(d).update(
                combat_pose="crouching"
            ),
            "a numbered decision": lambda d: enemy(d)["ai"].update(decision=4),
            "an unknown decision": lambda d: enemy(d)["ai"].update(
                decision="chase"
            ),
            "follows group 16": lambda d: enemy(d)["ai"].update(follows_group=16),
            "a wander radius of 63": lambda d: enemy(d)["ai"]["wander"].update(
                radius=63
            ),
            "a wander centre past the room": lambda d: enemy(d)["ai"]["wander"][
                "center"
            ].update(x=32),
            "an unknown wander word": lambda d: enemy(d)["ai"].update(
                wander="stand"
            ),
            "an override without its flee rule": lambda d: enemy(d)["ai"][
                "template_override"
            ].pop("flee_rule"),
            "a numbered relation category": lambda d: enemy(d)["ai"][
                "template_override"
            ].update(relation_category=2),
            "a turn back chance of 1 in 100": lambda d: enemy(d)["ai"].update(
                patrol_turn_back_one_in=100
            ),
            "the old patrol rate": lambda d: enemy(d)["ai"].update(
                patrol_rate=False
            ),
            "the numbered story flag": lambda d: enemy(d)["spawn_if"].update(
                flag_0x82=enemy(d)["spawn_if"].pop("story_progress")
            ),
            "an unknown disposition": lambda d: enemy(d).update(
                disposition="angry"
            ),
            "an unknown scene test": lambda d: enemy(d)["spawn_if"].update(
                scene="flag-3-set"
            ),
            "a drop with a rate": lambda d: enemy(d)["drop"].update(rate=1),
            "an object with a numbered material": lambda d: d["placements"][
                1
            ].update(material=3),
            "an unknown placement kind": lambda d: d["placements"][1].update(
                kind="npc"
            ),
            "an object on layer 2": lambda d: d["placements"][1]["tile"].update(
                layer=2
            ),
            "an object raised 16 tiles": lambda d: d["placements"][1].update(
                raised_tiles=16
            ),
            "the numbered object surface": lambda d: d["placements"][1].update(
                surface=0
            ),
            "a numbered gimmick": lambda d: d["placements"][1].update(gimmick=1),
            "an unknown gimmick": lambda d: d["placements"][1].update(
                gimmick="crate"
            ),
            "the numbered gimmick model": lambda d: d["placements"][1].update(
                model=258
            ),
            "a breakable gimmick without durability": lambda d: d["placements"][
                1
            ].pop("durability"),
            "durability on a sliding gimmick": lambda d: d["placements"][
                1
            ].update(gimmick="sliding"),
            "durability 16": lambda d: d["placements"][1].update(durability=16),
            "a blade without its evil class": lambda d: d["loot"]["weapon"][
                "blade"
            ]["classes"].pop("evil"),
            "a blade class past the six": lambda d: d["loot"]["weapon"]["blade"][
                "classes"
            ].update(class_7=0),
            "a numbered blade category": lambda d: d["loot"]["weapon"][
                "blade"
            ].update(category=1),
            "an unknown grip type": lambda d: d["loot"]["weapon"]["grip"].update(
                category="rapier-grip"
            ),
            "a weapon blade with difficulties": lambda d: d["loot"]["weapon"][
                "blade"
            ].update(difficulties=["normal"]),
            "a gem with an unknown member": lambda d: d["loot"]["weapon"][
                "gems"
            ][0].update(extra=0),
            "a gem with its set item": lambda d: d["loot"]["weapon"]["gems"][
                0
            ].update(set_item=0),
            "armor without its difficulties": lambda d: d["loot"]["armor"][
                1
            ].pop("difficulties"),
            "armor with its limb": lambda d: d["loot"]["armor"][1].update(limb=0),
            "an item in no difficulty": lambda d: d["loot"]["items"][0].update(
                difficulties=[]
            ),
            "an unknown difficulty": lambda d: d["loot"]["items"][0].update(
                difficulties=["hard"]
            ),
            "a repeated difficulty": lambda d: d["loot"]["items"][0].update(
                difficulties=["normal", "normal"]
            ),
            "a weapon name as bytes": lambda d: d["loot"]["weapon"].update(
                name=[11, 36, 55]
            ),
            "a shield without gems": lambda d: d["loot"]["shield"].pop("gems"),
            "an unknown loot material": lambda d: d["loot"]["shield"].update(
                material="mithril"
            ),
        }


    def test_an_untemplated_enemy_drops_in_or_stands_on_any_layer(self) -> None:
        for drops_in, layer in ((True, 0), (False, 0), (False, 6)):
            with self.subTest(drops_in=drops_in, layer=layer):
                document = copy.deepcopy(self.sample)
                enemy = document["placements"][0]
                enemy.update(enemy=None, drops_in=drops_in)
                enemy.pop("template")
                enemy["tile"].update(layer=layer)
                self.assertEqual(self.errors(document), [])

    def test_an_enemy_names_its_template_by_row_or_slot_or_not_at_all(
        self,
    ) -> None:
        for template in ("enemy-import.map.zone009.1", 1, None):
            with self.subTest(template=template):
                document = copy.deepcopy(self.sample)
                enemy = document["placements"][0]
                enemy.pop("template")
                if template is not None:
                    enemy["template"] = template
                self.assertEqual(self.errors(document), [])


class RoomGameplayImportSchemaTests(SchemaChecks, unittest.TestCase):
    """The room import "gameplay" member (Content/RoomGameplay.hpp)."""

    schema_file = "rooms/room-gameplay-import.schema.json"
    fixture_directory = "rooms"
    fixture = "room-gameplay-import.json"

    def test_the_schema_names_the_native_version(self) -> None:
        pass

    def edits(self) -> dict:
        def section(d: dict) -> dict:
            return d["sections"][0]

        return {
            "an unknown member": lambda d: d.update(extra=1),
            "an unknown section": lambda d: section(d).update(section="room_code"),
            "negative bytes": lambda d: section(d).update(bytes=-1),
            "a patch of three": lambda d: section(d)["patches"][0].append(0),
            "bits past a byte": lambda d: section(d).update(patches=[[9, 256]]),
            "no patches": lambda d: section(d).pop("patches"),
        }


class RoomSchemaTests(SchemaChecks, unittest.TestCase):
    """vs.room (Content/RoomDefinition.hpp RoomJson)."""

    schema_file = "rooms/room.schema.json"
    header = "RoomDefinition.hpp"
    constant = "kRoomSchema"
    fixture_directory = "rooms"
    fixture = "room.json"
    referenced = (
        "rooms/room-geometry.schema.json",
        "rooms/room-navigation.schema.json",
        "rooms/room-effects.schema.json",
        "rooms/room-gameplay.schema.json",
        "events/event-script.schema.json",
    )

    def edits(self) -> dict:
        return {
            "another schema": lambda d: d.update(schema="vs.room-x"),
            "a newer version": lambda d: d.update(schema_version=12),
            "the version with inline sound programs": lambda d: d.update(schema_version=10),
            "the version with byte scripts": lambda d: d.update(
                schema_version=9
            ),
            "the version with zone template enemies": lambda d: d.update(
                schema_version=8
            ),
            "the version with numbered gimmick models": lambda d: d.update(
                schema_version=7
            ),
            "the version with numbered view facings": lambda d: d.update(
                schema_version=6
            ),
            "the version before placement layers": lambda d: d.update(
                schema_version=5
            ),
            "the version before placement names": lambda d: d.update(
                schema_version=4
            ),
            "the version before loot names": lambda d: d.update(schema_version=3),
            "the version with a fallback code": lambda d: d.update(schema_version=2),
            "the version before trap actions": lambda d: d.update(schema_version=1),
            "an unknown member": lambda d: d.update(extra=1),
            "an id with a space": lambda d: d.update(id="Room 25"),
            "the id its disc file suggests": lambda d: d.update(id="room.map.map025"),
            "no effects": lambda d: d.pop("effects"),
            "gameplay as a number": lambda d: d.update(gameplay=1),
            "lighting as a word": lambda d: d["effects"].update(lighting="dim"),
            "another model file": lambda d: d["geometry"].update(model="x.gltf"),
            "a negative hide group": lambda d: d["navigation"]["view_occlusion"][0][
                "hide_groups"
            ].__setitem__(0, -1),
        }


class RoomImportSchemaTests(SchemaChecks, unittest.TestCase):
    """vs.room-import (Content/RoomDefinition.hpp RoomImportJson)."""

    schema_file = "rooms/room-import.schema.json"
    header = "RoomDefinition.hpp"
    constant = "kRoomImportSchema"
    fixture_directory = "rooms"
    fixture = "room-import.json"
    referenced = (
        "rooms/room-geometry-import.schema.json",
        "rooms/room-navigation-import.schema.json",
        "rooms/room-effects-import.schema.json",
        "rooms/room-gameplay-import.schema.json",
    )

    def edits(self) -> dict:
        return {
            "the room schema": lambda d: d.update(schema="vs.room"),
            "a newer version": lambda d: d.update(schema_version=4),
            "the version without enemy imports": lambda d: d.update(
                schema_version=2
            ),
            "the version without a fallback code": lambda d: d.update(
                schema_version=1
            ),
            "no enemy imports": lambda d: d.pop("enemy_imports"),
            "an enemy import naming no enemy": lambda d: d["enemy_imports"].update(
                {"enemy-import.map.zone025.0": 7}
            ),
            "an uppercase hash": lambda d: d.update(
                source_sha256=d["source_sha256"].upper()
            ),
            "no source": lambda d: d.pop("source"),
            "an unknown member": lambda d: d.update(extra=1),
            "navigation as an array": lambda d: d.update(navigation=[]),
            "a numbered flag": lambda d: d["geometry"]["groups"][0].update(
                flag_0200=1
            ),
        }


def undescribed(node, pointer: str = "") -> list[str]:
    """The members and definitions under node with no description."""
    missing = []
    if isinstance(node, dict):
        for key, value in node.items():
            here = f"{pointer}/{key}"
            if key in ("properties", "$defs") and isinstance(value, dict):
                missing += [
                    f"{here}/{name}"
                    for name, child in value.items()
                    if isinstance(child, dict) and "description" not in child
                ]
            missing += undescribed(value, here)
    elif isinstance(node, list):
        for index, value in enumerate(node):
            missing += undescribed(value, f"{pointer}/{index}")
    return missing


class RoomSchemaDescriptionTests(unittest.TestCase):
    """Every room member and definition says what it means (plan D26)."""

    def test_every_room_member_and_definition_is_described(self) -> None:
        missing = [
            f"{path.name}#{at}"
            for path in sorted((SCHEMAS / "rooms").glob("*.schema.json"))
            for at in undescribed(load(path))
        ]
        self.assertEqual(missing, [])


EXTRACTED_ROOMS = ROOT / "Native" / "data" / "rooms"
COLD_READ_FAMILIES = ("geometry", "navigation", "effects", "gameplay")
AI_LISTS = ("routes", "patrol_routes", "platform_links", "blocked_directions")
ROOM_MEMBERS = {
    "navigation": {
        "lists": ("tiles", "floor_triggers", "locks", "view_occlusion", "platforms"),
        "records": ("collision", "camera_bounds"),
    },
    "gameplay": {
        "lists": (
            "doors",
            "minimap",
            "containers",
            "sound_effects",
            "triggers",
            "door_scripts",
            "placements",
        ),
        "records": ("environment", "entry_script", "tiled_background"),
    },
}


def sampled_room_directories(rooms: Path) -> list[Path]:
    previous = sampled_ids(rooms.parent, "room.untitled-")

    def key(directory: Path) -> str:
        identity = f"room.{directory.name}"
        return previous.get(identity, identity)

    return sorted((p.parent for p in rooms.glob("*/room.json")), key=key)


def cold_read_pools(rooms: Path) -> dict[str, dict[str, list[tuple[str, str, str]]]]:
    """Each family's records by kind, as (room id, file, JSON pointer)."""
    pools: dict[str, dict[str, list[tuple[str, str, str]]]] = {
        family: {} for family in COLD_READ_FAMILIES
    }

    def add(family: str, kind: str, room: str, file: str, pointer: str) -> None:
        pools[family].setdefault(kind, []).append((room, file, pointer))

    for directory in sampled_room_directories(rooms):
        room = load(directory / "room.json")
        rid = room["id"]
        if (directory / "geometry.gltf").exists():
            gltf = load(directory / "geometry.gltf")
            for index in range(1, len(gltf["nodes"])):
                add(
                    "geometry", "group", rid, "geometry.gltf", f"/nodes/{index}/extras/vs"
                )
            for index in range(len(gltf.get("materials", []))):
                add(
                    "geometry",
                    "material",
                    rid,
                    "geometry.gltf",
                    f"/materials/{index}/extras/vs",
                )
            for index, mesh in enumerate(gltf.get("meshes", [])):
                for primitive in range(len(mesh["primitives"])):
                    add(
                        "geometry",
                        "primitive",
                        rid,
                        "geometry.gltf",
                        f"/meshes/{index}/primitives/{primitive}/extras/vs",
                    )
        for family, members in ROOM_MEMBERS.items():
            records = room[family]
            if not isinstance(records, dict) or not records:
                continue
            for key in members["lists"]:
                for index in range(len(records.get(key) or [])):
                    add(family, key, rid, "room.json", f"/{family}/{key}/{index}")
            for key in members["records"]:
                if records.get(key) is not None:
                    add(family, key, rid, "room.json", f"/{family}/{key}")
        ai = (room["navigation"] or {}).get("ai")
        if ai is not None:
            add("navigation", "ai", rid, "room.json", "/navigation/ai")
            for key in AI_LISTS:
                for index in range(len(ai.get(key) or [])):
                    add(
                        "navigation",
                        f"ai.{key}",
                        rid,
                        "room.json",
                        f"/navigation/ai/{key}/{index}",
                    )
        effects = room["effects"]
        if isinstance(effects, dict) and effects:
            lighting = effects.get("lighting")
            if lighting is not None:
                add(
                    "effects",
                    "lighting.fallback",
                    rid,
                    "room.json",
                    "/effects/lighting/fallback",
                )
                for index in range(len(lighting["floor"])):
                    add(
                        "effects",
                        "lighting.floor",
                        rid,
                        "room.json",
                        f"/effects/lighting/floor/{index}",
                    )
            for key in ("texture_effects", "effect_scripts"):
                for index in range(len(effects.get(key) or [])):
                    add("effects", key, rid, "room.json", f"/effects/{key}/{index}")
        loot = (room["gameplay"] or {}).get("loot")
        if loot is not None:
            for key in ("items", "armor"):
                for index in range(len(loot.get(key) or [])):
                    add(
                        "gameplay",
                        f"loot.{key}",
                        rid,
                        "room.json",
                        f"/gameplay/loot/{key}/{index}",
                    )
    return pools


def cold_read_sample(
    family: str, kinds: dict[str, list[tuple[str, str, str]]]
) -> list[tuple[str, str, str, str]]:
    """Five records: the kinds in a seeded order, a seeded record of each."""
    rng = random.Random(f"198:room-{family}:1")
    order = rng.sample(sorted(kinds), len(kinds))
    picked = []
    for index in range(5):
        kind = order[index % len(order)]
        picked.append((kind, *rng.choice(kinds[kind])))
    return picked


def pointer_parts(pointer: str) -> list[str]:
    parts = pointer.split("/")[1:]
    return [part.replace("~1", "/").replace("~0", "~") for part in parts]


def at_pointer(document, pointer: str):
    value = document
    for part in pointer_parts(pointer):
        value = value[int(part)] if isinstance(value, list) else value[part]
    return value


def set_at_pointer(document, pointer: str, value) -> None:
    *parents, last = pointer_parts(pointer)
    parent = at_pointer(document, "".join(f"/{part}" for part in parents))
    parent[int(last) if isinstance(parent, list) else last] = value


class RoomColdReadTests(unittest.TestCase):
    """The seeded room cold read (#198, ROOMS_COLD_READ.md) on the extracted rooms.

    RoomColdReadTests.cpp reads, writes back, encodes and loads the same edits.
    """

    @classmethod
    def setUpClass(cls) -> None:
        if not EXTRACTED_ROOMS.is_dir():
            raise unittest.SkipTest("Extracted Native/data is unavailable")
        cls.fixture = load(FIXTURES / "rooms" / "cold-read-edits.json")
        cls.validators = {
            "room.json": schema_validator(
                "rooms/room.schema.json", RoomSchemaTests.referenced
            ),
            "geometry.gltf": schema_validator("rooms/room-geometry-gltf.schema.json"),
        }

    def test_the_seed_selects_the_recorded_records(self) -> None:
        pools = cold_read_pools(EXTRACTED_ROOMS)
        sampled = [
            (family, *record)
            for family in COLD_READ_FAMILIES
            for record in cold_read_sample(family, pools[family])
        ]
        recorded = [
            (each["family"], each["kind"], each["room"], each["file"], each["record"])
            for each in self.fixture["records"]
        ]
        self.assertEqual(recorded, sampled)

    def test_seed_selects_the_recorded_trigger_conditions(self) -> None:
        pool = []
        for directory in sampled_room_directories(EXTRACTED_ROOMS):
            room = load(directory / "room.json")
            for index, trigger in enumerate(room["gameplay"]["triggers"]):
                for item in range(len(trigger["when"])):
                    pointer = f"/gameplay/triggers/{index}/when/{item}"
                    pool.append((room["id"], pointer))
        sampled = random.Random(self.fixture["trigger_seed"]).sample(pool, 5)
        recorded = [(r["room"], r["record"]) for r in self.fixture["conditions"]]
        self.assertEqual(recorded, sampled)

    def test_each_edit_changes_its_record_and_stays_valid(self) -> None:
        for record in self.fixture["records"] + self.fixture["conditions"]:
            with self.subTest(record["room"], record=record["record"]):
                directory = EXTRACTED_ROOMS / record["room"].removeprefix("room.")
                document = load(directory / record["file"])
                owner = record["record"].removesuffix("/extras/vs")
                before = copy.deepcopy(at_pointer(document, owner))
                for edit in record["edits"]:
                    self.assertTrue(edit["pointer"].startswith(owner))
                    self.assertEqual(at_pointer(document, edit["pointer"]), edit["from"])
                    set_at_pointer(document, edit["pointer"], edit["to"])
                self.assertNotEqual(at_pointer(document, owner), before)
                errors = self.validators[record["file"]].iter_errors(document)
                self.assertEqual([error.message for error in errors], [])


EXTRACTED_BACKGROUNDS = ROOT / "Native" / "data" / "backgrounds"
EXTRACTED_BACKGROUND_IMAGES = ROOT / "Native" / "data" / "textures" / "bg"
FAR_COLD_READ_FAMILIES = ("layout", "cell")


def far_cold_read_pools(
    directory: Path,
) -> dict[str, dict[str, list[tuple[str, str]]]]:
    """The (layout, record pointer) records of each family, by layout."""
    pools: dict[str, dict[str, list[tuple[str, str]]]] = {"layout": {}, "cell": {}}
    for path in sorted(directory.glob("*.background.json")):
        layout = load(path)
        lid = layout["id"]
        pools["layout"][lid] = [(lid, "")]
        pools["cell"][lid] = [
            (lid, f"/cells/{index}") for index in range(len(layout["cells"]))
        ]
    return pools


def far_cold_read_sample(
    family: str, kinds: dict[str, list[tuple[str, str]]]
) -> list[tuple[str, str]]:
    """Up to five records: the layouts in a seeded order, a seeded record of each."""
    rng = random.Random(f"210:far-{family}:1")
    order = rng.sample(sorted(kinds), len(kinds))
    count = min(5, sum(len(records) for records in kinds.values()))
    return [rng.choice(kinds[order[index % len(order)]]) for index in range(count)]


class FarColdReadTests(unittest.TestCase):
    """The seeded FAR cold read (#210, FAR_COLD_READ.md) on the extracted layouts.

    FarColdReadTests.cpp reads, encodes, loads and draws the same edits.
    """

    @classmethod
    def setUpClass(cls) -> None:
        if not EXTRACTED_BACKGROUNDS.is_dir():
            raise unittest.SkipTest("Extracted Native/data is unavailable")
        cls.fixture = load(FIXTURES / "backgrounds" / "far-cold-read-edits.json")
        cls.validator = schema_validator("background-layout.schema.json")
        cls.images = {
            sidecar["id"]: sidecar
            for sidecar in map(load, EXTRACTED_BACKGROUND_IMAGES.glob("*.image.json"))
        }

    def test_the_seed_selects_the_recorded_records(self) -> None:
        pools = far_cold_read_pools(EXTRACTED_BACKGROUNDS)
        sampled = [
            (family, *record)
            for family in FAR_COLD_READ_FAMILIES
            for record in far_cold_read_sample(family, pools[family])
        ]
        recorded = [
            (each["family"], each["layout"], each["record"])
            for each in self.fixture["records"]
        ]
        self.assertEqual(recorded, sampled)
        self.assertEqual(len(set(recorded)), len(recorded))

    def test_each_edit_changes_its_record_and_stays_valid(self) -> None:
        for record in self.fixture["records"]:
            with self.subTest(record["layout"], record=record["record"]):
                document = load(EXTRACTED_BACKGROUNDS.parent / record["file"])
                self.assertEqual(document["id"], record["layout"])
                owner = record["record"]
                before = copy.deepcopy(at_pointer(document, owner))
                for edit in record["edits"]:
                    self.assertTrue(edit["pointer"].startswith(owner))
                    self.assertEqual(at_pointer(document, edit["pointer"]), edit["from"])
                    set_at_pointer(document, edit["pointer"], edit["to"])
                self.assertNotEqual(at_pointer(document, owner), before)
                errors = self.validator.iter_errors(document)
                self.assertEqual([error.message for error in errors], [])
                # The cross-field rules the runtime adds to the schema: a
                # complete grid, sampled inside the bound image.
                cells = document["cells"]
                self.assertEqual(len(cells), document["columns"] * document["rows"])
                image = self.images[document["image_id"]]
                for cell in cells:
                    texels = cell["source_texels"]
                    self.assertLess(max(texels["left"], texels["right"]), image["width"])
                    self.assertLess(max(texels["top"], texels["bottom"]), image["height"])


EXTRACTED_CATALOGS = ROOT / "Native" / "data" / "catalogs"
# The tables each enemy cold-read family samples (#199, ENEMY_COLD_READ.md);
# id-only set and plan tables are reference targets, not records.
ENEMY_COLD_READ_FAMILIES = {
    "identity": (
        "enemies/species",
        "enemies/body-parts",
        "enemies/enemy-kinds",
        "enemies/enemy-actor-bindings",
        "enemies/bestiary",
    ),
    "variant": (
        "enemies/enemies",
        "enemies/enemy-parts",
        "enemies/enemy-damage-shares",
        "enemies/enemy-actions",
        "enemies/enemy-mobility-parts",
    ),
    "loadout": (
        "enemies/loadouts",
        "enemies/loadout-armor",
        "items/weapon-loadouts",
        "items/blade-loadouts",
        "items/grip-loadouts",
        "items/gem-loadouts",
        "items/armor-loadouts",
        "items/shield-loadouts",
        "items/equipment-gem-sockets",
    ),
    "spawn": ("enemies/enemy-imports", "enemies/loot-rolls"),
    "zone": ("world/zones", "world/zone-rooms", "world/zone-textures"),
}


def catalog_rows(table: str) -> list[dict[str, str]]:
    path = EXTRACTED_CATALOGS / f"{table}.csv"
    with path.open(encoding="utf-8", newline="") as text:
        return list(csv.DictReader(text))


def catalog_key(row: dict[str, str]) -> str:
    if "id" in row:
        return row["id"]
    return f"{row['zone']}/{row.get('slot', row.get('index'))}"


def enemy_cold_read_sample(family: str) -> list[tuple[str, str, str]]:
    """Five records: the tables in a seeded order, a seeded row of each."""
    rng = random.Random(f"199:enemy-{family}:1")
    tables = ENEMY_COLD_READ_FAMILIES[family]
    order = rng.sample(sorted(tables), len(tables))
    picked = []
    for index in range(5):
        table = order[index % len(order)]
        row = rng.choice(catalog_rows(table))
        picked.append((family, f"catalogs/{table}.csv", catalog_key(row)))
    return picked


class EnemyColdReadTests(unittest.TestCase):
    """The seeded enemy and zone cold read (#199, ENEMY_COLD_READ.md).

    EnemyColdReadTests.cpp compiles and loads the same edits as the game does.
    """

    @classmethod
    def setUpClass(cls) -> None:
        if not EXTRACTED_CATALOGS.is_dir():
            raise unittest.SkipTest("Extracted Native/data is unavailable")
        cls.fixture = load(FIXTURES / "enemies" / "cold-read-edits.json")

    def test_the_seed_selects_the_recorded_records(self) -> None:
        sampled = [
            record
            for family in ENEMY_COLD_READ_FAMILIES
            for record in enemy_cold_read_sample(family)
        ]
        recorded = [
            (each["family"], each["table"], each["record"])
            for each in self.fixture["records"]
        ]
        self.assertEqual(recorded, sampled)

    def test_each_edit_starts_from_the_recorded_value(self) -> None:
        for record in self.fixture["records"]:
            with self.subTest(record["record"]):
                table = record["table"].removeprefix("catalogs/").removesuffix(".csv")
                rows = [
                    row
                    for row in catalog_rows(table)
                    if catalog_key(row) == record["record"]
                ]
                self.assertEqual(len(rows), 1)
                for edit in record["edits"]:
                    self.assertEqual(rows[0][edit["column"]], edit["from"])
                    self.assertNotEqual(edit["from"], edit["to"])


EXTRACTED_SETS = ROOT / "Native" / "data" / "models" / "animation-sets"
SET_COLD_READ_FAMILIES = ("binding", "motion")


def sampled_ids(root: Path, prefix: str) -> dict[str, str]:
    """Recover IDs at sampling time, before scene roles replaced untitled IDs."""
    outputs = load(root / "manifest.json")["outputs"]
    return {
        output["alias_of"]: output["id"]
        for output in outputs
        if output["id"].startswith(prefix) and output.get("alias_of")
    }


def sampled_set_paths(sets: Path) -> list[Path]:
    previous = sampled_ids(sets.parents[1], "animation-set.untitled-")

    def key(path: Path) -> str:
        identity = f"animation-set.{path.stem}"
        return previous.get(identity, identity) + path.suffix

    return sorted(sets.glob("*.json"), key=key)


def set_cold_read_pools(sets: Path) -> dict[str, dict[str, list[tuple[str, str]]]]:
    """Each family's records by kind, as (set id, JSON pointer).

    An event script's closing `end` belongs to its script, not a record, and
    unread pool bytes hold nothing to read.
    """
    pools: dict[str, dict[str, list[tuple[str, str]]]] = {
        family: {} for family in SET_COLD_READ_FAMILIES
    }

    def add(family: str, kind: str, set_id: str, pointer: str) -> None:
        pools[family].setdefault(kind, []).append((set_id, pointer))

    for path in sampled_set_paths(sets):
        set_id = f"animation-set.{path.stem}"
        for index, entry in enumerate(load(path)["entries"]):
            at = f"/entries/{index}"
            add("binding", "entry", set_id, at)
            for model in range(len(entry["actor_models"])):
                add("binding", "actor_model", set_id, f"{at}/actor_models/{model}")
            bank = entry["bank"]
            for slot in range(len(bank["map"])):
                add("binding", "mapping", set_id, f"{at}/bank/map/{slot}")
            for clip in range(len(bank["clips"])):
                add("motion", "clip", set_id, f"{at}/bank/clips/{clip}")
            for element, value in enumerate(bank["motion"]):
                pointer = f"{at}/bank/motion/{element}"
                if "vector" in value or "scale" in value or "commands" in value:
                    add("motion", "track", set_id, pointer)
                for event, step in enumerate(value.get("events", [])):
                    if step["op"] != "end":
                        add("motion", "event", set_id, f"{pointer}/events/{event}")
    return pools


def set_cold_read_sample(
    family: str, kinds: dict[str, list[tuple[str, str]]]
) -> list[tuple[str, str, str]]:
    """Five records: the kinds in a seeded order, a seeded record of each."""
    rng = random.Random(f"206:animation-set-{family}:1")
    order = rng.sample(sorted(kinds), len(kinds))
    picked = []
    for index in range(5):
        kind = order[index % len(order)]
        picked.append((kind, *rng.choice(kinds[kind])))
    return picked


class AnimationSetColdReadTests(unittest.TestCase):
    """The seeded shared animation set cold read (#206, ANIMATION_SETS_COLD_READ.md).

    AnimationSetColdReadTests.cpp loads, writes back and encodes the same edits.
    """

    @classmethod
    def setUpClass(cls) -> None:
        if not EXTRACTED_SETS.is_dir():
            raise unittest.SkipTest("Extracted Native/data is unavailable")
        cls.fixture = load(FIXTURES / "animation" / "cold-read-edits.json")
        cls.validator = schema_validator(
            "animation-set.schema.json", ("actor-animation.schema.json",)
        )

    def test_the_seed_selects_the_recorded_records(self) -> None:
        pools = set_cold_read_pools(EXTRACTED_SETS)
        sampled = [
            (family, *record)
            for family in SET_COLD_READ_FAMILIES
            for record in set_cold_read_sample(family, pools[family])
        ]
        recorded = [
            (each["family"], each["kind"], each["set"], each["record"])
            for each in self.fixture["records"]
        ]
        self.assertEqual(recorded, sampled)

    def test_each_edit_changes_its_record_and_stays_valid(self) -> None:
        for record in self.fixture["records"]:
            with self.subTest(record["set"], record=record["record"]):
                path = EXTRACTED_SETS / (
                    record["set"].removeprefix("animation-set.") + ".json"
                )
                document = load(path)
                owner = record["record"]
                before = copy.deepcopy(at_pointer(document, owner))
                for edit in record["edits"]:
                    self.assertTrue(edit["pointer"].startswith(owner))
                    self.assertEqual(at_pointer(document, edit["pointer"]), edit["from"])
                    set_at_pointer(document, edit["pointer"], edit["to"])
                self.assertNotEqual(at_pointer(document, owner), before)
                errors = self.validator.iter_errors(document)
                self.assertEqual([error.message for error in errors], [])


EXTRACTED_MODELS = ROOT / "Native" / "data" / "models" / "characters"
MODEL_COLD_READ_FAMILIES = ("layout", "model")
PAYLOAD = "/asset/extras/vs"


def model_cold_read_pools(
    models: Path,
) -> dict[str, dict[str, list[tuple[str, str]]]]:
    """Each family's records by kind, as (model id, glTF JSON pointer).

    The layout's fixed-size row lists hold rows the game skips (an overlay
    with no size, a cell origin with no columns, a scroll layer with no
    width), and a plain triangle or quad's polygon entry holds only its order
    and corner count, so only used rows and styled polygons are records.
    """
    pools: dict[str, dict[str, list[tuple[str, str]]]] = {
        family: {} for family in MODEL_COLD_READ_FAMILIES
    }

    def add(family: str, kind: str, model: str, pointer: str) -> None:
        pools[family].setdefault(kind, []).append((model, pointer))

    # In disc order, which the seed was drawn in before the files had names.
    documents = [load(path) for path in models.glob("*.gltf")]
    documents.sort(key=lambda gltf: gltf["asset"]["extras"]["vs"]["source"])
    for gltf in documents:
        payload = gltf["asset"]["extras"]["vs"]
        model = payload["id"]
        layout = f"{PAYLOAD}/layout"
        add("layout", "values", model, layout)
        for kind, records, used in (
            ("overlay", "texture_overlays", lambda row: row["width"] and row["height"]),
            ("cell_origin", "texture_cell_origins", lambda row: row["columns"]),
            ("scroll_bounds", "texture_scroll_bounds", lambda row: row["width"]),
        ):
            for index, row in enumerate(payload["layout"][records]):
                if used(row):
                    add("layout", kind, model, f"{layout}/{records}/{index}")
        for group, slots in payload["sequence_slots"].items():
            for key in slots:
                add("layout", "slot", model, f"{PAYLOAD}/sequence_slots/{group}/{key}")
        for index in range(len(payload["bones"])):
            add("model", "bone", model, f"{PAYLOAD}/bones/{index}")
        for index in range(len(payload["body_part_polygons"])):
            add("model", "body_part", model, f"{PAYLOAD}/body_part_polygons/{index}")
        add("model", "texture", model, f"{PAYLOAD}/texture")
        for mesh, each in enumerate(gltf["meshes"]):
            for primitive, part in enumerate(each["primitives"]):
                for index, entry in enumerate(part["extras"]["vs"]["polygons"]):
                    if "style" in entry:
                        add(
                            "model",
                            "polygon",
                            model,
                            f"/meshes/{mesh}/primitives/{primitive}"
                            f"/extras/vs/polygons/{index}",
                        )
    return pools


def model_cold_read_sample(
    family: str, kinds: dict[str, list[tuple[str, str]]]
) -> list[tuple[str, str, str]]:
    """Five records: the kinds in a seeded order, a seeded record of each."""
    rng = random.Random(f"203:model-{family}:1")
    order = rng.sample(sorted(kinds), len(kinds))
    picked = []
    for index in range(5):
        kind = order[index % len(order)]
        picked.append((kind, *rng.choice(kinds[kind])))
    return picked


def model_gltf(model: str) -> Path:
    """The extracted glTF of character model `model`, e.g. model.character.ashley-riot."""
    return EXTRACTED_MODELS / (model.removeprefix("model.character.") + ".gltf")


class ShpModelSchemaTests(SchemaChecks, unittest.TestCase):
    """vs.shp-model (Content/ShpModelFiles.hpp), the glTF's asset.extras.vs."""

    schema_file = "shp-model.schema.json"
    header = "ShpModelFiles.hpp"
    constant = "kShpModelSchema"
    fixture = "sample-shp-payload.json"
    fixture_directory = "models"
    referenced = ("actor-animation.schema.json",)

    def edits(self) -> dict:
        slot = {"bank": "animation.obj.4f_bt1", "source": {"lba": 1, "bytes": 70000}}
        return {
            "an older version": lambda d: d.update(schema_version=6),
            "an unknown member": lambda d: d.update(extra=1),
            "an uppercase id": lambda d: d.update(id="Model.OBJ.4F"),
            "an old sound buffer view": lambda d: d.update(sound=7),
            "a row's reserved3 outside unread": lambda d: d["layout"][
                "texture_cell_origins"
            ][0].update(reserved3=1),
            "body part 15": lambda d: d["bones"][0].update(body_part=15),
            "no bones": lambda d: d.update(bones=[]),
            "a zero uv_scale": lambda d: d.update(
                texture={"lender": "model.obj.4f", "legacy_lender": 79, "uv_scale": [0, 1]}
            ),
            "an unknown battle slot": lambda d: d["sequence_slots"].update(
                battle={"bow": dict(slot)}
            ),
            "seven texture overlays": lambda d: d["layout"]["texture_overlays"].pop(),
            "both an image and a lender": lambda d: d["texture"].update(
                lender="model.obj.4f"
            ),
            "floor_lit as a number": lambda d: d["layout"].update(floor_lit=1),
            "anchor_height 40000": lambda d: d["layout"].update(anchor_height=40000),
            "a slot of 70000 bytes": lambda d: d["sequence_slots"].update(
                battle={"common": dict(slot)}
            ),
            "body part 8": lambda d: d["body_part_polygons"].append(
                {"body_part": 8, "triangles": 0, "quads": 0, "styled": 0}
            ),
        }

    def test_a_borrowed_texture_is_valid(self) -> None:
        document = copy.deepcopy(self.sample)
        document["texture"] = {
            "lender": "model.obj.4f",
            "legacy_lender": 79,
            "uv_scale": [256, 256],
        }
        self.assertEqual(self.errors(document), [])


class WepModelSchemaTests(SchemaChecks, unittest.TestCase):
    """vs.wep-model (Content/WepModelFiles.hpp), the glTF's asset.extras.vs."""

    schema_file = "wep-model.schema.json"
    header = "WepModelFiles.hpp"
    constant = "kWepModelSchema"
    fixture = "sample-wep-payload.json"
    fixture_directory = "models"
    referenced = ("shp-model.schema.json", "actor-animation.schema.json")

    def edits(self) -> dict:
        return {
            "an older version": lambda d: d.update(schema_version=3),
            "an unknown member": lambda d: d.update(extra=1),
            "an uppercase id": lambda d: d.update(id="Model.Weapon.Fixture-Blade"),
            "no bones": lambda d: d.update(bones=[]),
            "no rotations": lambda d: d.update(bone_rotations=[]),
            "a rotation's reserved6 outside unread": lambda d: d["bone_rotations"][
                1
            ].update(reserved6=7),
            "an unknown unread member": lambda d: d["bone_rotations"][1].update(
                unread={"reserved7": 1}
            ),
            "an angle of 40000": lambda d: d["bone_rotations"][1].update(z=40000),
            "a rotation without z": lambda d: d["bone_rotations"][1].pop("z"),
            "64 palette row colours": lambda d: d["texture"].update(
                palette_row_colors=64
            ),
            "an image that is no id": lambda d: d["texture"].update(image="Blade.png"),
            "a borrowed texture": lambda d: d.update(
                texture={"lender": "model.obj.4f", "legacy_lender": 79, "uv_scale": [1, 1]}
            ),
        }

    def test_a_rotation_pad_other_than_seven_is_valid(self) -> None:
        document = copy.deepcopy(self.sample)
        document["bone_rotations"][2]["unread"] = {"reserved6": 9}
        self.assertEqual(self.errors(document), [])

    def test_more_bones_than_the_original_file_holds_are_valid(self) -> None:
        document = copy.deepcopy(self.sample)
        for _ in range(3):
            document["bones"].append(dict(document["bones"][-1]))
            document["bone_rotations"].append(dict(document["bone_rotations"][-1]))
        self.assertEqual(self.errors(document), [])


class EventScriptSchemaTests(SchemaChecks, unittest.TestCase):
    """vs.event-script (Content/EventScript.hpp), events/<id>.json (#202)."""

    schema_file = "events/event-script.schema.json"
    header = "EventScript.hpp"
    constant = "kEventScriptSchema"
    fixture = "sample-event.json"
    fixture_directory = "events"

    def edits(self) -> dict:
        def script(d: dict) -> dict:
            return d["script"]

        return {
            "a newer version": lambda d: d.update(schema_version=2),
            "an unknown member": lambda d: script(d).update(extra=1),
            "an uppercase id": lambda d: d.update(id="Event-0900"),
            "an unknown operation": lambda d: script(d)["instructions"][1].update(
                op="wait_forever"
            ),
            "an instruction without op": lambda d: script(d)["instructions"][1].pop(
                "op"
            ),
            "a line without markup": lambda d: script(d)["text"][0].pop("markup"),
            "a duplicated shared value": lambda d: script(d)["text"][0].update(
                id="text.event.opening.warning"
            ),
            "a ninth vibration pattern": lambda d: script(d)["vibrations"].update(
                {"8": script(d)["vibrations"]["0"]}
            ),
            "a motor level past 255": lambda d: script(d)["vibrations"]["0"][
                "large_motor"
            ].update(end_level=256),
        }

    def test_shared_dialogue_is_a_reference_not_a_second_copy(self) -> None:
        document = copy.deepcopy(self.sample)
        role = "text.event.opening.warning"
        document["script"]["text"][0] = {"id": role}
        document["script"]["instructions"][1]["text"] = role
        self.assertEqual(self.errors(document), [])

    def test_more_instructions_than_the_original_file_holds_are_valid(
        self,
    ) -> None:
        document = copy.deepcopy(self.sample)
        wait = document["script"]["instructions"][3]
        document["script"]["instructions"][3:3] = [
            {"op": "wait_frames", "frames": 1} for _ in range(4000)
        ]
        self.assertEqual(wait["label"], "label-0")
        self.assertEqual(self.errors(document), [])


class AreaMapSchemaTests(SchemaChecks, unittest.TestCase):
    """vs.area-map (Content/AreaMap.hpp), areas/<slug>.json (#201)."""

    schema_file = "areas/area-map.schema.json"
    header = "AreaMap.hpp"
    constant = "kAreaMapSchema"
    fixture = "sample-area.json"
    fixture_directory = "areas"

    def edits(self) -> dict:
        def room(d: dict) -> dict:
            return d["rooms"][0]

        def marker(d: dict) -> dict:
            return room(d)["markers"][1]

        return {
            "a newer version": lambda d: d.update(schema_version=2),
            "an unknown member": lambda d: d.update(extra=1),
            "an id outside the area domain": lambda d: d.update(id="room.sample"),
            "no rooms": lambda d: d.update(rooms=[]),
            "a room without markers": lambda d: room(d).pop("markers"),
            "a two-number vertex": lambda d: room(d)["vertices"][0].pop(),
            "a quad with three corners": lambda d: room(d)["quads"][0].pop(),
            "a negative vertex index": lambda d: room(d)["outlines"][0].__setitem__(
                0, -1
            ),
            "an unknown marker kind": lambda d: marker(d).update(kinds=["door"]),
            "a repeated marker kind": lambda d: marker(d).update(
                kinds=["exit", "exit"]
            ),
            "an exit to a room": lambda d: marker(d).update(leads_to="room.sample"),
            "a door state past 255": lambda d: marker(d).update(door_state=256),
            "a coordinate past 16 bits": lambda d: room(d)["vertices"][0].__setitem__(
                0, 32768
            ),
        }

    def test_rooms_beyond_the_original_format_limits_are_valid(self) -> None:
        document = copy.deepcopy(self.sample)
        hall = document["rooms"][0]
        hall["vertices"].extend([[-32768, 0, 32767]] * 300)
        hall["outlines"].append([0, 303])
        hall["name"] = "A Hall Whose Name Runs Past The Format's Bytes"
        self.assertEqual(self.errors(document), [])


EXTRACTED_EVENTS = ROOT / "Native" / "data" / "events"
EVENT_COLD_READ_FAMILIES = ("instruction", "table")


def event_cold_read_pools(events: Path) -> dict[str, dict[str, list[tuple[str, str]]]]:
    """Each family's records by kind, as (event id, JSON pointer).

    An instruction's kind is its op; the tables' kinds are a text line, a
    frame style and a vibration pattern.
    """
    pools: dict[str, dict[str, list[tuple[str, str]]]] = {
        family: {} for family in EVENT_COLD_READ_FAMILIES
    }

    def add(family: str, kind: str, event: str, pointer: str) -> None:
        pools[family].setdefault(kind, []).append((event, pointer))

    # Preserve the seeded source order across semantic scene ID upgrades.
    for path in sorted(events.glob("*.json")):
        document = load(path)
        if document.get("schema") != "vs.event-script":
            continue
        event = path.stem
        script = document["script"]
        for index, instruction in enumerate(script["instructions"]):
            add("instruction", instruction["op"], event, f"/script/instructions/{index}")
        for index in range(len(script.get("text", []))):
            add("table", "line", event, f"/script/text/{index}")
        for key in script.get("frame_styles", {}):
            add("table", "frame_style", event, f"/script/frame_styles/{key}")
        for key in script.get("vibrations", {}):
            add("table", "vibration", event, f"/script/vibrations/{key}")
    return pools


def event_cold_read_sample(
    family: str, kinds: dict[str, list[tuple[str, str]]]
) -> list[tuple[str, str, str]]:
    """Five distinct records: the kinds in a seeded order, a seeded record of each."""
    rng = random.Random(f"202:event-{family}:1")
    order = rng.sample(sorted(kinds), len(kinds))
    picked = []
    for index in range(5):
        kind = order[index % len(order)]
        record = (kind, *rng.choice(kinds[kind]))
        while record in picked:
            record = (kind, *rng.choice(kinds[kind]))
        picked.append(record)
    return picked


class EventColdReadTests(unittest.TestCase):
    """The seeded event script cold read (#202, EVENTS_COLD_READ.md).

    EventColdReadTests.cpp reads, writes back and builds the same edits.
    """

    @classmethod
    def setUpClass(cls) -> None:
        if not EXTRACTED_EVENTS.is_dir():
            raise unittest.SkipTest("Extracted Native/data is unavailable")
        cls.fixture = load(FIXTURES / "events" / "cold-read-edits.json")
        cls.validator = schema_validator("events/event-script.schema.json")

    def test_the_seed_selects_the_recorded_records(self) -> None:
        pools = event_cold_read_pools(EXTRACTED_EVENTS)
        sampled = [
            (family, *record)
            for family in EVENT_COLD_READ_FAMILIES
            for record in event_cold_read_sample(family, pools[family])
        ]
        recorded = [
            (each["family"], each["kind"], each["event"], each["record"])
            for each in self.fixture["records"]
        ]
        self.assertEqual(recorded, sampled)

    def test_each_edit_changes_its_record_and_stays_valid(self) -> None:
        for record in self.fixture["records"]:
            with self.subTest(record["event"], record=record["record"]):
                document = load(EXTRACTED_EVENTS / f"{record['event']}.json")
                before = copy.deepcopy(at_pointer(document, record["record"]))
                if record["kind"] == "line":
                    strings = load(EXTRACTED_EVENTS.parent / "text" / "strings.en.json")
                    self.assertEqual(set(before), {"id"})
                    for edit in record["edits"]:
                        self.assertEqual(edit["pointer"], "/strings/" + before["id"])
                        self.assertEqual(at_pointer(strings, edit["pointer"]), edit["from"])
                        self.assertNotEqual(edit["from"], edit["to"])
                        set_at_pointer(strings, edit["pointer"], edit["to"])
                    schema_validator("strings.schema.json").validate(strings)
                    self.validator.validate(document)
                    continue
                for edit in record["edits"]:
                    self.assertTrue(edit["pointer"].startswith(record["record"] + "/"))
                    self.assertEqual(at_pointer(document, edit["pointer"]), edit["from"])
                    set_at_pointer(document, edit["pointer"], edit["to"])
                self.assertNotEqual(at_pointer(document, record["record"]), before)
                errors = self.validator.iter_errors(document)
                self.assertEqual([error.message for error in errors], [])


class EffectTemplateSchemaTests(unittest.TestCase):
    def test_battle_styles_use_named_affinities_and_native_definition_indices(self) -> None:
        validator = schema_validator("effects/templates/styles.schema.json")
        tint = {"red": 1, "green": 2, "blue": 3}
        curves = {"red_curve": 0, "green_curve": None, "blue_curve": 254}
        assignment = {"definition": 300, "curves": curves}
        preset = {"paired": [curves] * 2, "assignments": [assignment] * 5}
        styles = {
            "schema": "vs.effect-styles", "schema_version": 1,
            "additive_trail": [tint] * 8, "distortion_trail": [tint] * 7,
            "register_by_action_variant": [0, 13, 42, 254],
            "particle_presets": {
                name: preset for name in ("physical", "air", "fire", "earth", "water", "light", "dark")
            },
        }
        validator.validate(styles)
        curves["red_curve"] = 255
        self.assertFalse(validator.is_valid(styles))
        curves["red_curve"] = 0
        styles["particle_presets"]["unknown"] = styles["particle_presets"].pop("air")
        self.assertFalse(validator.is_valid(styles))

    def test_triangle_anchors_and_palette_roles(self) -> None:
        validator = schema_validator("effects/templates/library.schema.json")
        point = {"x_q12": 0, "y_q12": -4096, "z_q12": 0}
        vertex = {**point, "color_curve": "primary"}
        corner = {"vertex": 9, "uv": "bottom-center"}
        mesh = {"vertices": [vertex] * 10, "triangles": [[corner] * 3] * 17}
        row = {"inner": 8, "middle": 128, "outer": 255}
        library = {
            "schema": "vs.effect-templates", "schema_version": 1,
            "ring_palettes": {"sample.ring": [row] * 8},
            "surface_profiles": {"sample.surface": [[point] * 16] * 5},
            "meshes": {"sample.mesh": mesh},
        }
        validator.validate(library)
        for record, key, value in (
            (corner, "uv", 8), (corner, "vertex", 10), (vertex, "color_curve", 1),
            (row, "inner", 256), (point, "y_q12", -32769),
        ):
            with self.subTest(key=key):
                old = record[key]
                record[key] = value
                self.assertFalse(validator.is_valid(library))
                record[key] = old


class EffectPackageSchemaTests(SchemaChecks, unittest.TestCase):
    """vs.effect-package (Content/EffectPackage.hpp), effects/<slug>.json (#216)."""

    schema_file = "effects/effect-package.schema.json"
    header = "EffectPackage.hpp"
    constant = "kEffectPackageSchema"
    fixture = "sample-effect.json"
    fixture_directory = "effects"

    def edits(self) -> dict:
        def package(d: dict) -> dict:
            return d["package"]

        def sprite(d: dict) -> dict:
            return package(d)["sprites"]["sprites"][0]

        def tracks(d: dict) -> list:
            return package(d)["timelines"][0]["tracks"]

        return {
            "a newer version": lambda d: d.update(schema_version=2),
            "an unknown member": lambda d: d.update(extra=1),
            "an id outside the effect domain": lambda d: d.update(id="image.sample"),
            "an unknown blend": lambda d: sprite(d).update(blend="glow"),
            "a texel column past 255": lambda d: sprite(d).update(u=256),
            "three corners": lambda d: sprite(d).update(corners=[0] * 6),
            "an unknown track type": lambda d: tracks(d)[0].update(type="sparks"),
            "a colour shift past a signed byte": lambda d: tracks(d)[2]["keys"][
                0
            ].update(red=200),
            "an unknown script op": lambda d: package(d)["script"][0].update(
                op="tick_sparkles"
            ),
            "a curve value past 255": lambda d: package(d)["curves"][0].__setitem__(
                0, 256
            ),
            "a transform count past 255": lambda d: package(d)["parameters"].update(
                transform_count=256
            ),
            "a sound program given as hex instead of a sequence id": lambda d: package(d)[
                "sound_programs"
            ].__setitem__(1, "414b414f"),
            "a missing block member": lambda d: package(d).pop("particles"),
        }


EXTRACTED_EFFECTS = ROOT / "Native" / "data" / "effects"
EFFECT_COLD_READ_FAMILIES = ("instruction", "key", "definition")
# Operands that name a label rather than hold a value.
EFFECT_LABEL_OPERANDS = {"op", "label", "target", "script", "child_script", "loop"}
EFFECT_DEFINITION_BLOCKS = (
    ("sprite", ("sprites", "sprites")),
    ("sprite_program", ("sprite_programs",)),
    ("curve", ("curves",)),
    ("particle", ("particles",)),
    ("transform", ("transforms",)),
    ("vibration", ("vibrations",)),
)


def effect_cold_read_pools(
    effects: Path,
) -> dict[str, dict[str, list[tuple[str, str]]]]:
    """Each family's records by kind, as (effect id, JSON pointer).

    An instruction with a value operand is kinded by its op, a timeline key
    by its track's type and a definition by its block (or the parameters).
    """
    pools: dict[str, dict[str, list[tuple[str, str]]]] = {
        family: {} for family in EFFECT_COLD_READ_FAMILIES
    }

    def add(family: str, kind: str, effect: str, pointer: str) -> None:
        pools[family].setdefault(kind, []).append((effect, pointer))

    documents = [load(path) for path in effects.glob("*.json")]
    documents = [
        each for each in documents if each.get("schema") == "vs.effect-package"
    ]
    previous = sampled_ids(effects.parent, "effect.untitled-")
    documents.sort(key=lambda doc: previous.get(doc["id"], doc["id"]))
    for document in documents:
        effect = document["id"]
        package = document["package"]
        for index, instruction in enumerate(package["script"] or []):
            if set(instruction) - EFFECT_LABEL_OPERANDS:
                add("instruction", instruction["op"], effect, f"/package/script/{index}")
        for timeline, each in enumerate(package["timelines"] or []):
            for track, entry in enumerate(each["tracks"]):
                for key in range(len(entry.get("keys", []))):
                    pointer = f"/package/timelines/{timeline}/tracks/{track}/keys/{key}"
                    add("key", entry["type"], effect, pointer)
        for kind, path in EFFECT_DEFINITION_BLOCKS:
            block = package
            for member in path:
                block = block[member] if block else None
            for index, entry in enumerate(block or []):
                if entry is not None:
                    pointer = "/package/" + "/".join(path) + f"/{index}"
                    add("definition", kind, effect, pointer)
        if package["parameters"]:
            add("definition", "parameters", effect, "/package/parameters")
    return pools


def effect_cold_read_sample(
    family: str, kinds: dict[str, list[tuple[str, str]]]
) -> list[tuple[str, str, str]]:
    """Five distinct records: the kinds in a seeded order, a seeded record of each."""
    rng = random.Random(f"216:effect-{family}:1")
    order = rng.sample(sorted(kinds), len(kinds))
    picked = []
    for index in range(5):
        kind = order[index % len(order)]
        record = (kind, *rng.choice(kinds[kind]))
        while record in picked:
            record = (kind, *rng.choice(kinds[kind]))
        picked.append(record)
    return picked


class EffectColdReadTests(unittest.TestCase):
    """The seeded effect package cold read (#216, EFFECTS_COLD_READ.md).

    EffectColdReadTests.cpp reads, writes back and plays the same edits.
    """

    @classmethod
    def setUpClass(cls) -> None:
        if not EXTRACTED_EFFECTS.is_dir():
            raise unittest.SkipTest("Extracted Native/data is unavailable")
        cls.fixture = load(FIXTURES / "effects" / "cold-read-edits.json")
        cls.validator = schema_validator("effects/effect-package.schema.json")

    def test_the_seed_selects_the_recorded_records(self) -> None:
        pools = effect_cold_read_pools(EXTRACTED_EFFECTS)
        sampled = [
            (family, *record)
            for family in EFFECT_COLD_READ_FAMILIES
            for record in effect_cold_read_sample(family, pools[family])
        ]
        recorded = [
            (each["family"], each["kind"], each["effect"], each["record"])
            for each in self.fixture["records"]
        ]
        self.assertEqual(recorded, sampled)

    def test_each_edit_changes_its_record_and_stays_valid(self) -> None:
        for record in self.fixture["records"]:
            with self.subTest(record["effect"], record=record["record"]):
                slug = record["effect"].removeprefix("effect.")
                document = load(EXTRACTED_EFFECTS / f"{slug}.json")
                before = copy.deepcopy(at_pointer(document, record["record"]))
                for edit in record["edits"]:
                    self.assertTrue(edit["pointer"].startswith(record["record"] + "/"))
                    self.assertEqual(at_pointer(document, edit["pointer"]), edit["from"])
                    set_at_pointer(document, edit["pointer"], edit["to"])
                self.assertNotEqual(at_pointer(document, record["record"]), before)
                errors = self.validator.iter_errors(document)
                self.assertEqual([error.message for error in errors], [])


class ModelColdReadTests(unittest.TestCase):
    """The seeded character model cold read (#203, SHP_COLD_READ.md).

    ShpColdReadTests.cpp reads, writes back and encodes the same edits.
    """

    FIXTURE = "models/shp-cold-read-edits.json"
    FAMILIES = MODEL_COLD_READ_FAMILIES

    @staticmethod
    def pools() -> dict[str, dict[str, list[tuple[str, str]]]]:
        return model_cold_read_pools(EXTRACTED_MODELS)

    @staticmethod
    def sample(family: str, kinds: dict[str, list[tuple[str, str]]]) -> list:
        return model_cold_read_sample(family, kinds)

    @classmethod
    def setUpClass(cls) -> None:
        if not EXTRACTED_MODELS.is_dir():
            raise unittest.SkipTest("Extracted Native/data is unavailable")
        cls.fixture = load(FIXTURES / cls.FIXTURE)
        cls.validator = schema_validator(
            "shp-model.schema.json", ("actor-animation.schema.json",)
        )

    def test_the_seed_selects_the_recorded_records(self) -> None:
        pools = self.pools()
        sampled = [
            (family, *record)
            for family in self.FAMILIES
            for record in self.sample(family, pools[family])
        ]
        recorded = [
            (each["family"], each["kind"], each["model"], each["record"])
            for each in self.fixture["records"]
        ]
        self.assertEqual(recorded, sampled)

    def test_each_edit_changes_its_record_and_stays_valid(self) -> None:
        for record in self.fixture["records"]:
            with self.subTest(record["model"], record=record["record"]):
                document = load(model_gltf(record["model"]))
                owner = record["record"]
                before = copy.deepcopy(at_pointer(document, owner))
                for edit in record["edits"]:
                    self.assertTrue(edit["pointer"].startswith(owner))
                    self.assertEqual(at_pointer(document, edit["pointer"]), edit["from"])
                    self.assertNotEqual(edit["from"], edit["to"])
                    set_at_pointer(document, edit["pointer"], edit["to"])
                self.assertNotEqual(at_pointer(document, owner), before)
                payload = document["asset"]["extras"]["vs"]
                errors = self.validator.iter_errors(payload)
                self.assertEqual([error.message for error in errors], [])



EXTRACTED_WEAPONS = ROOT / "Native" / "data" / "models" / "weapons"
WEAPON_COLD_READ_FAMILIES = ("skeleton", "surface")
PALETTES = "/palettes"


def png_rgba_rows(path: Path) -> list[list[list[int]]]:
    """The pixels of an 8-bit RGBA PNG, rows of [r, g, b, a]."""
    data = path.read_bytes()
    at, idat, header = 8, b"", None
    while at < len(data):
        length = int.from_bytes(data[at : at + 4], "big")
        kind, body = data[at + 4 : at + 8], data[at + 8 : at + 8 + length]
        if kind == b"IHDR":
            header = body
        elif kind == b"IDAT":
            idat += body
        at += 12 + length
    width, height = int.from_bytes(header[0:4], "big"), int.from_bytes(header[4:8], "big")
    if header[8:10] != bytes([8, 6]):
        raise ValueError(f"{path} is not 8-bit RGBA")
    raw, stride, rows, previous = zlib.decompress(idat), width * 4, [], bytes(width * 4)
    for row in range(height):
        start = row * (stride + 1)
        kind, line = raw[start], bytearray(raw[start + 1 : start + 1 + stride])
        for i in range(stride):
            left = line[i - 4] if i >= 4 else 0
            up, corner = previous[i], previous[i - 4] if i >= 4 else 0
            if kind == 1:
                line[i] = (line[i] + left) & 0xFF
            elif kind == 2:
                line[i] = (line[i] + up) & 0xFF
            elif kind == 3:
                line[i] = (line[i] + (left + up) // 2) & 0xFF
            elif kind == 4:
                guess = left + up - corner
                pa, pb, pc = abs(guess - left), abs(guess - up), abs(guess - corner)
                pick = left if pa <= pb and pa <= pc else up if pb <= pc else corner
                line[i] = (line[i] + pick) & 0xFF
        previous = bytes(line)
        rows.append([list(line[i : i + 4]) for i in range(0, stride, 4)])
    return rows


def weapon_gltf(model: str) -> Path:
    """The extracted glTF of weapon model `model`, e.g. model.weapon.rapier."""
    return EXTRACTED_WEAPONS / (model.removeprefix("model.weapon.") + ".gltf")


def weapon_palettes(model: str) -> dict:
    """A weapon's palette rows as the cold read addresses them, /palettes/<row>."""
    stem = model.removeprefix("model.weapon.")
    return {"palettes": png_rgba_rows(EXTRACTED_WEAPONS / f"{stem}.palettes.png")}


def weapon_cold_read_pools(
    weapons: Path,
) -> dict[str, dict[str, list[tuple[str, str]]]]:
    """Each family's records by kind, as (model id, JSON pointer).

    Bone 0's rotation is not read, so rotations are the other bones'. As for
    character models, only styled polygons are polygon records. A material is
    one palette row of the weapon's palettes.png, /palettes/<row>.
    """
    pools: dict[str, dict[str, list[tuple[str, str]]]] = {
        family: {} for family in WEAPON_COLD_READ_FAMILIES
    }

    def add(family: str, kind: str, model: str, pointer: str) -> None:
        pools[family].setdefault(kind, []).append((model, pointer))

    documents = [load(path) for path in weapons.glob("*.gltf")]
    documents.sort(key=lambda gltf: gltf["asset"]["extras"]["vs"]["source"])
    for gltf in documents:
        payload = gltf["asset"]["extras"]["vs"]
        model = payload["id"]
        for index in range(len(payload["bones"])):
            add("skeleton", "bone", model, f"{PAYLOAD}/bones/{index}")
        for index in range(1, len(payload["bone_rotations"])):
            add("skeleton", "rotation", model, f"{PAYLOAD}/bone_rotations/{index}")
        for mesh, each in enumerate(gltf["meshes"]):
            for primitive, part in enumerate(each["primitives"]):
                for index, entry in enumerate(part["extras"]["vs"]["polygons"]):
                    if "style" in entry:
                        add(
                            "surface",
                            "polygon",
                            model,
                            f"/meshes/{mesh}/primitives/{primitive}"
                            f"/extras/vs/polygons/{index}",
                        )
        for row in range(7):
            add("surface", "material", model, f"{PALETTES}/{row}")
    return pools


def weapon_cold_read_sample(
    family: str, kinds: dict[str, list[tuple[str, str]]]
) -> list[tuple[str, str, str]]:
    """Five distinct records: the kinds in a seeded order, a seeded record of each."""
    rng = random.Random(f"204:weapon-{family}:1")
    order = rng.sample(sorted(kinds), len(kinds))
    picked = []
    for index in range(5):
        kind = order[index % len(order)]
        record = (kind, *rng.choice(kinds[kind]))
        while record in picked:
            record = (kind, *rng.choice(kinds[kind]))
        picked.append(record)
    return picked


def has_pointer(document, pointer: str) -> bool:
    try:
        at_pointer(document, pointer)
    except (KeyError, IndexError):
        return False
    return True


def five_bit_color(channel: int) -> bool:
    """Whether an 8-bit channel is a 5-bit colour expanded, as ColorOfWord gives it."""
    five = channel >> 3
    return channel == (five << 3) | (five >> 2)


class WeaponColdReadTests(unittest.TestCase):
    """The seeded weapon model cold read (#204, WEP_COLD_READ.md).

    WepColdReadTests.cpp reads, writes back, undoes and encodes the same edits,
    with the bone moves the skeleton records name.
    """

    @classmethod
    def setUpClass(cls) -> None:
        if not EXTRACTED_WEAPONS.is_dir():
            raise unittest.SkipTest("Extracted Native/data is unavailable")
        cls.fixture = load(FIXTURES / "models" / "wep-cold-read-edits.json")
        cls.validator = schema_validator(
            "wep-model.schema.json",
            ("shp-model.schema.json", "actor-animation.schema.json"),
        )

    def test_the_seed_selects_the_recorded_records(self) -> None:
        pools = weapon_cold_read_pools(EXTRACTED_WEAPONS)
        sampled = [
            (family, *record)
            for family in WEAPON_COLD_READ_FAMILIES
            for record in weapon_cold_read_sample(family, pools[family])
        ]
        recorded = [
            (each["family"], each["kind"], each["model"], each["record"])
            for each in self.fixture["records"]
        ]
        self.assertEqual(recorded, sampled)

    def apply(self, document, edits: list, owner: str | None) -> None:
        for edit in edits:
            pointer = edit["pointer"]
            if owner is not None:
                self.assertTrue(pointer.startswith(owner))
            if "from" in edit:
                self.assertEqual(at_pointer(document, pointer), edit["from"])
            else:
                self.assertFalse(has_pointer(document, pointer))
            self.assertNotEqual(edit.get("from"), edit["to"])
            set_at_pointer(document, pointer, edit["to"])

    def check_material(self, record: dict) -> None:
        payload = load(weapon_gltf(record["model"]))["asset"]["extras"]["vs"]
        colors = payload["texture"]["palette_row_colors"]
        for edit in record["edits"]:
            entry = int(edit["pointer"].rsplit("/", 1)[1])
            self.assertTrue(colors // 3 <= entry < colors)
            self.assertEqual(edit["to"][3], 255)
            self.assertTrue(all(five_bit_color(c) for c in edit["to"][:3]))

    def test_each_edit_changes_its_record_and_stays_valid(self) -> None:
        for record in self.fixture["records"]:
            with self.subTest(record["model"], record=record["record"]):
                material = record["kind"] == "material"
                if material:
                    document = weapon_palettes(record["model"])
                else:
                    document = load(weapon_gltf(record["model"]))
                owner = record["record"]
                before = copy.deepcopy(at_pointer(document, owner))
                self.apply(document, record["edits"], owner)
                self.apply(document, record.get("with", []), None)
                self.assertNotEqual(at_pointer(document, owner), before)
                if material:
                    self.check_material(record)
                    continue
                payload = document["asset"]["extras"]["vs"]
                errors = self.validator.iter_errors(payload)
                self.assertEqual([error.message for error in errors], [])


SEQ_COLD_READ_FAMILIES = ("selection", "motion")


def seq_cold_read_pools(models: Path) -> dict[str, dict[str, list[tuple[str, str]]]]:
    """Each family's records by kind, as (model id, glTF JSON pointer).

    The records are those of the OBJ\\*.SEQ banks the character glTFs carry
    (asset.extras.vs.sequences). A track is a vector, scale or command track
    by its initial key; an event script's closing `end` belongs to its script.
    """
    pools: dict[str, dict[str, list[tuple[str, str]]]] = {
        family: {} for family in SEQ_COLD_READ_FAMILIES
    }

    def add(family: str, kind: str, model: str, pointer: str) -> None:
        pools[family].setdefault(kind, []).append((model, pointer))

    documents = [load(path) for path in models.glob("*.gltf")]
    documents.sort(key=lambda gltf: gltf["asset"]["extras"]["vs"]["source"])
    for gltf in documents:
        payload = gltf["asset"]["extras"]["vs"]
        model = payload["id"]
        for index, sequence in enumerate(payload["sequences"]):
            bank = sequence["animation"]["bank"]
            at = f"{PAYLOAD}/sequences/{index}/animation/bank"
            for slot in range(len(bank["map"])):
                add("selection", "mapping", model, f"{at}/map/{slot}")
            for clip in range(len(bank["clips"])):
                add("selection", "clip", model, f"{at}/clips/{clip}")
            for element, value in enumerate(bank["motion"]):
                pointer = f"{at}/motion/{element}"
                if "events" in value:
                    for event, step in enumerate(value["events"]):
                        if step["op"] != "end":
                            add("motion", "event", model, f"{pointer}/events/{event}")
                elif "vector" in value:
                    add("motion", "vector_track", model, pointer)
                elif "raw_scale" in value or "packed_scale" in value:
                    add("motion", "scale_track", model, pointer)
                elif "commands" in value:
                    add("motion", "command_track", model, pointer)
    return pools


def seq_cold_read_sample(
    family: str, kinds: dict[str, list[tuple[str, str]]]
) -> list[tuple[str, str, str]]:
    """Five distinct records: the kinds in a seeded order, a seeded record of each."""
    rng = random.Random(f"205:seq-{family}:1")
    order = rng.sample(sorted(kinds), len(kinds))
    picked = []
    for index in range(5):
        kind = order[index % len(order)]
        record = (kind, *rng.choice(kinds[kind]))
        while record in picked:
            record = (kind, *rng.choice(kinds[kind]))
        picked.append(record)
    return picked


class SeqColdReadTests(ModelColdReadTests):
    """The seeded SEQ bank cold read (#205, SEQ_COLD_READ.md).

    The banks are in the character glTFs, so the edits are checked as the
    character model cold read checks its own. SeqColdReadTests.cpp reads,
    writes back, undoes, encodes and plays the same edits.
    """

    FIXTURE = "animation/seq-cold-read-edits.json"
    FAMILIES = SEQ_COLD_READ_FAMILIES

    @staticmethod
    def pools() -> dict[str, dict[str, list[tuple[str, str]]]]:
        return seq_cold_read_pools(EXTRACTED_MODELS)

    @staticmethod
    def sample(family: str, kinds: dict[str, list[tuple[str, str]]]) -> list:
        return seq_cold_read_sample(family, kinds)


EXTRACTED_ACTOR_TEXTURES = ROOT / "Native" / "data" / "textures" / "actors"
EXTRACTED_SET_REQUESTS = EXTRACTED_CATALOGS / "actors" / "animation-set-requests.csv"
ETM_COLD_READ_FAMILIES = ("region", "binding")
# The overlays a channel's default sheet fills (TextureAnimation.hpp
# kFallbackSheetOverlays), counted from 1.
ETM_DEFAULT_SHEET_OVERLAYS = (5, 7)


def etm_default_cells(layout: dict, channel: int, depth: int, rows: int, width: int):
    """The frames of `channel`'s default sheet in a region `rows` high.

    Each is (frame, x, y, width, height) in region texels from the binding's
    origin row, as TextureFramePixels places frame n: the sheet's columns
    left to right, then down, each the size of its overlay, with x and the
    width on whole halfwords. A sheet's frames end at the region's width and
    bottom, or at the other channel's sheet when that starts below this one:
    the sheets stack, and a cell reaching the next sheet holds its frames.
    """
    origins = layout["texture_cell_origins"]
    origin = origins[channel]
    overlay = layout["texture_overlays"][ETM_DEFAULT_SHEET_OVERLAYS[channel] - 1]
    per_halfword = 16 // depth
    cell_width = overlay["width"] // per_halfword * per_halfword
    height = overlay["height"]
    columns = origin["columns"]
    if not columns or not cell_width or not height:
        return []
    end = min(
        [rows]
        + [
            other["y"]
            for index, other in enumerate(origins[: len(ETM_DEFAULT_SHEET_OVERLAYS)])
            if index != channel and other["columns"] and other["y"] > origin["y"]
        ]
    )
    left = origin["x"] // per_halfword * per_halfword
    cells = []
    frame = 0
    while origin["y"] + (frame // columns + 1) * height <= end:
        x = left + frame % columns * cell_width
        if x + cell_width <= width:
            y = origin["y"] + frame // columns * height
            cells.append((frame, x, y, cell_width, height))
        frame += 1
    return cells


def etm_cold_read_pools(
    sets: Path, textures: Path, models: Path
) -> dict[str, dict[str, list[tuple[str, str]]]]:
    """Each family's records by kind, as (asset id, locator).

    A region image is a record whole (locator ""), and so is each cell its
    actor's default sheets place inside it ("/channels/<c>/frames/<n>"). A
    binding is the texture_region of a set's actor model, by JSON pointer.
    """
    pools: dict[str, dict[str, list[tuple[str, str]]]] = {
        family: {} for family in ETM_COLD_READ_FAMILIES
    }

    def add(family: str, kind: str, asset: str, locator: str) -> None:
        pools[family].setdefault(kind, []).append((asset, locator))

    by_source = {}
    by_id = {}
    for path in models.glob("*.gltf"):
        payload = load(path)["asset"]["extras"]["vs"]
        by_source[payload["source"]] = payload["id"]
        by_id[payload["id"]] = payload
    regions = {}
    for path in textures.glob("*/*.image.json"):
        sidecar = load(path)
        (model,) = (
            by_source[dependency["source"]]
            for dependency in sidecar["provenance"]["dependencies"]
            if dependency["role"] == "texture"
        )
        regions[(f"actor-texture.{path.parent.name}", model)] = sidecar
    # In disc order: the sheet's file, then where each region starts in it.
    for sidecar in sorted(
        regions.values(),
        key=lambda each: (each["provenance"]["source"], each["provenance"]["offset"]),
    ):
        add("region", "image", sidecar["id"], "")
    with EXTRACTED_SET_REQUESTS.open(encoding="utf-8", newline="") as rows:
        textures_of = {row["animation_set"]: row["effect_texture"] for row in csv.DictReader(rows)}
    for path in sampled_set_paths(sets):
        set_id = f"animation-set.{path.stem}"
        for index, entry in enumerate(load(path)["entries"]):
            for model, actor in enumerate(entry["actor_models"]):
                binding = actor["texture_region"]
                if binding is None:
                    continue
                add(
                    "binding",
                    "texture_region",
                    set_id,
                    f"/entries/{index}/actor_models/{model}/texture_region",
                )
                sidecar = regions[(textures_of[set_id], binding["model"])]
                layout = by_id[actor["model"]]["layout"]
                for channel in range(len(ETM_DEFAULT_SHEET_OVERLAYS)):
                    for frame, *_ in etm_default_cells(
                        layout,
                        channel,
                        sidecar["depth"],
                        sidecar["height"] - binding["origin_y"],
                        sidecar["width"],
                    ):
                        add(
                            "region",
                            "cell",
                            sidecar["id"],
                            f"/channels/{channel}/frames/{frame}",
                        )
    return pools


def etm_cold_read_sample(
    family: str, kinds: dict[str, list[tuple[str, str]]]
) -> list[tuple[str, str, str]]:
    """Five distinct records: the kinds in a seeded order, a seeded record of each."""
    rng = random.Random(f"207:etm-{family}:1")
    order = rng.sample(sorted(kinds), len(kinds))
    picked = []
    for index in range(5):
        kind = order[index % len(order)]
        record = (kind, *rng.choice(kinds[kind]))
        while record in picked:
            record = (kind, *rng.choice(kinds[kind]))
        picked.append(record)
    return picked


def etm_edited_pixels(
    width: int, height: int, indices: bytes, ops: list[dict]
) -> tuple[int, bytearray]:
    """The region's height and row-major indices after the fixture's pixel ops.

    resize keeps the top lines and adds lines of index 0; copy moves a
    rectangle (read whole before it is written); mirror reverses each line of
    a rectangle; recolor replaces one index inside a rectangle.
    """
    pixels = bytearray(indices)

    def line(x: int, y: int, size: int) -> slice:
        return slice(y * width + x, y * width + x + size)

    for op in ops:
        if op["op"] == "resize":
            lines = op["height"]
            pixels = pixels[: width * lines] + bytearray(width * max(0, lines - height))
            height = lines
            continue
        if op["op"] == "copy":
            (from_x, from_y), (to_x, to_y), (w, h) = op["from"], op["to"], op["size"]
            rows = [bytes(pixels[line(from_x, from_y + row, w)]) for row in range(h)]
            for row, values in enumerate(rows):
                pixels[line(to_x, to_y + row, w)] = values
            continue
        (x, y), (w, h) = op["at"], op["size"]
        for row in range(y, y + h):
            values = pixels[line(x, row, w)]
            if op["op"] == "mirror":
                values = values[::-1]
            else:
                values = bytes(op["to"] if value == op["from"] else value for value in values)
            pixels[line(x, row, w)] = values
    return height, pixels


class EtmColdReadTests(unittest.TestCase):
    """The seeded ETM region cold read (#207, ETM_COLD_READ.md).

    EtmColdReadTests.cpp writes back, rebuilds and draws the same edits.
    """

    @classmethod
    def setUpClass(cls) -> None:
        if not EXTRACTED_ACTOR_TEXTURES.is_dir():
            raise unittest.SkipTest("Extracted Native/data is unavailable")
        cls.fixture = load(FIXTURES / "models" / "etm-cold-read-edits.json")
        cls.validator = schema_validator(
            "animation-set.schema.json", ("actor-animation.schema.json",)
        )

    def test_the_seed_selects_the_recorded_records(self) -> None:
        pools = etm_cold_read_pools(
            EXTRACTED_SETS, EXTRACTED_ACTOR_TEXTURES, EXTRACTED_MODELS
        )
        sampled = [
            (family, *record)
            for family in ETM_COLD_READ_FAMILIES
            for record in etm_cold_read_sample(family, pools[family])
        ]
        recorded = [
            (
                each["family"],
                each["kind"],
                each["image"] if each["family"] == "region" else each["set"],
                each["record"],
            )
            for each in self.fixture["records"]
        ]
        self.assertEqual(recorded, sampled)

    def test_each_pixel_edit_turns_its_region_into_the_recorded_one(self) -> None:
        from PIL import Image

        for record in self.fixture["records"]:
            if record["family"] != "region":
                continue
            with self.subTest(record["image"], record=record["record"]):
                sheet, name = record["image"].removeprefix("image.actor-texture.").split(".")
                with Image.open(EXTRACTED_ACTOR_TEXTURES / sheet / f"{name}.png") as png:
                    self.assertEqual(png.mode, "P")
                    width, height = png.size
                    indices = png.tobytes()
                self.assertEqual(hashlib.sha256(indices).hexdigest(), record["from_sha256"])
                _, edited = etm_edited_pixels(width, height, indices, record["pixels"])
                self.assertEqual(hashlib.sha256(edited).hexdigest(), record["to_sha256"])

    def test_each_binding_edit_changes_its_record_and_stays_valid(self) -> None:
        for record in self.fixture["records"]:
            if record["family"] != "binding":
                continue
            with self.subTest(record["set"], record=record["record"]):
                path = EXTRACTED_SETS / (
                    record["set"].removeprefix("animation-set.") + ".json"
                )
                document = load(path)
                owner = record["record"]
                before = copy.deepcopy(at_pointer(document, owner))
                for edit in record["edits"]:
                    self.assertTrue(edit["pointer"].startswith(owner))
                    self.assertEqual(at_pointer(document, edit["pointer"]), edit["from"])
                    set_at_pointer(document, edit["pointer"], edit["to"])
                self.assertNotEqual(at_pointer(document, owner), before)
                errors = self.validator.iter_errors(document)
                self.assertEqual([error.message for error in errors], [])


EXTRACTED_ARCHETYPES = ROOT / "Native" / "data" / "models" / "archetypes"
ZUD_COLD_READ_FAMILIES = ("header", "parts", "motion")
ZUD_HEADER_KINDS = (
    "model_id",
    "blade",
    "weapon_category",
    "weapon_material",
    "shield",
    "shield_material",
    "movement_class",
)
ZUD_PART_KINDS = ("body", "weapon", "shield", "common_animation", "battle_animation")


def zud_cold_read_pools(
    archetypes: Path,
) -> dict[str, dict[str, list[tuple[str, str]]]]:
    """Each family's records by kind, as (archetype id, JSON pointer).

    Every header member and part is a record of each archetype, a part
    whatever it holds. Motion records are those of the banks an archetype
    holds itself ({"bones", "bank"}), sorted as the SEQ cold read sorts a
    bank's (seq_cold_read_pools) and counted in the motion family.
    """
    pools: dict[str, dict[str, list[tuple[str, str]]]] = {
        family: {} for family in ZUD_COLD_READ_FAMILIES
    }

    def add(family: str, kind: str, archetype: str, pointer: str) -> None:
        pools[family].setdefault(kind, []).append((archetype, pointer))

    documents = []
    for path in archetypes.glob("*.json"):
        document = load(path)
        if document.get("schema") == "vs.actor-archetype":
            documents.append((f"archetype.{path.stem}", document))
    documents.sort(key=lambda each: each[1]["source"])
    for archetype, document in documents:
        for member in ZUD_HEADER_KINDS:
            add("header", member, archetype, f"/header/{member}")
        for part in ZUD_PART_KINDS:
            add("parts", part, archetype, f"/{part}")
        for part in ("common_animation", "battle_animation"):
            own = document[part]
            if not own or "bank" not in own:
                continue
            bank, at = own["bank"], f"/{part}/bank"
            for slot in range(len(bank["map"])):
                add("motion", "mapping", archetype, f"{at}/map/{slot}")
            for clip in range(len(bank["clips"])):
                add("motion", "clip", archetype, f"{at}/clips/{clip}")
            for element, value in enumerate(bank["motion"]):
                pointer = f"{at}/motion/{element}"
                if "events" in value:
                    for event, step in enumerate(value["events"]):
                        if step["op"] != "end":
                            add("motion", "event", archetype, f"{pointer}/events/{event}")
                elif "vector" in value:
                    add("motion", "vector_track", archetype, pointer)
                elif "raw_scale" in value or "packed_scale" in value:
                    add("motion", "scale_track", archetype, pointer)
                elif "commands" in value:
                    add("motion", "command_track", archetype, pointer)
    return pools


def zud_cold_read_sample(
    family: str, kinds: dict[str, list[tuple[str, str]]]
) -> list[tuple[str, str, str]]:
    """Five distinct records: the kinds in a seeded order, a seeded record of each."""
    rng = random.Random(f"200:zud-{family}:1")
    order = rng.sample(sorted(kinds), len(kinds))
    picked = []
    for index in range(5):
        kind = order[index % len(order)]
        record = (kind, *rng.choice(kinds[kind]))
        while record in picked:
            record = (kind, *rng.choice(kinds[kind]))
        picked.append(record)
    return picked


class ZudColdReadTests(unittest.TestCase):
    """The seeded enemy archetype cold read (#200, ZUD_COLD_READ.md).

    ZudColdReadTests.cpp resolves, writes back, undoes and previews the same
    edits, and encodes and plays the edited banks.
    """

    @classmethod
    def setUpClass(cls) -> None:
        if not EXTRACTED_ARCHETYPES.is_dir():
            raise unittest.SkipTest("Extracted Native/data is unavailable")
        cls.fixture = load(FIXTURES / "models" / "zud-cold-read-edits.json")
        cls.validator = schema_validator(
            "actor-archetype.schema.json", ("actor-animation.schema.json",)
        )

    def test_the_seed_selects_the_recorded_records(self) -> None:
        pools = zud_cold_read_pools(EXTRACTED_ARCHETYPES)
        sampled = [
            (family, *record)
            for family in ZUD_COLD_READ_FAMILIES
            for record in zud_cold_read_sample(family, pools[family])
        ]
        recorded = [
            (each["family"], each["kind"], each["archetype"], each["record"])
            for each in self.fixture["records"]
        ]
        self.assertEqual(recorded, sampled)

    def apply(self, document, edits: list, owner: str | None) -> None:
        for edit in edits:
            pointer = edit["pointer"]
            if owner is not None:
                self.assertTrue(pointer.startswith(owner))
            value = at_pointer(document, pointer)
            if "from_bones" in edit:
                # An own bank, named by its bones.
                self.assertEqual(sorted(value), ["bank", "bones"])
                self.assertEqual(value["bones"], edit["from_bones"])
            else:
                self.assertEqual(value, edit["from"])
            self.assertNotEqual(value, edit["to"])
            set_at_pointer(document, pointer, edit["to"])

    def test_each_edit_changes_its_record_and_stays_valid(self) -> None:
        for record in self.fixture["records"]:
            with self.subTest(record["archetype"], record=record["record"]):
                stem = record["archetype"].removeprefix("archetype.")
                document = load(EXTRACTED_ARCHETYPES / f"{stem}.json")
                owner = record["record"]
                before = copy.deepcopy(at_pointer(document, owner))
                self.apply(document, record["edits"], owner)
                self.apply(document, record.get("with", []), None)
                self.assertNotEqual(at_pointer(document, owner), before)
                errors = self.validator.iter_errors(document)
                self.assertEqual([error.message for error in errors], [])


class HelpAtlasSchemaTests(SchemaChecks, unittest.TestCase):
    """vs.help-atlas (Content/HelpAtlas.hpp), indexed HELP atlas metadata."""

    schema_file = "help-atlas.schema.json"
    header = "HelpAtlas.hpp"
    constant = "kHelpAtlasSchema"
    fixture = "sample.json"
    fixture_directory = "help-atlas"

    def edits(self) -> dict:
        return {
            "a newer version": lambda d: d.update(schema_version=2),
            "an unknown member": lambda d: d.update(extra=1),
            "a source path outside the HELP corpus": lambda d: d["source"].update(
                path="SMALL/HELP15.HF1"
            ),
            "an unsupported depth": lambda d: d.update(depth="indexed16"),
            "a tile ID beyond the source bank": lambda d: d["tiles"][0].update(
                id="tile.ui.help.basic-controls.indexed4.source-768"
            ),
            "a UV past the maximum atlas width": lambda d: d["tiles"][0][
                "uv_rect"
            ].update(u1=769),
            "a source tile past the atlas limit": lambda d: d["tiles"][0].update(
                source_index=768
            ),
            "an indexed4 atlas with the wrong width": lambda d: d["layout"].update(
                width=384
            ),
            "an indexed4 palette with multiple CLUTs": lambda d: d["palettes"][0].update(
                source_clut_count=2
            ),
            "a palette ID beyond the CLUT bank": lambda d: d["palettes"][0].update(
                id="palette.ui.help.basic-controls.indexed4.clut-256"
            ),
            "a sprite with no tile references": lambda d: d["sprites"][0].update(
                tile_ids=[]
            ),
        }


class HelpPageSchemaTests(SchemaChecks, unittest.TestCase):
    """vs.help-page (Content/HelpPage.hpp), a manual topic's help page."""

    schema_file = "help-page.schema.json"
    header = "HelpPage.hpp"
    constant = "kHelpPageSchema"
    fixture = "sample.json"
    fixture_directory = "help-page"

    def edits(self) -> dict:
        def blink(**changes):
            return lambda d: d["illustrations"][0]["blink"].update(changes)

        return {
            "a newer version": lambda d: d.update(schema_version=2),
            "an unknown member": lambda d: d.update(extra=1),
            "an unknown topic": lambda d: d.update(topic="bestiary"),
            "a source outside the HELP corpus": lambda d: d.update(
                source="SMALL/HELP15.HF0"
            ),
            "a line that is not a text ID": lambda d: d["lines"].__setitem__(0, "x"),
            "a numeric line": lambda d: d["lines"].__setitem__(1, 0),
            "more lines than a page holds": lambda d: d.update(lines=[None] * 2001),
            "an illustration with no palette": lambda d: d["illustrations"][0].pop(
                "palette"
            ),
            "an illustration wider than the panel": lambda d: d["illustrations"][
                0
            ].update(width=321),
            "a position past the page": lambda d: d["diagram_lines"][0]["to"].update(
                y=26001
            ),
            "a colour that is not #rrggbb": lambda d: d["diagram_lines"][0].update(
                color="#ff80"
            ),
            "a blink frame other than shown or hidden": blink(visible_frames="#x"),
            "a blink with no frames": blink(visible_frames=""),
            "a blink frame of no ticks": blink(frame_ticks=0),
            "a blink frame longer than a minute": blink(frame_ticks=3601),
        }


if __name__ == "__main__":
    unittest.main()
