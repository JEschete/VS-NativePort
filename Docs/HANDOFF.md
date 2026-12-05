# Current Handoff

## Current state

Source revision: `89235142d` on `main`. Work in progress: [#198](https://github.com/JEschete/VS-NativePort/issues/198) (rooms, #217 step 29). Its evidence is in the #198 comments.

- **Converted rooms.** `VS.Extract rooms` (also run by `extract`) converts all 512 `MAP\*.MPD` rooms into `rooms\<MAP>\`:
  - `room.json` and its navigation, gameplay and effect families;
  - glTF geometry bound to the zone texture pages;
  - an exact `import\room.json` for the bytes no family holds.

  Every room rebuilds its MPD byte for byte ([ROOMS_AND_ZONES.md §6.3](pipeline/ROOMS_AND_ZONES.md)). The content ledger records the round trips (VR-ROOM-MPD-CONVERSION).
- **Runtime.** The field loads each room it enters from `room.json` (`Content::LoadConvertedRoom`) and installs a `Field::RoomInstance` (`Field/LoadedRoom.hpp`, `CurrentRoomInstance()`). The instance holds the definition plus the state the game keeps on it:
  - `chests`, built from the typed containers, with their loot;
  - `floor_triggers`, the typed floor trigger records with their activation and marker fade;
  - the room sound bank and the weather area.

  Room changes invalidate interaction targets by generation (`InvalidateLiveInteractionTargets`), not by address.
- **Consumers already on typed records:** camera bounds and lighting, environment, tiled background, view occlusion, room effects, sound bank, chests and their loot, floor triggers (trap and save point queries, trigger activation, trap disabling, markers, AI trap marks).
- **The bridge.** The section loader still parses the definition's canonical MPD encoding from `Content::RoomFileBytes`, the EC-04-T-MPD bridge in [EC_REGISTER_2.md](plan/EC_REGISTER_2.md). There are 156 production `roomData.` uses left in 25 files, and 245 in tests.

## Next

Move one section per commit. Each slice: typed instance state where the game writes it, the consumers and their tests, the ledgers, a replay. Remaining production uses per section (field plus its `header.*_length`):

| Section | Uses | Notes |
| --- | --- | --- |
| lock triggers | 12 | locked doors and their item/magic states |
| doors | 17 | `Encounter` updates the door records, so they become instance state |
| moving platforms | 26 | |
| collision map, tile cells | 32 | the deck cell door bit is written, so it becomes instance state |
| AI navigation | 9 | |
| geometry | 14 | the renderer walks polygon bytes; texture effects rewrite UVs |
| minimap scene | 25 | the minimap flags are written |
| header, `is_loaded`, `is_displayed`, `room_index` | 21 | room lifecycle |

Then:

1. Move the save-summary artwork (`Save/NativeFilePresentation.cpp`), which reads the disc MPD's floor triggers, to the converted room.
2. Delete `RoomFileBytes`, the section pointers, `Field/Room.hpp`, the byte decoders and the disc-read path, then retire EC-04-T-MPD.
3. Clear the clang-tidy debt in the #198 Content and test files (`quality.py --files <file> --tidy`).
4. Run the full Debug and Release suites and the replays (`regression.py check`).
5. Production evidence: an edited room's geometry and gameplay in play, content past the MPD limits, rejection diagnostics, re-entry and save/load, lighting at matched states, and the D26 readability gate ([ASSET_PIPELINE.md §7.2](ASSET_PIPELINE.md)).

Event scripts (triggers, entry and door scripts) stay bytecode until [#202](https://github.com/JEschete/VS-NativePort/issues/202) types them.

After #198, follow #217's order. The other open steps before the final cross-system checkpoint are:
- 16-22: [#203](https://github.com/JEschete/VS-NativePort/issues/203), #204, #205, #206, #207, #200, #199;
- 27-30A: #202, #210, #201, #253;
- 32: [#216](https://github.com/JEschete/VS-NativePort/issues/216);
- 35-38: [#209](https://github.com/JEschete/VS-NativePort/issues/209), [#211](https://github.com/JEschete/VS-NativePort/issues/211), #213, #212.

Follow-ups, each with its own issue: [#556](https://github.com/JEschete/VS-NativePort/issues/556), [#557](https://github.com/JEschete/VS-NativePort/issues/557), [#558](https://github.com/JEschete/VS-NativePort/issues/558), [#559](https://github.com/JEschete/VS-NativePort/issues/559), [#552](https://github.com/JEschete/VS-NativePort/issues/552), [#554](https://github.com/JEschete/VS-NativePort/issues/554).

## Open limits

- A room must still fit the MPD's sections to load while the bridge remains.
- No edited room has been shown in play. The runtime evidence is the New Game door route to the first save room, the first-save breakroom replay (save point, marker, saving) and the two CombatLab replays.
- The Debug suite takes about 28 minutes, 20 of them in `[extract]`; `regression.py` runs the two parts as separate processes. Run `[extract]` in Release.
- Persistent state is still the §6.8.2 global set. PS1 save import, old-schema migration and full-story/NG+ round trips remain EC-09 work.
- Deterministic replays and CombatLab comparisons need `--fixed-frame-ticks 7`.
