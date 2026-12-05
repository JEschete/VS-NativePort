# Current Handoff

## Current state

Source revision: `08103d329` on `main`. Work in progress: [#198](https://github.com/JEschete/VS-NativePort/issues/198) (rooms, #217 step 29). Its evidence is in the #198 comments, one per slice.

- **Converted rooms.** `VS.Extract rooms` (also run by `extract`) converts all 512 `MAP\*.MPD` rooms into `rooms\<MAP>\`:
  - `room.json` and its navigation, gameplay and effect families;
  - glTF geometry bound to the zone texture pages;
  - an exact `import\room.json` for the bytes no family holds.

  Every room rebuilds its MPD byte for byte ([ROOMS_AND_ZONES.md §6.3](pipeline/ROOMS_AND_ZONES.md)). The content ledger records the round trips (VR-ROOM-MPD-CONVERSION).
- **Runtime.** The field loads each room it enters from `room.json` (`Content::LoadConvertedRoom`) and installs a `Field::RoomInstance` (`Field/LoadedRoom.hpp`, `CurrentRoomInstance()`). The instance holds the definition plus the state the game keeps on it: lifecycle, chests, floor and lock triggers, moving platforms, group states, collision heights, minimap visits, placement hidden flags, sound bank and weather area. A room is loaded while it has an instance.
- **Consumers on typed records:** every room section consumer reads typed records (slices 1-17): camera bounds, lighting, environment, tiled background, view occlusion, room effects, sounds, chests and loot, floor and lock triggers, doors, moving platforms, collision and tile cells, AI navigation, geometry, the minimap, the room lifecycle, the room events and the enemy and object placements.
- **Save summary artwork (slice 18).** `Save/NativeFilePresentation.cpp` finds the saved zone slot's converted room (`Content::ZoneSlotRoomId`) and reads its typed save point through `Content::RoomRecordsReader`. The first summary in a process loads the converted zone tables (Release about 42 ms, Debug about 0.77 s on the title Continue screen); the zone load that follows reuses them. Each later summary costs about 2.5 ms in Release.
- **Snapshot validation (slice 19).** `Save/RuntimeSnapshot.cpp` checks a snapshot's location and room cache against the converted room its zone slot holds: the typed collision grid size, `area_map_scene` and placement count, read once per room per validation. In Release a check costs about 1.7 ms once the zone tables are loaded; Debug about 41 ms.
- **Encounter catalog.** The encounter catalog (CombatLab, door and scene inventories) reads the converted room records too. Release reads zones on worker threads. Debug reads them in order, and its catalog stage takes about 12 s ([#562](https://github.com/JEschete/VS-NativePort/issues/562)).

## The bridge left (EC-04-T-MPD)

Gameplay no longer reads MPD bytes from the room block. What remains:

| Part | Where | Effect |
| --- | --- | --- |
| encode and check | `BeginConvertedRoomRead` encodes the definition's canonical MPD (`Content::RoomFileBytes`) into the room block; `LoadRoomFileContents` checks it with `DecodeRoomFile` and frees it | a room the encoding cannot hold does not load |
| disc fallback | `BeginLiveRead` reads the disc MPD when `LiveConvertedRoomId` finds no conversion | unconverted data still loads from the disc |
| test-only byte helpers | `ResolveCollisionCellCount`, `RoomAuxiliaryData`, `RoomSupplementalRecord`, `Field/Mpd.hpp`'s spawn records | used only by tests and corpus checks |

## Next

1. **Retire EC-04-T-MPD:**
   - delete the encode and check, `DecodeRoomFile` and the test-only byte helpers;
   - decide the disc fallback against the plan's asset decisions (D25, [ASSET_PIPELINE.md](ASSET_PIPELINE.md)).

   This lifts the encoding's sixteen-door-script limit. Before editing, copy the Release exes to `build\s20_before_exe` for the before/after comparison.
2. Run the full Debug and Release suites and the replays (`regression.py check`).
3. Collect the production evidence:
   - an edited room's geometry and gameplay in play;
   - content past the MPD limits;
   - rejection diagnostics;
   - re-entry and save/load;
   - lighting at matched states;
   - the D26 readability gate ([ASSET_PIPELINE.md §7.2](ASSET_PIPELINE.md)).
4. Resolve, or split into their own issues, the items the #198 comments leave open: the lighting code byte, the MAP073 capture, non-zone image effects, AI flags 0x100/0x200 and typed event scripts ([#202](https://github.com/JEschete/VS-NativePort/issues/202)).

After #198, follow #217's order. The other open steps before the final cross-system checkpoint are:
- 16-22: [#203](https://github.com/JEschete/VS-NativePort/issues/203), #204, #205, #206, #207, #200, #199;
- 27-30A: #202, #210, #201, #253;
- 32: [#216](https://github.com/JEschete/VS-NativePort/issues/216);
- 35-38: [#209](https://github.com/JEschete/VS-NativePort/issues/209), [#211](https://github.com/JEschete/VS-NativePort/issues/211), #213, #212.

Follow-ups, each with its own issue: [#556](https://github.com/JEschete/VS-NativePort/issues/556), [#557](https://github.com/JEschete/VS-NativePort/issues/557), [#558](https://github.com/JEschete/VS-NativePort/issues/558), [#559](https://github.com/JEschete/VS-NativePort/issues/559), [#552](https://github.com/JEschete/VS-NativePort/issues/552), [#554](https://github.com/JEschete/VS-NativePort/issues/554), [#562](https://github.com/JEschete/VS-NativePort/issues/562).

## Open limits

- While the bridge remains, a room must still fit the MPD's sections to load. For example, its encoding refuses more than sixteen door scripts, although the event lease and the placements have no such limit.
- The event VM still runs script bytecode; typed event scripts are [#202](https://github.com/JEschete/VS-NativePort/issues/202).
- No edited room has been shown in play. The runtime evidence so far:
  - the New Game door route;
  - the first-save breakroom replays (save point, the door to MAP009, the minimap);
  - the two CombatLab replays;
  - the CombatLab door-script run in MAP039;
  - the five CombatLab placement runs.
- Scoped `--tidy` reports older findings in `LegacyGpuTests.cpp`, `ZoneConversionTests.cpp`, `ContentTests.cpp` and `EventScriptTests.cpp` whenever a header they include changes.
- The Debug suite takes about 28 minutes, 20 of them in `[extract]`; `regression.py` runs the two parts as separate processes. Run `[extract]` in Release.
- Persistent state is still the §6.8.2 global set. PS1 save import, old-schema migration and full-story/NG+ round trips remain EC-09 work.
- Deterministic replays and CombatLab comparisons need `--fixed-frame-ticks 7`.