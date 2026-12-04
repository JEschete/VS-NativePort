# Current Handoff

## Current state

Source revision: `8c19cafe9` on `main`. Work in progress: [#198](https://github.com/JEschete/VS-NativePort/issues/198) (rooms, #217 step 29). Its evidence is in the #198 comments.

- **Converted rooms.** `VS.Extract rooms` (also run by `extract`) converts all 512 `MAP\*.MPD` rooms into `rooms\<MAP>\`:
  - `room.json` and its navigation, gameplay and effect families;
  - glTF geometry bound to the zone texture pages;
  - an exact `import\room.json` for the bytes no family holds.

  Every room rebuilds its MPD byte for byte ([ROOMS_AND_ZONES.md §6.3](pipeline/ROOMS_AND_ZONES.md)). The content ledger records the round trips (VR-ROOM-MPD-CONVERSION).
- **Runtime (Phase 0).** The field loads each room it enters from `room.json` (`Content::LoadConvertedRoom`) and keeps the definition as `Field::CurrentRoomDefinition()`. The section loader still parses the definition's canonical MPD encoding from `Content::RoomFileBytes`, the EC-04-T-MPD bridge in [EC_REGISTER_2.md](plan/EC_REGISTER_2.md).
- **Fixed on the way:**
  - [#560](https://github.com/JEschete/VS-NativePort/issues/560): a converted zone read stays in flight until it is released (`5581549af`).
  - [#561](https://github.com/JEschete/VS-NativePort/issues/561): `regression.py` runs the `[extract]` corpus tests as their own test process (`79946249b`).
- **Baseline.** `tools\test\regression_baseline.json` is re-recorded on the Phase 0 tree: Debug and Release 10,832 tests and 2 replays. Converted rooms finish loading 2 frames earlier than disc reads did.

## Next

#198's typed runtime gate (Phase 2), consumer map from the Phase 0 tree:

1. Field-owned typed room state, with owned copies of what the game changes: the deck cell door bit, the door records `Encounter` updates, the minimap flags and the container loot.
2. Move the consumers off the room block's bytes in three groups:
   - navigation: collision, tiles, camera bounds, AI, triggers, platforms;
   - geometry and effects: the renderer walks polygon bytes, and texture effects rewrite UVs;
   - gameplay: doors, environment, minimap, containers, sounds, placements, loot.

   About 250 production references in 29 files, and 442 in tests.
3. Delete `RoomFileBytes` and retire EC-04-T-MPD, the first EC-04 T-shim retirement.
4. Event scripts (triggers, entry and door scripts) stay bytecode until [#202](https://github.com/JEschete/VS-NativePort/issues/202) types them.
5. Production evidence: an edited room's geometry and gameplay in play, content past the MPD limits, lighting, and the D26 readability gate ([ASSET_PIPELINE.md §7.2](ASSET_PIPELINE.md)).

After #198, follow #217's order. The other open steps before the final cross-system checkpoint are:
- 16-22: [#203](https://github.com/JEschete/VS-NativePort/issues/203), #204, #205, #206, #207, #200, #199;
- 27-30A: #202, #210, #201, #253;
- 32: [#216](https://github.com/JEschete/VS-NativePort/issues/216);
- 35-38: [#209](https://github.com/JEschete/VS-NativePort/issues/209), [#211](https://github.com/JEschete/VS-NativePort/issues/211), #213, #212.

Follow-ups, each with its own issue: [#556](https://github.com/JEschete/VS-NativePort/issues/556), [#557](https://github.com/JEschete/VS-NativePort/issues/557), [#558](https://github.com/JEschete/VS-NativePort/issues/558), [#559](https://github.com/JEschete/VS-NativePort/issues/559), [#552](https://github.com/JEschete/VS-NativePort/issues/552), [#554](https://github.com/JEschete/VS-NativePort/issues/554).

## Open limits

- A room must still fit the MPD's sections to load, and no consumer reads the typed records yet.
- The runtime evidence is a New Game door route through four rooms to the first save room and the two CombatLab replays. No edited room has been shown in play.
- The Debug suite takes about 28 minutes, 20 of them in `[extract]`; `regression.py` runs the two parts as separate processes.
- Persistent state is still the §6.8.2 global set. PS1 save import, old-schema migration and full-story/NG+ round trips remain EC-09 work.
- Deterministic replays and CombatLab comparisons need `--fixed-frame-ticks 7`.