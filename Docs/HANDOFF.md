# Current Handoff

## Current state

Code revision: `10ed634e8ff4e06ad52ae649669a3ae809fe5a3e` on `main`.

[#60](https://github.com/JEschete/VS-NativePort/issues/60) remains open. The owner-directed scope is migrating the 17 menu screens beyond Break Arts. Break Arts, Options, Rename, Unlock Notifications, a Manual slice, Data and Game Over have owned-screen state to varying degrees. Container Save now owns its file-menu state and picker resources; its lifecycle byte and shared MCMAN/GPU resources remain shared. See the [Container Save checkpoint](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7307941771).

Data owns its `DataMenuScreen`, `Files::State` and nested file-picker resources, but still depends on shared MCMAN text and GPU/save-summary resources. Game Over owns its picker and game-over resources; its nested load and framework callout remain compatibility paths. Unlock Notifications owns Break Art and Ability progress on its owned path, while the legacy MENU2 path and live callout remain. Manual still has shared presentation/cursor state.

Title still uses the default picker. The framework continues to share menu rows, strings, cursors, action state, ordering tables, submenu state and background storage, with central overlay reset fan-out. Other requested screens remain to migrate. Controller parity and compatibility retirement are not demonstrated.

Related checkpoints: [Options](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7303808131), [Rename](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7304033745), [Unlock and Manual](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7304832690), [Game Over and Data](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7305744663), [Data picker](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7307111179), [Unlock progress](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7307458830).

## Next

Move Title's default file-picker session and state into its owned screen resources, including exit/reset coverage. Then continue the remaining menu migrations with nested, back/cancel, reload and teardown coverage. Preserve compatibility callers that are not yet migrated. Do not close #60 until the full owner-directed scope and its behavior, ownership and retirement evidence are demonstrated.

## Open limits

- Shared live MCMAN/GPU resources and framework-global state remain in migrated paths.
- #542: live inventory remains PS1-shaped `InventoryContents`; capacity/narrow-ID hazards and material/workshop limits remain open.
- #540: AI state, room AI storage and arena orbit remain in the game heap behind slot-indexed globals.
- #541: hit-resolution scratch and damage calculators still bind live action state and stats.
- #488: the overlay arena retains overlapping slot offsets (EC-05).
- Re-entered prologue captures after soft reset differ in animated sprite/background-effect pixels while the event VM timeline matches; presentation timing is outside the VM.
- Release Desktop builds intentionally omit frame traces and detailed logs.

Keep disc-derived captures, saves, data, dumps and BIOS files out of commits and issue attachments. Native code and Git history are the behavior reference. Post evidence once, on the relevant issue.
