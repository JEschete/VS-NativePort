# Asset Pipeline: rooms

[Asset pipeline index](../ASSET_PIPELINE.md)

### 6.3 Rooms (MPD → room JSON + glTF, #198)

All 512 `MAP\MAP*.MPD` files share one format (`Content/MpdFile.hpp`). A file starts with a 0x30-byte header of six
(offset, size) pairs: room data, event triggers, entry script, door scripts, placements and loot. The room data is
24 section lengths followed by those sections, or 64 zero bytes in a placeholder room. The four typed families
(`RoomGeometry.hpp`, `RoomNavigation.hpp`, `RoomEffects.hpp`, `RoomGameplay.hpp`) decode the sections, and
`Content/RoomDefinition.hpp` composes them.

`VS.Extract rooms <datadir> [--force]` (and `extract`, after `tables` and `enemies`) converts every room with
converter `mpd-room` version 16 (`Extract/RoomConversion.hpp`) into `rooms\<slug>\`:
- `room.json` (`vs.room`, [schema](../../Native/Content/schemas/rooms/room.schema.json)): `geometry` names the model;
  `navigation` holds collision, tiles, camera bounds, AI, floor and lock triggers, view occlusion and platforms;
  `effects` holds lighting, texture effects and effect scripts; `gameplay` holds doors, environment, minimap, tiled
  background, containers, sound, triggers, scripts, placements and loot. Doors name their target rooms, placements
  their enemies, loot its items, the tiled background its layout and traps their actions
  (`catalogs\battle\actions.csv` 6-21) by id;
  without that table no room may hold a trap. Loot parts name their categories, damage types, costs and shapes
  and key their class, affinity and type ratings by name; each part lists the `difficulties` (`difficulty-0`,
  `normal`) that offer it, and the game always runs at `normal`. The weapon's name is text (§6.9 name markup).
  A chest part or stack can name an [item](ITEM_DEFINITIONS.md) without an import number. Omit `sub_id`
  on such a part. Enemy `drop`, `second_drop` and `random_drop` also accept native miscellaneous items.
  Optional `additional_drops` is an ordered array of further guaranteed stacks, e.g.
  `[{"item":"consumable.tonic","count":2}]`. It consumes no draws and precedes the random roll.
  Native-only items and extra guarantees have no MPD export; neither creates a numeric event or lock alias.
  Room triggers use [named conditions](#trigger-conditions) and [scene roles](EVENTS.md#authoring).
  An enemy placement names its definition (`enemy`, `catalogs\enemies\enemies.csv`) and keeps its zone template's
  `enemy-imports.csv` row as `template`, from which the converter binds the definition
  ([placements](ENEMY_IDENTITY.md#placements)); direct MPD decoding has only the template slot. Room spawning builds
  the actor from that definition (`Actors::BuildLiveEnemyTemplate`), and its kill records the definition's sub-type.
  An enemy placement names its spawn test on the story progress flag (`story_progress`),
  its AI `decision`, the group it `follows_group`, a `wander` that roams or keeps a centre and radius, and a
  `template_override` of the zone template's relation, hostility, flee and terrain settings; override bits set
  without the override flag are unread by the game and stay in the import. Placements and door entries give their
  tile's `layer` (0 and 1 are the
  room's, 2 + n is moving platform n); a door entry or untemplated enemy that `drops_in` falls onto layer 0, and a
  templated enemy stands on layer 0 or 1. An enemy names its `palette_set` (0 or 1) and `combat_pose` (`idle`,
  `ready`, `alternate-ready`), and an object its `gimmick` (`rolling`, `breakable`, `sliding`, `gliding`, `carried`,
  `stacking-a`, `stacking-b` or `fixed`: how Ashley moves it and how it lands), a breakable one its `durability`
  (landings before it breaks, 1 to 15), and the `raised_tiles` it sits above its tile; placement bits the game never
  reads stay in the import. Tile cells name the AI's `ai_target_exposed`, `ai_flight_detour_stop` and
  `ai_walk_detour_stop` tiles, and the weather its `wind_elevation`. Enemy and door entry `facing_quadrant` 0 faces
  -z, 1 -x, 2 +z and 3 +x. View occlusion names the `camera_yaw` it applies to in degrees (0, 45, ..., 315, a
  script camera facing times 45). A floor trigger needs a `room_trigger` tile cell; the game reads no
  record without it (#564). Entry and door scripts are typed event programs (`instructions` and `text`, the
  `vs.event-script` instruction set, [EVENTS](EVENTS.md)).
- `geometry.gltf` + `geometry.bin` (`vs.room-geometry-gltf` 2): unlit, nearest-sampled materials with vertex colours;
  each primitive draws one texture page and palette with one blend mode (`extras.vs`). A group lists the
  `culled_camera_yaws` it is not drawn at outside first-person view. The 91 script-only rooms have
  none.
- `collision.floor.png` and `collision.ceiling.png`: the height grids.
- `import\room.json` (`vs.room-import` 3): the bytes the definition omits, for an exact MPD rebuild, and in
  `enemy_imports` each `enemy-imports.csv` row the room's placements were bound through, with the enemy it named.

**Room ids.** A room is `room.<slug>`, named after the English name the area maps (`SMALL\*.ARM`) give the zone
room slot that loads it (`Extract/RoomNaming.hpp`): `MAP009.MPD` is `room.entrance-to-darkness` in
`rooms\entrance-to-darkness\`, and `room.json`'s `display_name` holds the name. The slug keeps lowercase ASCII
letters and digits, drops apostrophes and turns every other run into one `-`, as item ids do. A room in several
slots takes the name of its first named slot in zone and slot order. Of 512 rooms, 359 have area titles.
For the rest the importer checks the placement and source size against reviewed scene, alternate layout,
encounter or navigation roles. The 89 identical empty placeholders keep distinct `room.empty-placeholder`
variants. They are not the two script-only rooms. Repeated roles take `-2`, `-3` in source order.
These names are not new in-game map titles. Zone tables, field locations and rooms agree, and
they stay stable when a `display_name` is edited. The area maps themselves are `areas\<slug>.json` documents
(`area.<slug>`, #201) that name each room by this id.

The id the disc file suggests (`room.map.map009`) stays in `manifest.json` as an alias output (`alias_of`, no files)
that nothing loads; `Content::RoomDirectoryOf` refuses it. Upgrading needs no hand edits: `tables` and `authoring`
rename the old ids in `zone-rooms.csv` (§6.9), `field-locations` renames them in `field-locations.csv` (§4.9), and the
room conversion removes the old `rooms\MAP*` directories with their files. Saves keep their zone and room slot;
event scripts name rooms and zones by id ([EVENTS](EVENTS.md)).

`VS.Extract world-authoring <datadir>` upgrades the earlier untitled room and zone registrations,
location identities, door and minimap targets, scene references and room-local audio in one batch.
It preserves edited labels, original zone numbers, slots, map completion and shared texture owners.
Old room/zone IDs remain direct aliases. Separate layers should use the canonical targets.

Room textures belong to the zone (§6.9, [ZONES](ZONES.md)). The room instance keeps material references
in source coordinates. `RoomTextures` resolves the projected full- or half-detail UVs against converted zone
images, translates them to local texels and binds the animated palette slice. Image copies change the
instance, not the authored image. Each image and palette a primitive uses also becomes an indexed preview PNG in
`textures\zone\<ZONE>\bound\<nn>-<clut>.png`, which the glTF references. Colour 0x0000 is transparent. A room no
zone holds (`unreferenced` in the manifest) has no textures. A room's manifest output depends on its zone file and
on every zone, background, item-name and action file (`SLUS_010.40`) its ids come from.

The converter writes nothing unless every room rebuilds its source byte for byte and reads back to the same
definition. It refuses a room without zone tables ("convert the zones first") and a zone template without its
`enemy-imports.csv` row ("run VS.Extract enemies first"). A run where every room and dependency
is unchanged writes nothing, so edits survive; any changed source or dependency reconverts every room and replaces
edits, as `--force` does. A bound `enemy-imports.csv` row is a dependency: when it names another enemy or is gone,
the next run converts the rooms again (or refuses, without the row). `enemies.csv` is none: `enemies` never changes
the enemy an import row names, so after renaming an enemy by hand, point its import row at the new id or edit the
rooms that place it.

The `vs.room` 11 `gameplay.sound_effects` array names [sound sequences](AUDIO_SEQUENCE_CONTROL.md)
in one-based sound order. An unforced `rooms` run upgrades named version 15 outputs in place.

The game requires `mpd-room` version 16 and loads each room it reads from `room.json` (`Content/ConvertedRooms.hpp`),
never the disc file or `import\room.json`, refusing a room that places an enemy the enemy catalog does not define, or
any enemy when the data has no enemy catalog;
the section loader installs the loaded definition as the current room's
instance (`Field/LoadedRoom.hpp`). The room events load the instance's triggers and scripts, one script image per
door entry with no offset table, and spawning reads the instance's typed placements. The save summary's artwork
reads the save point of the converted room its saved zone slot holds (`Content::ZoneSlotRoomId`), and save validation
checks a snapshot's location and room cache against that room's grid, area map scene and placement count.
The loader never encodes a room: `Content::ValidateRoom` holds the runtime's domains (ids, counts and indices
the game's tables accept), while `EncodeRoom`'s table and byte limits apply only to rebuilding an MPD, so a room
edited past them loads.
With [room prefetch](https://github.com/JEschete/VS-NativePort/issues/96),
the exit queues immutable reads against the retained store. Only the game
thread installs records at the ordinary load boundary. The room prepared
with a zone is usable once, for the matching destination extent; no records
are cached across transitions or session resets.
Room action-id snapshots compare and parse the same captured CSV contents, not file metadata;
new readers reject invalid edits while existing readers retain their immutable snapshot
([#595](https://github.com/JEschete/VS-NativePort/issues/595)).
`RoomRecordsReader::Capture` optionally pins the room JSON and collision PNG bytes;
its digest includes those bytes, effective reference domains and source registrations.
Later loads parse that same snapshot, not reopened files. This is input capture, not
room validation or a persistent encounter cache ([#562](https://github.com/JEschete/VS-NativePort/issues/562)).

§6.3.1 ([ROOMS_COLD_READ](ROOMS_COLD_READ.md#631-seeded-room-cold-read)) reads five seeded records of each family
and checks an authoring edit to each through the reader, the write-back, the room file and the room instance.

#### Image animation bindings

The room binds full and half-size image copies when its effects start
([#726](https://github.com/JEschete/VS-NativePort/issues/726)). A whole sheet may be absent
only when the other resolution is fully backed and no polygon can select the missing page,
including at low detail. This applies to the reduced bands in MAP102 and MAP136 and the
full-size cells in MAP146. The supplied resolution still advances and wraps. Partial copies
and missing sampled images stay on the checked path; no prior zone supplies texels.

#### Trigger conditions

Use `VS.Extract event-authoring <datadir>` on an existing converted root. It migrates
the old operand arrays to objects. `gameplay.triggers[].when` is ordered: each
condition must hold, applying `not` after evaluation. An unresolved actor in an
HP, tile, rectangle or retention test does not match even under negation.
For example, `{"condition":"flag-immediate","not":false,"operands":{"test":"equal","flag":40,"immediate":1}}`
checks flag 40 against 1. The JSON [schema](../../Native/Content/schemas/rooms/room-gameplay.schema.json)
lists the fields for each test. `RoomGameplayEvents.cpp` handles MPD packing;
`Event/RoomTriggers.cpp` evaluates the named values directly.

| Condition | Meaning |
|---|---|
| `player-tile`, `context-tile`, `actor-tile` | Match `tile_x`, `tile_z` against the player, interaction request or resolved actor. |
| `player-rectangle`, `actor-rectangle` | Start at that tile and include `width` by `height` tiles. The far edges are exclusive. |
| `flag-immediate`, `flag-pair` | Compare `flag` to `immediate` (0-255) or `other_flag`. Flag IDs range from 0 to 1023. |
| `actor-presence`, `actor-retention`, `actor-pair` | Test existence, retention after defeat, or the ordered request pair `actor`, `other_actor`. Use `{"slot":2}` for an instance and `{"model":65}` for a model lookup. |
| `disposition-count`, `actor-hp`, `inventory-count` | Count actors of an exact kind, read actor HP percent, or count the requested item. `store_flag: 0` tests for nonzero. Otherwise the signed result is stored before negation. |
| `player-state` | The player's trigger-blocking flags must be clear. Use an empty object. |
| `gimmick-position`, `gimmick-height` | Match the gimmick's tile, optional level and facing, or test/store the support height at a tile. Zero accepts any level/facing. A level is one minus world Y divided by 128; facing is one plus orientation divided by four. |

Keep door script indexes local to their room. External `run.event` targets name
a [scene](EVENTS.md#authoring). Do not copy an animation's actor slot into a model field.
