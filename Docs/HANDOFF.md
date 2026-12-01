# Current Handoff

## Current state

Code revision: `40c1099b3b833da82b8cc25e7d844dc3a75b7d02` ([Source Quality CI](https://github.com/JEschete/VS-NativePort/actions/runs/46610811119) green).

[#60](https://github.com/JEschete/VS-NativePort/issues/60) is open. The owner-directed scope is to migrate the 17 menu screens beyond Break Arts. Options, Rename, Unlock Notifications, a Manual slice and Game Over have framework-owned instances. The Data menu's step and play-time text buffer now live in `Files::DataMenuScreen`; the step mirrors to the legacy submenu byte, and the instance is destroyed on exit, MENU7 reload and framework teardown. This is still a partial Data migration: legacy `Files::State`, shared file-menu presentation and the native nested save/load picker session remain shared. Game Over owns its lifecycle step, choice animation, settings backup, palette buffers and GAMEOVER.BIN request/image; teardown cancels pending reads before releasing resources. Its framework callout and nested data-load route remain compatibility paths. Manual still has shared presentation/cursor state. Twelve requested screens still need full migration; controller parity is not demonstrated. See the [Unlock and Manual checkpoint](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7304832690), [Rename checkpoint](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7305059340), and Game Over commit `f32971fab`.

Debug and Release `.\test-native.cmd <config> "[render][menu][data]"` each pass (36 assertions, 2 cases), and `[menu-files]` each pass (504 assertions, 64 cases). `tools\port\test_encounter_fixups.py` passes (227 tests), `quality.py --since 7121e56fe --tidy` reports 0 findings/0 new, ledger gates report 0 violations, and `regression.py static` reports 0 regressions. Game Over's focused Debug/Release tests each passed (22 assertions, 1 case); its source quality reported 0 findings.

The exact-head CI for the Manual resource commit first found a stale source assertion and then a guard scanner that included test fixtures. Both were fixed in `dce2005fe`; its full encounter adaptation suite and exact-revision CI pass. Rename's Debug/Release focused tests, source checks and exact-head CI also pass.

## Next

Continue the Data menu migration by tracing and owning its nested save/load picker state and resource lifetime, repeated open/back/cancel paths and reset behavior. Preserve Game Over's load caller and Container Save's separate save caller. Then move to the next requested screen; do not claim controller parity or compatibility retirement until separately demonstrated.

## Open limits

- Data, Game Over and other file screens still share file-menu presentation/state and legacy callout paths. The framework shares menu rows, strings, cursors, action state, ordering tables, submenu state and background storage, with central overlay reset fan-out.
- [#542](https://github.com/JEschete/VS-NativePort/issues/542): the live inventory remains PS1-shaped `InventoryContents`; related capacity/narrow-ID hazards and material/workshop limits remain open.
- [#540](https://github.com/JEschete/VS-NativePort/issues/540): AI state, room AI storage and arena orbit remain in the game heap behind slot-indexed globals.
- [#541](https://github.com/JEschete/VS-NativePort/issues/541): hit-resolution scratch and damage calculators still bind live action state and stats.
- [#488](https://github.com/JEschete/VS-NativePort/issues/488): the overlay arena retains overlapping slot offsets (EC-05).
- Re-entered prologue captures after soft reset differ in animated sprite/background-effect pixels while the event VM timeline matches; presentation timing is outside the VM.
- Release Desktop builds intentionally omit frame traces and detailed logs.

Keep disc-derived captures, saves, data, dumps and BIOS files out of commits and issue attachments. The decomp submodule was removed; native code and its Git history are the behavior reference. Post evidence once, on the relevant issue.
