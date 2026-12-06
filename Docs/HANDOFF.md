# Current Handoff

## Current state

Source revision: `main` at the room camera yaws slice (`mpd-room` 8). Work in progress: [#198](https://github.com/JEschete/VS-NativePort/issues/198) (rooms, #217 step 29). Its evidence is in the #198 comments, one per slice.

- **Converted rooms.** `VS.Extract rooms` (also run by `extract`) converts all 512 `MAP\*.MPD` rooms into `rooms\<name>\`:
  - `room.json` and its navigation, gameplay and effect families;
  - glTF geometry bound to the zone texture pages;
  - an exact `import\room.json` for the bytes no family holds.

  Every room rebuilds its MPD byte for byte ([ROOMS.md §6.3](pipeline/ROOMS.md)). The content ledger records the round trips (VR-ROOM-MPD-CONVERSION).
- **Room ids by name (`5580fc351`).** A room's id is the first area-map name among its (zone, slot) placements, numbered when repeated (`room.wine-cellar-2`): 359 rooms are named, 153 that no area map names are `room.untitled-NNN`. The disc-file ids (`room.map.mapNNN`) stay only as manifest aliases. `mpd-room` 4, `znd-tables` 16 and `field-locations-csv` 2 move older data trees and upgrade authored `zone-rooms.csv` and field-location tables in place. Zones are now [ZONES.md §6.9](pipeline/ZONES.md).
- **Runtime.** The room read loads the room's converted records (`Content::ReadLiveConvertedRoom`), and the section loader installs a `Field::RoomInstance` (`Field/LoadedRoom.hpp`, `CurrentRoomInstance()`). No room file is encoded, decoded or held at runtime, and a room never reads the disc. A read that starts no extracted room, or whose room does not load, fails with the converter's message (`field: room read:`).
- **The MPD bridge is retired (slice 20b).** EC-04-T-MPD is retired in the EC register. F00572 and F00590 are retired by `Field::RoomInstance`. The MPD encoders keep only the container limits, and validation holds the runtime's domains (slice 20a). A room past the MPD tables, such as a 17th floor trigger, loads.
- **Consumers.** Every room consumer reads typed records: camera bounds, lighting, environment, tiled background, view occlusion, effects, sounds, chests and loot, floor and lock triggers, doors, platforms, collision and tile cells, AI navigation, geometry, the minimap, lifecycle, events, placements, the save summary artwork and snapshot validation.
- **Named loot and placements (`mpd-room` 5 and 6).** Room loot names its categories, damage, costs and difficulties as the zone tables do (`e1c20e61d`). An enemy placement names its `story_progress` spawn test (script flag 0x82), AI `decision`, the group it `follows_group`, its `wander` (`roam` or a centre and radius) and its `template_override`, which now reaches the actor's AI settings with its flag ([ROOMS.md §6.3](pipeline/ROOMS.md)). Override bits without their flag, which the game never reads, are import patches.
- **D26 names (`mpd-room` 7 and 8).** Every one of the 676 properties and `$defs` in the 11 room schemas has a description, and `RoomSchemaDescriptionTests` keeps them described. Placements and door entries give a tile `layer` and `drops_in`, enemies a `palette_set` and named `combat_pose`, objects `raised_tiles`; tile cells name the three AI detour and exposure bits, and the weather its `wind_elevation`. Placement bits the game never reads are import patches. Geometry groups list their `culled_camera_yaws` and view occlusion records their `camera_yaw`, both in degrees (`vs.room-geometry-gltf` 2).
- **Authored ids.** Traps name their action by id (`cade0aae6`). A floor trigger needs a `room_trigger` tile cell ([#564](https://github.com/JEschete/VS-NativePort/issues/564), closed). The lighting fallback's unread top byte is import provenance (`d377e1c39`, blocker B1). A room's `tiled_background` is a converted layout id (`10e398f5c`, [BACKGROUNDS.md](pipeline/BACKGROUNDS.md)).
- **Unsupplied texels (B2, B3).** MAP073's page 704 polygons sample whatever an earlier zone left there, and nothing in the game enters MAP073. Three image effects (MAP146, MAP102, MAP136) copy only texels their zone supplies no texture for and no room polygon samples (`86165792b`). Those three rooms are reached in normal play.
- **Edited rooms in play.** A glTF vertex move, 17 floor triggers, rejection diagnostics, re-entry and save/load are shown on #198.

## Next

1. **Cold read.** Five seeded records per room family, in the [FIELD_LOCATIONS.md §4.9.1](pipeline/FIELD_LOCATIONS.md) form, with each edit checked by schema, consumer and round trip.
2. **Close-out.** Walk each #198 criterion against its evidence; run the full Debug and Release suites and `regression.py record`/`check` (the new test names enter the baseline).

References into other domains keep those domains' current ids: enemies and zones (`enemy.map.zoneNNN.SS`, `zone.map.zoneNNN`) are [#199](https://github.com/JEschete/VS-NativePort/issues/199), area scenes [#201](https://github.com/JEschete/VS-NativePort/issues/201), events [#202](https://github.com/JEschete/VS-NativePort/issues/202), sample banks #253. Script flags stay numbers and saves keep (zone, slot).

After #198, follow #217's order. The other open steps before the final cross-system checkpoint are:
- 16-22: [#203](https://github.com/JEschete/VS-NativePort/issues/203), #204, #205, #206, #207, #200, #199;
- 27-30A: #202, #210, #201, #253;
- 32: [#216](https://github.com/JEschete/VS-NativePort/issues/216);
- 35-38: [#209](https://github.com/JEschete/VS-NativePort/issues/209), [#211](https://github.com/JEschete/VS-NativePort/issues/211), #213, #212.

Follow-ups, each with its own issue: [#556](https://github.com/JEschete/VS-NativePort/issues/556), [#557](https://github.com/JEschete/VS-NativePort/issues/557), [#558](https://github.com/JEschete/VS-NativePort/issues/558), [#559](https://github.com/JEschete/VS-NativePort/issues/559), [#552](https://github.com/JEschete/VS-NativePort/issues/552), [#554](https://github.com/JEschete/VS-NativePort/issues/554), [#562](https://github.com/JEschete/VS-NativePort/issues/562).

## Open limits

- Matched DuckStation states ([ASSET_PIPELINE.md §7.2](ASSET_PIPELINE.md)) are left to owner playtesting; the owner ruled them out as a #198 closing prerequisite.
- An unconverted room no longer loads from the disc: run `VS.Extract rooms` (or `extract`) after extraction. Data trees converted by an older build need `VS.Extract extract` (or `rooms`) again (`mpd-room` 8).
- The event VM still runs script bytecode; typed event scripts are [#202](https://github.com/JEschete/VS-NativePort/issues/202).
- A full-scope `--tidy` (any `gen_solution.py` change) reports 148 older findings: the zone, ZND, catalog and test files of [#559](https://github.com/JEschete/VS-NativePort/issues/559), and two baselined `LegacyGpuTests.cpp` function-size findings whose Catch2 numbers moved (`17a50b4b0`). Scoped `--tidy` also reports older findings in `ContentTests.cpp` and `EventScriptTests.cpp` when a header they include changes.
- The Debug suite takes about 28 minutes, 20 of them in `[extract]`; `regression.py` runs the two parts as separate processes. Run `[extract]` in Release.
- Persistent state is still the §6.8.2 global set. PS1 save import, old-schema migration and full-story/NG+ round trips remain EC-09 work.
- Deterministic replays and CombatLab comparisons need `--fixed-frame-ticks 7`.
