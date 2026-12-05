# Asset Pipeline: rooms and zones

[Asset pipeline index](../ASSET_PIPELINE.md)

### 6.3 Rooms (MPD → room JSON + glTF, #198)

All 512 `MAP\MAP*.MPD` files share one format (`Content/MpdFile.hpp`). A file starts with a 0x30-byte header of six
(offset, size) pairs: room data, event triggers, entry script, door scripts, placements and loot. The room data is
24 section lengths followed by those sections, or 64 zero bytes in a placeholder room. The four typed families
(`RoomGeometry.hpp`, `RoomNavigation.hpp`, `RoomEffects.hpp`, `RoomGameplay.hpp`) decode the sections, and
`Content/RoomDefinition.hpp` composes them.

`VS.Extract rooms <datadir> [--force]` (and `extract`, after `tables`) converts every room with converter `mpd-room`
version 3 (`Extract/RoomConversion.hpp`) into `rooms\<MAP>\` (id `room.map.map009`):
- `room.json` (`vs.room`, [schema](../../Native/Content/schemas/rooms/room.schema.json)): `geometry` names the model;
  `navigation` holds collision, tiles, camera bounds, AI, floor and lock triggers, view occlusion and platforms;
  `effects` holds lighting, texture effects and effect scripts; `gameplay` holds doors, environment, minimap, tiled
  background, containers, sound, triggers, scripts, placements and loot. Doors name their target rooms, placements
  their enemy templates, loot its items and traps their actions (6 to 21 of `catalogs\battle\actions.csv`) by id;
  without that table no room may hold a trap. A floor trigger needs a `room_trigger` tile cell; the game reads no
  record without it (#564). Scripts stay byte code until #202.
- `geometry.gltf` + `geometry.bin` (`vs.room-geometry-gltf`): unlit, nearest-sampled materials with vertex colours;
  each primitive draws one texture page and palette with one blend mode (`extras.vs`). The 91 script-only rooms have
  none.
- `collision.floor.png` and `collision.ceiling.png`: the height grids.
- `import\room.json` (`vs.room-import`): the bytes the definition omits, for an exact MPD rebuild.

The textures are the room's zone's (§6.9). Each page and palette a primitive uses becomes an indexed preview PNG in
`textures\zone\<ZONE>\bound\<nn>-<clut>.png`, which the glTF references. Colour 0x0000 is transparent. A room no
zone holds (`unreferenced` in the manifest) has no textures. A room's manifest output depends on its zone file and
on every zone, background, item-name and action file (`SLUS_010.40`) its ids come from.

The converter writes nothing unless every room rebuilds its source byte for byte and reads back to the same
definition. It refuses a room without zone tables ("convert the zones first"). A run where every room and dependency
is unchanged writes nothing, so edits survive; any changed source or dependency reconverts every room and replaces
edits, as `--force` does.

The game requires `mpd-room` version 3 and loads each room it reads from `room.json` (`Content/ConvertedRooms.hpp`),
never the disc file or `import\room.json`; the section loader installs the loaded definition as the current room's
instance (`Field/LoadedRoom.hpp`). The room events load the instance's triggers and scripts, one script image per
door entry with no offset table, and spawning reads the instance's typed placements. The save summary's artwork
reads the save point of the converted room its saved zone slot holds (`Content::ZoneSlotRoomId`), and save validation
checks a snapshot's location and room cache against that room's grid, area map scene and placement count.
The loader never encodes a room: `Content::ValidateRoom` holds the runtime's domains (ids, counts and indices
the game's tables accept), while `EncodeRoom`'s table and byte limits apply only to rebuilding an MPD, so a room
edited past them (say, with 18 floor triggers) loads.

### 6.9 Zones (ZND → CSV tables, #199, #517)

A `MAP\ZONE*.ZND` is what the room loader reads when the zone changes (`Content/ZndFile.hpp`; the game's `_loadZnd`). Its 0x1C-byte header holds the room table, enemy section and texture section (each as offset and size) and the zone's music id. A reserved word follows, zero in every file. The sections are packed back to back to the end of the file:
- **Room table:** (sector, read size) per slot; an empty slot is (0, 0).
- **Enemy section:** a count, that many ZUD (sector, read size) entries, then that many 0x464-byte templates (`vs_CharInitData`, `Actors/CharacterInit.hpp`).
- **Texture section:** either 32 zero bytes, or four table sizes of which only the first is used, followed by that table: a count and that many TIMs, each after its byte size.

`VS.Extract tables <datadir>` (and `extract`) converts every zone with converter `znd-tables` version 15
(`Extract/ZndConversion.hpp`, `Content/ZoneTables.hpp`). `tables` runs after `models`, because the zones name the
enemy archetypes (§6.2.5), and after the action catalog, because limbs name actions. It writes seven CSV tables, each with a committed schema that is written beside it and must
match (a test checks this). Columns are described in the schemas; the rules they do not express are:

| Table ([schema](../../Native/Content/schemas/catalogs/)) | Rows and identities |
|---|---|
| `world\zones.csv` ([schema](../../Native/Content/schemas/catalogs/world/zones.schema.json)) | `id` `zone.map.zone009`; `room_slots` is the room table's length, used or not |
| `world\zone-rooms.csv` ([schema](../../Native/Content/schemas/catalogs/world/zone-rooms.schema.json)) | one row per used slot, naming the room by id (`room.map.map009`) |
| `world\zone-textures.csv` ([schema](../../Native/Content/schemas/catalogs/world/zone-textures.schema.json)) | the texture table's images by id, in upload order |
| `enemies\zone-enemies.csv` ([schema](../../Native/Content/schemas/catalogs/enemies/zone-enemies.schema.json)) | one row per template: `id` `enemy.map.zone009.00`, `zone`, `slot`, the `archetype` it loads (`archetype.map.z009u00`) and its `kind`; `name` and `weapon_name` are text (below) |
| `enemies\enemy-kinds.csv` ([schema](../../Native/Content/schemas/catalogs/enemies/enemy-kinds.schema.json)) | one row per enemy kind: `id` `enemy-kind.ghast`, `legacy_id` the number the game stores (below) |
| `enemies\zone-enemy-limbs.csv` ([schema](../../Native/Content/schemas/catalogs/enemies/zone-enemy-limbs.schema.json)) | one row per limb, except its armour part |
| `enemies\zone-enemy-parts.csv` ([schema](../../Native/Content/schemas/catalogs/enemies/zone-enemy-parts.schema.json)) | one row per equipment part: `weapon.blade`, `weapon.grip`, `weapon.gem1-3`, `shield.base`, `shield.gem1-3`, `accessory`, `limb0-5.armor` |

All seven tables receive early informational `display_name` columns through §1.2. `zone-enemies.csv` shows the
decoded enemy name; its `name` and `weapon_name` text columns are what the game reads. `enemy-kinds.csv` shows its
kind's first template name and number (`Zombie (kind 3)`).
`zone-enemy-limbs.csv` adds the body part the target labels show (`Wyvern - limb 1 (NECK)`): the tag of the body
model's first bone whose low limb nibble is the limb plus 1, as the spawn picks it, indexing BATTLE.PRG's limb names.
`labels` replaces the older `Enemy - limb N` captions it generated but keeps edited ones.

**Named fields and domains (versions 2-15).** Enemy class, equipment materials (the shared material domain),
physical types, class ratings and affinities use the named domains in the schemas, and the schemas describe every
template column from its upstream consumer. Rules beyond the schemas:
- Version 3 names the parts' `damage_type`, `cost_type` (the resource the base attack spends) and `material`, and
  splits `shape_bits` into `attack_shape` (the shared volume-shape domain) and `attack_angle` (bits 3-7), as upstream
  `vs_Range`. Part `category` stayed an integer until version 15 (below).
- Version 4 writes the enemies' `status_immunities` as status flags named as in `status-rules.csv` (`none` when
  empty). Upstream `applyStatus` masks each status with them, and an enemy immune to `spell-immunity` starts with
  that status (`func_80076784`).
- Version 6 names each limb's four action slots `action_1`-`action_4` by `battle\actions.csv` id (blank for none,
  the game's action 0). `action_N_special_sequence` is the slot's 1-based special-attack sequence (0 = none), which
  `func_8007138C` plays for actions 141-223. Only the base action catalog resolves ids; catalog layers do not.
- Version 8 makes the limbs' `agility_defense_bonus` signed, as the runtime limb's byte is. `getAgilityDifference`
  and `getIntelligenceDifference` add it to the defender's totals, so the disc's 251, 246, 241 and 206 are -5, -10,
  -15 and -50.
- Version 10 splits the enemies' AI settings word (0x2C, the former signed `ai_settings`) into the 19 fields
  `func_800E5A9C` decodes: presets that index the battle program's AI tables, behavior flags, `tile_step_limit`,
  `relation_category` (`func_800E7370`'s hostile/neutral/passive/ashley-ally classes) and `flee_rule`
  (`func_800D8EF4`). A room placement can override `relation_category` and the fields after it (bits 21-31,
  `func_800E5A74`). On the disc, 447 templates are hostile, 7 neutral and 1 an Ashley ally, and none flees.
- Version 11 drops the class arrays' `class_storage_6`/`class_storage_7` and the affinity arrays'
  `affinity_storage_7` columns: those tail bytes are reserved (Exactness), not classes or elements.
- Version 12 writes the 24-byte `name` and `weapon_name` slots (`vs_CharInitData`; `func_80076784` and
  `dropWeaponRand` copy them whole) as text in the game's glyph set, at most 23 bytes before the E7 terminator, with
  `Content::GameTextCodec`'s `{token}` markup. A space is the word gap `FA 06`; a gap at either end stays
  `{spacing:6}`. An empty cell is an all-zero slot. The disc's 910 slots end in E7 with zero tails, so the text
  rebuilds every byte; a slot with a non-zero tail, a lone E7 or the space glyph `0x8F` is refused rather than
  approximated. Localized string IDs remain #500.
- Version 13 names each template's kind (0x00, the former `sub_type`) by `enemy-kinds.csv` id. The number is the
  actor's `subType`: a defeat sets its bestiary kill bit (`updateEnemyKills`), and the orbiting boss AI is kinds 172
  and 173 (`func_800E5A9C`, `func_800DE3E4`). A kind's id is the slug of its first named template's name (zone, then
  slot), Latin-1 letters folded to ASCII. When kinds share a slug, or it is empty (`untitled`) or ends in a number,
  `-<number>` follows, so ids are distinct and stable across runs. Of the disc's 168 kinds, 54 have unnumbered
  ids. A kind is required; a new kind is a new row with an unused `legacy_id`. The bestiary still matches kinds by
  number range.
- Version 14 names the parts' `gem_effects` by what `getAttackGemBuff`, `getDefenseGemBuff`, `func_8007FE5C` and
  `func_800803A4` do with each code: weapon gems raise hit chance or damage, shield gems lower hit chance or damage
  taken, and `evade-<status>` lowers the chance of hits that apply that status. An effect works only in the
  equipment that reads it. No code reads 10, 15, 17, 20 or codes above 21, so they are refused. The disc's enemy
  gems use `physical-hit-chance-up`, `spell-hit-chance-up`, `physical-evasion-up`, `spell-evasion-up` and four
  `evade-<status>` effects.
- Version 15 names the parts' `category` from the part's own list, because a code means a different thing in each
  part: blades use the blade categories (`dagger` … `crossbow`), grips `short-grip`, `long-grip`, `polearm-grip`
  and `crossbow-grip` (ITEMHELP 641-644, the decomp's asset keys), the shield, accessory and armour `shield`,
  `helm`, `breast-armor`, `leggings`, `glove` (ITEMHELP 645-649) and `accessory` (7), and gems only `none`. The
  schema writes such a column with `selected_by` (here `part`) and one `variants` entry per list (`when` names the
  parts, `enum` the codes); a code outside the row's list is refused. On the disc each of the 233 grips holds the
  blade categories `kGripBladeCategories` allows it.
- DP splash columns identify their zero-based destination limb and percent units. A limb index is topology, not a
  universal head/arm/leg name; actual body-part names depend on the model.
- Units (descriptions only, no version change): drop rates are chances in 255 (0 never, 255 always); range and reach
  steps are 32 world units (a room tile is 128); angles are pitch in 11.25° steps. Equipment ratings add 1% attack
  per 4 points and 1% defense per point, and the blades' `attack_shape` is stored but unread: base attacks use their
  action's ellipsoid with the equipped blade's extents and angle.
- The old enemy `material` column becomes `movement_class`. It feeds both gait/movement and body-load selection,
  **not** the equipment material enum. Its packed semantics, and those of `gait_class` (its locomotion high byte),
  remain an explicit blocker rather than guessed names; their schemas list only the bits consumers test.
- Mappings follow `StringTables.hpp`'s status indices, `Targeting.cpp`, `EquipmentStats.cpp`,
  `EquipmentAffinity.cpp` and `ActorSpawning.cpp`, with upstream structures/consumers in `BATTLE.PRG/charInit.h`
  and `146C.c`.

Schemas expose each renamed column's `legacy_name`. Readers accept either name, but refuse both names for one
column; enum numeric aliases remain supported. `VS.Extract authoring <datadir>` upgrades existing headers and enum
spellings without replacing IDs, labels, record values or row order. It validates all seven tables and compares every
decoded native record before writing, then publishes the new converter version last. It splits a version-2
`shape_bits` cell into its two columns, refusing a value they cannot hold or a table with both forms, and names a
version-3 numeric `status_immunities` cell (signed or unsigned), refusing a number outside 32 bits. It drops a
version-4 reserved byte column (below) only when every cell holds the value the tables now give that byte. It names
a version-5 numeric action cell, refusing an id the action catalog lacks, and drops `action_N_index` only when every
cell is N-1. Rows are kept, so a limb whose only non-zero bytes were those indices keeps an all-zero row that a fresh
conversion would omit; both read the same. It drops version 6's equipment index columns only when every cell is 0,
and rewrites a version-7 `agility_defense_bonus` of 128-255 as the same byte's signed value. It drops version 8's
`zud_index` only when every cell equals its row's `slot`, and splits a version-9 `ai_settings` cell (signed or
unsigned), refusing a value outside 32 bits or one with bits 0-1 set. It drops version 10's class and affinity
`storage` columns (version 1's `class_7`, `class_8` and `affinity_8`) only when every cell is 0. It decodes version
11's 48-digit hexadecimal names to text, refusing a slot the text cannot rebuild. It names version 12's numeric
`sub_type` cells as `kind` ids and writes `enemy-kinds.csv`, refusing a table with both columns or numeric kinds
beside an existing kinds table.
A normal `tables` run upgrades version 1-12 tables before considering
source reconversion, preserving existing native edits. Unknown enum codes remain preservable by the raw ZND codec, but are refused as native authoring values.
This does not resolve the remaining part categories, strings, semantic identities or relational enemy
definitions.

**Exactness.**
- Every bit of a template is in exactly one column or is a reserved byte, and a test checks the coverage.
- Reserved bytes have no column (version 4's `raw_<offset>` columns). The enemy's +0x33, +0x236 and +0x237 and
  each limb's +0x5A and +0x5B are zero padding in every disc template. A limb's +0x52 is 1 exactly when its
  `armor_material` is not `none`. Upstream `applyArmorStats` copies it into equipment state that nothing reads.
  Each limb's action slot N holds index N-1 at +0x13+4(N-1) in every disc template; `func_80076784` copies it into
  the actor's slot, where nothing reads it. The equipment indices (`weapon_index` 0x126, `shield_index` 0x202,
  `accessory_index` 0x235, each limb armour's +0x53 and each part's +0x17) are 0 (not from the inventory) in every
  disc template. The `apply*Stats` functions copy them into actor stats, and only `vs_mainMenu_initInventory` reads
  them, from the player's. The ZUD index (0x460, 4 bytes, upstream `mpdIdentifer`) is the template's `slot` in
  every disc template: `func_800775C0` loads the zone's ZUD entry it names, and entry N is template N's `archetype`
  (`loadZndEnemies`), so `archetype` is the one model reference. Bits 0-1 of 0x2C, below the AI settings, are 0
  in every disc template and nothing reads them. So are the class and affinity arrays' tails (each part's +0x26,
  +0x27 and +0x2F, each limb's +0x0F): `apply*Stats` and the loot copies take classes 0-5 and affinities 0-6,
  damage indexes them by a 0-5 enemy class and an action's 3-bit affinity less one, and the menus show, sort and
  combine the same ranges (`setClassAffinities`). The converter refuses a template whose reserved
  bytes differ, so every rebuild stays exact.
- A limb or part whose fields are all zero, and an empty room slot, has no row; a missing row reads as zeros plus
  its reserved bytes.
- Rows name files by id, never by sector. The rebuild takes each named file's sector and sector-rounded size from `files.tsv` as it is now.

**Zone textures.** The texture table's TIMs become `textures\zone\<ZONE>\<nn>.png` with their sidecars (image id
`image.map.zone009.00`), using the shared TIM rules (§6.4). Provenance names the zone, its hash and the TIM's byte
offset. They are 16-bit: room palette rows and texture pages, kept as the words the zone uploads. Each room's glTF
material binds a page's packed 4- or 8-bit indices to a palette row, with an indexed preview under `bound\` (§6.3).

**Manifest and reruns.** The manifest has one output per zone (`zone.map.zone009`), listing the fourteen table files it shares with every zone and its own images; an authoring upgrade adds a new table's files to every zone's list. The tables hold every zone, so a run that converts any zone writes them all. A run whose zones are all unchanged writes nothing, so edits survive; `--force` rewrites everything.

**Refusals.** The converter writes nothing unless every zone's rows and images rebuild the source file byte for byte and the tables read back to the same rows. It refuses:
- a room or ZUD entry whose sector starts no extracted MPD or ZUD, or whose size is not that file's read;
- an empty texture table;
- an archetype that the `zud-json` converter has not recorded ("convert the models first").

**Runtime.** The room loader's zone read (`RoomLoadingLive`, `BeginConvertedZoneRead`) fills the block the disc read
would have filled from `Content::LoadConvertedZone` and never reads the zone file. It completes in the requesting
update. This is **EC-04-T-ZND**, not completion of #199: the native input is still repacked in memory for an
original-layout consumer. Replace that path with typed zone/enemy definitions; do not make its byte-sized block the
native authoring or allocation limit.
- The tables are read once and kept while their files and `battle\actions.csv` are unchanged.
- Each texture image must name its zone and that zone's manifest hash, and is rebuilt into its TIM (`Content::TimFromImage` and `EncodeTim`, shared with the importer).
- A table error names the file, line and column. An unknown room, archetype, action, kind or image, a stale image, or a zone rebuilt larger than the read's block is refused with the cause logged. The loader then refuses the zone as a failed read.
- `RequireConversions` refuses to start without a current `znd-tables` output for every zone.

Open work: #199 (relational species, variant, loadout and loot tables; part references to the item catalog; SQLite
and patch/mod layers; production spawn, combat, drop and bestiary evidence for edited enemies; a zone rebuilt larger
than its original read).
