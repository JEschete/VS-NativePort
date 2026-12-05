# Current Handoff

## Current state

Source revision: `1f1d6b820` on `main`. Work in progress: [#198](https://github.com/JEschete/VS-NativePort/issues/198) (rooms, #217 step 29). Its evidence is in the #198 comments, one per slice.

- **Converted rooms.** `VS.Extract rooms` (also run by `extract`) converts all 512 `MAP\*.MPD` rooms into `rooms\<MAP>\`:
  - `room.json` and its navigation, gameplay and effect families;
  - glTF geometry bound to the zone texture pages;
  - an exact `import\room.json` for the bytes no family holds.

  Every room rebuilds its MPD byte for byte ([ROOMS_AND_ZONES.md §6.3](pipeline/ROOMS_AND_ZONES.md)). The content ledger records the round trips (VR-ROOM-MPD-CONVERSION).
- **Runtime.** The field loads each room it enters from `room.json` (`Content::LoadConvertedRoom`) and installs a `Field::RoomInstance` (`Field/LoadedRoom.hpp`, `CurrentRoomInstance()`): the definition plus the state the game keeps on it (chests, floor and lock triggers, moving platforms, group states, collision heights, minimap visits, sound bank, weather area).
- **Consumers on typed records:** every room section consumer, slices 1-14: camera bounds, lighting, environment, tiled background, view occlusion, room effects, sounds, chests and loot, floor and lock triggers, doors, moving platforms, collision and tile cells, AI navigation, geometry and the minimap.

## The bridge left (EC-04-T-MPD)

`BeginConvertedRoomRead` still encodes the definition's canonical MPD (`Content::RoomFileBytes`) into a room block, and `LoadRoomFileContents` slices it:

| Part | Where | Uses |
| --- | --- | --- |
| section store and room lifecycle | `LoadRoomSections` copies the sections into a low-end block behind `VS::Field::roomData`, which also holds `is_loaded`, `is_displayed` and `room_index`; it fixes up section E and collision headers no reader uses | 29 production lines in 7 files, 48 test lines in 14 files |
| room events | `LoadRoomEvents` hands the cleared, script and door sections to `Event::LoadLiveRoomEventSections`; the trigger evaluator walks the trigger section's offset table | `RoomEventInput` and its users |
| enemy and object placements | `StorePlacements` copies the placement bytes into `zoneContext.room_enemies` (`MpdEnemySpawn`), which spawning, the room enemy cache, the encounter hook (`EncounterCatalog`) and snapshots read | 49 lines in 9 files |
| save summary artwork | `Save/NativeFilePresentation.cpp` reads the disc MPD's floor triggers | 1 file |

## Next

1. Slice 15: the room lifecycle on typed state; delete the section store and `roomData` (`Field/Room.hpp`'s record, the `ModulePointers` entry, the tests' save and restore).
2. Slice 16: room events from the typed triggers and scripts. The trigger evaluator reads `Content::RoomTrigger`; the VM's script byte format stays until [#202](https://github.com/JEschete/VS-NativePort/issues/202) types it, registered as its own bridge.
3. Slice 17: placements from `Content::RoomPlacement`, including the encounter catalog's.
4. The save summary artwork from the converted room, then delete `RoomFileBytes`, the disc-read path and the byte decoders, and retire EC-04-T-MPD.
5. Full Debug and Release suites and the replays (`regression.py check`).
6. Production evidence: an edited room's geometry and gameplay in play, content past the MPD limits, rejection diagnostics, re-entry and save/load, lighting at matched states, and the D26 readability gate ([ASSET_PIPELINE.md §7.2](ASSET_PIPELINE.md)).

After #198, follow #217's order. The other open steps before the final cross-system checkpoint are:
- 16-22: [#203](https://github.com/JEschete/VS-NativePort/issues/203), #204, #205, #206, #207, #200, #199;
- 27-30A: #202, #210, #201, #253;
- 32: [#216](https://github.com/JEschete/VS-NativePort/issues/216);
- 35-38: [#209](https://github.com/JEschete/VS-NativePort/issues/209), [#211](https://github.com/JEschete/VS-NativePort/issues/211), #213, #212.

Follow-ups, each with its own issue: [#556](https://github.com/JEschete/VS-NativePort/issues/556), [#557](https://github.com/JEschete/VS-NativePort/issues/557), [#558](https://github.com/JEschete/VS-NativePort/issues/558), [#559](https://github.com/JEschete/VS-NativePort/issues/559), [#552](https://github.com/JEschete/VS-NativePort/issues/552), [#554](https://github.com/JEschete/VS-NativePort/issues/554).

## Open limits

- A room must still fit the MPD's sections to load while the bridge remains.
- No edited room has been shown in play. The runtime evidence is the New Game door route, the first-save breakroom replays (save point, the door to MAP009, the minimap) and the two CombatLab replays.
- Scoped `--tidy` reports eight older findings in `LegacyGpuTests.cpp` and `ZoneConversionTests.cpp` whenever a header they include changes.
- The Debug suite takes about 28 minutes, 20 of them in `[extract]`; `regression.py` runs the two parts as separate processes. Run `[extract]` in Release.
- Persistent state is still the §6.8.2 global set. PS1 save import, old-schema migration and full-story/NG+ round trips remain EC-09 work.
- Deterministic replays and CombatLab comparisons need `--fixed-frame-ticks 7`.
