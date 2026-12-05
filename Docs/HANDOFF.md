# Current Handoff

## Current state

Source revision: `d377e1c39` on `main`. Work in progress: [#198](https://github.com/JEschete/VS-NativePort/issues/198) (rooms, #217 step 29). Its evidence is in the #198 comments, one per slice.

- **Converted rooms.** `VS.Extract rooms` (also run by `extract`) converts all 512 `MAP\*.MPD` rooms into `rooms\<MAP>\`:
  - `room.json` and its navigation, gameplay and effect families;
  - glTF geometry bound to the zone texture pages;
  - an exact `import\room.json` for the bytes no family holds.

  Every room rebuilds its MPD byte for byte ([ROOMS_AND_ZONES.md §6.3](pipeline/ROOMS_AND_ZONES.md)). The content ledger records the round trips (VR-ROOM-MPD-CONVERSION).
- **Runtime.** The room read loads the room's converted records (`Content::ReadLiveConvertedRoom`), and the section loader installs a `Field::RoomInstance` (`Field/LoadedRoom.hpp`, `CurrentRoomInstance()`). No room file is encoded, decoded or held at runtime, and a room never reads the disc. A read that starts no extracted room, or whose room does not load, fails with the converter's message (`field: room read:`).
- **The MPD bridge is retired (slice 20b).** EC-04-T-MPD is retired in the EC register. F00572 and F00590 are retired by `Field::RoomInstance`. The MPD encoders keep only the container limits, and validation holds the runtime's domains (slice 20a). A room past the MPD tables, such as a 17th floor trigger, loads.
- **Consumers.** Every room consumer reads typed records: camera bounds, lighting, environment, tiled background, view occlusion, effects, sounds, chests and loot, floor and lock triggers, doors, platforms, collision and tile cells, AI navigation, geometry, the minimap, lifecycle, events, placements, the save summary artwork and snapshot validation.
- **Trap AI marks.** `RoomTrapAiMark` flag_100 and flag_200 are read by ground navigation through `Battle::Ai::kTerrainRejectMasks`.
- **Authored ids.** Traps name their action by id (`cade0aae6`). A floor trigger needs a `room_trigger` tile cell ([#564](https://github.com/JEschete/VS-NativePort/issues/564), closed). The lighting fallback's unread top byte is import provenance (`d377e1c39`, blocker B1): room schema 3, room import schema 2, `mpd-room` 3.
- **Edited rooms in play.** A glTF vertex move, 17 floor triggers, rejection diagnostics, re-entry and save/load are shown on #198.

## Next

1. **DuckStation evidence** ([ASSET_PIPELINE.md §7.2](ASSET_PIPELINE.md)): matched states and a lighting trace against the native run.
2. **Open #198 items:**
   - B2: MAP073's texture page x=704, which needs a reference capture;
   - B3: image effects that copy texture data no zone TIM supplies (MAP146, MAP102, MAP136).
3. **D26 audit and cold read.** Semantic room ids depend on the ARM room names ([#201](https://github.com/JEschete/VS-NativePort/issues/201)) and the stable id migration ([#199](https://github.com/JEschete/VS-NativePort/issues/199)). Events stay bytecode until [#202](https://github.com/JEschete/VS-NativePort/issues/202). The flag and audio catalogs and [#210](https://github.com/JEschete/VS-NativePort/issues/210) are the other cross-issue handoffs.
4. Full Debug and Release suites and `regression.py check` before closing.

After #198, follow #217's order. The other open steps before the final cross-system checkpoint are:
- 16-22: [#203](https://github.com/JEschete/VS-NativePort/issues/203), #204, #205, #206, #207, #200, #199;
- 27-30A: #202, #210, #201, #253;
- 32: [#216](https://github.com/JEschete/VS-NativePort/issues/216);
- 35-38: [#209](https://github.com/JEschete/VS-NativePort/issues/209), [#211](https://github.com/JEschete/VS-NativePort/issues/211), #213, #212.

Follow-ups, each with its own issue: [#556](https://github.com/JEschete/VS-NativePort/issues/556), [#557](https://github.com/JEschete/VS-NativePort/issues/557), [#558](https://github.com/JEschete/VS-NativePort/issues/558), [#559](https://github.com/JEschete/VS-NativePort/issues/559), [#552](https://github.com/JEschete/VS-NativePort/issues/552), [#554](https://github.com/JEschete/VS-NativePort/issues/554), [#562](https://github.com/JEschete/VS-NativePort/issues/562).

## Open limits

- An unconverted room no longer loads from the disc: run `VS.Extract rooms` (or `extract`) after extraction.
- The event VM still runs script bytecode; typed event scripts are [#202](https://github.com/JEschete/VS-NativePort/issues/202).
- Data trees converted before `d377e1c39` need `VS.Extract rooms` again (`mpd-room` 3).
- Scoped `--tidy` reports older findings in `LegacyGpuTests.cpp`, `ZoneConversionTests.cpp`, `ContentTests.cpp` and `EventScriptTests.cpp` whenever a header they include changes.
- The Debug suite takes about 28 minutes, 20 of them in `[extract]`; `regression.py` runs the two parts as separate processes. Run `[extract]` in Release.
- Persistent state is still the §6.8.2 global set. PS1 save import, old-schema migration and full-story/NG+ round trips remain EC-09 work.
- Deterministic replays and CombatLab comparisons need `--fixed-frame-ticks 7`.
