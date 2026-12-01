# Current Handoff

## Current state

Code revision: `f32971fab7ab0a43a85f05f4a2b6c84ae8b88ca4` ([Source Quality CI](https://github.com/JEschete/VS-NativePort/actions/runs/46607958612) green).

[#60](https://github.com/JEschete/VS-NativePort/issues/60) is open. The owner-directed scope is to migrate the 17 menu screens beyond Break Arts. Options, Rename, Unlock Notifications, a Manual slice and Game Over now have framework-owned instances. Game Over's lifecycle step, choice animation, settings backup, palette buffers, and GAMEOVER.BIN request/image are instance-owned; teardown cancels any pending read before releasing its request and image. Its live framework callout and the nested data-load menu remain shared compatibility paths. Manual still has shared presentation/cursor state. Twelve requested screens remain, and controller parity is not demonstrated. See the [Unlock and Manual checkpoint](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7304832690), [Rename checkpoint](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7305059340), and Game Over commit `f32971fab`.

Debug and Release `test-native.cmd <config> "[game-over]"` each pass (22 assertions, 1 case). `tools\port\test_encounter_fixups.py` passes (227 tests), changed-since-push `quality.py --since 2618ecaad` reports 0 findings, ledger gates report 0 violations, and `regression.py static` reports 0 regressions.

The exact-head CI for the Manual resource commit first found a stale source assertion and then a guard scanner that included test fixtures. Both were fixed in `dce2005fe`; its full encounter adaptation suite and exact-revision CI pass. Rename's Debug/Release focused tests, source checks and exact-head CI also pass.

## Next

Migrate the Data menu as the next screen. Trace its state and resource producers, nested load/save routes, reset and exit paths; preserve Game Over's load caller and Container Save's separate caller. Then continue through the remaining screens without claiming parity or compatibility retirement until separately demonstrated.

## Open limits

- Game Over still uses the framework callout and shared file-menu elements; the framework also shares menu rows, strings, cursors, action state, ordering tables, submenu state and background storage, with central overlay reset fan-out.
- [#542](https://github.com/JEschete/VS-NativePort/issues/542): the live inventory remains PS1-shaped `InventoryContents`; related capacity/narrow-ID hazards and material/workshop limits remain open.
- [#540](https://github.com/JEschete/VS-NativePort/issues/540): AI state, room AI storage and arena orbit remain in the game heap behind slot-indexed globals.
- [#541](https://github.com/JEschete/VS-NativePort/issues/541): hit-resolution scratch and damage calculators still bind live action state and stats.
- [#488](https://github.com/JEschete/VS-NativePort/issues/488): the overlay arena retains overlapping slot offsets (EC-05).
- Re-entered prologue captures after soft reset differ in animated sprite/background-effect pixels while the event VM timeline matches; presentation timing is outside the VM.
- Release Desktop builds intentionally omit frame traces and detailed logs.

Keep disc-derived captures, saves, data, dumps and BIOS files out of commits and issue attachments. The decomp submodule was removed; native code and its Git history are the behavior reference. Post evidence once, on the relevant issue.
