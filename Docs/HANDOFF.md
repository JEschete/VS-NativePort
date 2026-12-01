# Current Handoff

## Current state

Code revision: `8d82538eb75e2fbcdff97db9e9c7a7603c1f6982` (exact-head [Source Quality CI](https://github.com/JEschete/VS-NativePort/actions/runs/46620834415) green).

[#60](https://github.com/JEschete/VS-NativePort/issues/60) remains open. The owner-directed scope is migrating the 17 menu screens beyond Break Arts. Options, Rename, Unlock Notifications, a Manual slice, and Game Over have framework-owned instances. Unlock Notifications now owns its Break Art and Ability reward progress on the owned path; the legacy MENU2 entry retains separate compatibility state, and its UI still uses the shared live callout. Data's `DataMenuScreen`, `Files::State`, and nested `FileMenuLiveResources` now live in its framework-owned instance. The picker owns its session, files, summaries, preview cache, confirmed selection, native prompt layouts/text, and mutable card cursor/message/unsaved/progress/transfer state. Reset and overlay drawing receive the owned state; normal exit, MENU7 reload, and framework teardown release picker resources. Game Over owns its lifecycle step, choice animation, settings backup, palette buffers and GAMEOVER.BIN request/image, with pending reads cancelled before teardown.

Data remains partial: shared legacy MCMAN text and GPU/save-summary resources remain, and Game Over, Title and Container Save still use the default picker path. Game Over's nested load and framework callout remain compatibility paths. Manual still has shared presentation/cursor state. Twelve requested screens still need full migration, and controller parity is not demonstrated. See the [Unlock and Manual checkpoint](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7304832690), [Rename checkpoint](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7305059340), and Game Over commit `f32971fab`.

Validation: Debug and Release `[save-menu]` each pass (2,061 assertions, 42 cases); Debug and Release `[render][menu][data]` each pass (36 assertions, 2 cases). Debug and Release `[native-text]` each pass (230 assertions, 15 cases). Debug and Release `[menu][battle-abilities]` each pass (2,679 assertions, 31 cases); `[battle-abilities-live]` each pass (40 assertions, 4 cases). `tools\port\test_encounter_fixups.py` passes (227 tests); scoped quality/tidy and since-push quality each report 0 new findings. Exact-head CI is green. No controller replay or compatibility retirement is claimed.

## Next

Continue Data's remaining legacy presentation/resource dependencies and route other file screens away from the default picker. Then migrate the remaining requested menu screens with nested/back/cancel and reset coverage. Preserve Game Over's load caller and Container Save's separate caller; do not close #60 until all acceptance evidence is demonstrated.

## Open limits

- The framework still shares menu rows, strings, cursors, action state, ordering tables, submenu state and background storage, with central overlay reset fan-out.
- [#542](https://github.com/JEschete/VS-NativePort/issues/542): live inventory remains PS1-shaped `InventoryContents`; capacity/narrow-ID hazards and material/workshop limits remain open.
- [#540](https://github.com/JEschete/VS-NativePort/issues/540): AI state, room AI storage and arena orbit remain in the game heap behind slot-indexed globals.
- [#541](https://github.com/JEschete/VS-NativePort/issues/541): hit-resolution scratch and damage calculators still bind live action state and stats.
- [#488](https://github.com/JEschete/VS-NativePort/issues/488): the overlay arena retains overlapping slot offsets (EC-05).
- Re-entered prologue captures after soft reset differ in animated sprite/background-effect pixels while the event VM timeline matches; presentation timing is outside the VM.
- Release Desktop builds intentionally omit frame traces and detailed logs.

Keep disc-derived captures, saves, data, dumps and BIOS files out of commits and issue attachments. Native code and Git history are the behavior reference. Post evidence once, on the relevant issue.
