# Current Handoff

## Current state

Source revision: `main` at `6cfdcf0dd` (`mpd-room` 9, `vs.room-geometry-gltf` 2). [#198](https://github.com/JEschete/VS-NativePort/issues/198) (rooms, #217 step 29) is closed. Its criteria map to their evidence in the close-out comment there, and each slice has its own comment. Since then, [#565](https://github.com/JEschete/VS-NativePort/issues/565) is fixed and closed: the container screen deadlocked on first entry, as found in the owner's Debug playthrough.

- **Converted rooms.** `VS.Extract rooms` (also run by `extract`) converts all 512 `MAP\*.MPD` rooms into `rooms\<name>\`: `room.json` and its navigation, gameplay and effect families, glTF geometry bound to the zone texture pages, and an exact `import\room.json` for the bytes no family holds. Every room rebuilds its MPD byte for byte ([ROOMS.md §6.3](pipeline/ROOMS.md)); the content ledger records the round trips (VR-ROOM-MPD-CONVERSION). A second run leaves every room unchanged, a changed zone converts its rooms again, and a missing dependency fails the run without publishing.
- **Room ids.** A room's id is the first area-map name among its (zone, slot) placements, numbered when repeated (`room.wine-cellar-2`); rooms no area map names are `room.untitled-NNN`. The disc-file ids (`room.map.mapNNN`) stay only as manifest aliases.
- **Runtime.** The room read loads the converted records (`Content::ReadLiveConvertedRoom`) and installs a `Field::RoomInstance` (`Field/LoadedRoom.hpp`). No room file is encoded, decoded or held at runtime, and a room never reads the disc. The MPD bridge EC-04-T-MPD is retired; a room past the MPD tables (17 triggers in the tests, 18 floor triggers in MAP027's edit in play) loads.
- **Names (D26).** Loot, placements, AI, trap actions, background layouts, camera yaws and gimmicks are named fields; all 11 room schemas are described (`RoomSchemaDescriptionTests`). Bits the game never reads, and the lighting fallback's top byte, are import provenance. The cold read ([ROOMS_COLD_READ.md](pipeline/ROOMS_COLD_READ.md)) edits five seeded records per family through schema, consumer and round trip.
- **Unsupplied texels.** MAP073's page 704 polygons sample whatever an earlier zone left; nothing in the game enters MAP073. Three image effects (MAP146, MAP102, MAP136) copy only texels no zone texture supplies and no room polygon samples; those rooms are reached in normal play.
- **Content ledger.** An alias that shares its targets' source file lists their files once.

## Next

Follow #217's order and #4's priorities. The next world step is [#201](https://github.com/JEschete/VS-NativePort/issues/201) (area maps, step 30); the other open steps before the final cross-system checkpoint are:
- 16-22: [#203](https://github.com/JEschete/VS-NativePort/issues/203), #204, #205, #206, #207, #200, [#199](https://github.com/JEschete/VS-NativePort/issues/199);
- 27-30A: [#202](https://github.com/JEschete/VS-NativePort/issues/202), [#210](https://github.com/JEschete/VS-NativePort/issues/210), #201, #253;
- 32: [#216](https://github.com/JEschete/VS-NativePort/issues/216);
- 35-38: [#209](https://github.com/JEschete/VS-NativePort/issues/209), [#211](https://github.com/JEschete/VS-NativePort/issues/211), #213, #212.

Rooms reference other domains by those domains' current ids: enemies and zones (`enemy.map.zoneNNN.SS`, `zone.map.zoneNNN`) are #199, area scenes #201, events #202, sample banks #253, background layouts #210. Script flags stay numbers and saves keep (zone, slot).

Follow-ups, each with its own issue: [#556](https://github.com/JEschete/VS-NativePort/issues/556), [#557](https://github.com/JEschete/VS-NativePort/issues/557), [#558](https://github.com/JEschete/VS-NativePort/issues/558), [#559](https://github.com/JEschete/VS-NativePort/issues/559), [#552](https://github.com/JEschete/VS-NativePort/issues/552), [#554](https://github.com/JEschete/VS-NativePort/issues/554), [#562](https://github.com/JEschete/VS-NativePort/issues/562) (CombatLab's Debug encounter catalog stage since typed room records), and [#566](https://github.com/JEschete/VS-NativePort/issues/566) (the MAP172 weapon attach-bone lookup fails and its draw refusal floods the log).

## Open limits

- Matched DuckStation states and the lighting trace ([ASSET_PIPELINE.md §7.2](ASSET_PIPELINE.md)) rest on owner playtesting; the owner ruled them out as a #198 closing prerequisite.
- An unconverted room does not load from the disc: run `VS.Extract rooms` (or `extract`) after extraction. Data trees converted by an older build need `VS.Extract extract` (or `rooms`) again.
- Room scripts and the event VM still run bytecode; typed event scripts are [#202](https://github.com/JEschete/VS-NativePort/issues/202).
- A full-scope `--tidy` (any `gen_solution.py` change) reports 148 older findings: the zone, ZND, catalog and test files of [#559](https://github.com/JEschete/VS-NativePort/issues/559), and two baselined `LegacyGpuTests.cpp` function-size findings whose Catch2 numbers moved. Scoped `--tidy` also reports older findings in `ContentTests.cpp` and `EventScriptTests.cpp` when a header they include changes.
- The Debug suite takes about 28 minutes, 20 of them in `[extract]`; `regression.py` runs the two parts as separate processes. Run `[extract]` in Release.
- Persistent state is still the §6.8.2 global set. PS1 save import, old-schema migration and full-story/NG+ round trips remain EC-09 work.
- Deterministic replays and CombatLab comparisons need `--fixed-frame-ticks 7`.