# Current Handoff

## Current state

Code revision: `145e0cf91fe64391ab0e5995def432d6e402a435` on `main`; exact-revision [Source Quality CI](https://github.com/JEschete/VS-NativePort/actions/runs/46667822440) passed.

[#60](https://github.com/JEschete/VS-NativePort/issues/60) remains open. The owner-directed scope is to migrate all 17 menu screens beyond Break Arts. The Status controller record now lives in a framework-owned `OwnedScreen<StatusTerminalState>` for the framework dispatch path. MENU4 reload resets that record in place, avoiding invalidation if reset is nested during a callback; normal completion, interface reset and session teardown destroy the owner. The mapped legacy entry still uses the module-owned compatibility state, and shared framework/menu state remains. See the [Status checkpoint evidence](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7314005484).

Map's lifecycle/resources and `MapMenuState` are framework-owned; pending scene reads are canceled before destination release, normal exit restores projection/UI without discarding the active scene, and reset/teardown paths drain the owner. Its navigation/view globals and mapped legacy entry remain. See the [Map checkpoint](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7313130575).

Inventory's framework-owned instance now holds `InventoryScreenState`, terminal sort/discard/navigation state and its phase. Nested controller calls use that same owner context; the mapped legacy updater retains module state and its phase-byte pointer. Shared presentation state remains. See the [Inventory checkpoint](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7314391927).

Break Arts and Options use owned screens and `ScreenOutcome`; Rename, Unlock Notifications, a Manual slice, Data, Game Over, Container Save, Title and Magic have owned state or resources to varying degrees. Data still depends on shared MCMAN text and GPU/save-summary resources. Game Over retains nested load and framework callout compatibility paths. Unlock Notifications retains its legacy MENU2 path and live callout. Manual retains shared presentation/cursor state.

Magic owns its terminal step, per-school spell state and nested teleport state. Its framework-owned path uses typed framework operations for row/navigation, teleport, header, spell-cost and rank drawing, while the mapped legacy entry remains.

Battle Abilities routes through an owned `AbilityScreenState` containing phase/animation, Chain and Defense list phases, assignment animation, row state, learned action arrays and row-text storage. MENU2 generation changes reset the owned records; cursor forcing is explicit and risk-cost text uses local scratch. The typed path still uses the live framework host, and the mapped legacy entry retains global and heap-backed behavior. Lifecycle/parity and compatibility retirement remain open. See the [typed-context checkpoint](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7311556097).

The framework still shares menu rows, strings, cursors, action state, ordering tables, submenu bytes and background storage, with central overlay reset fan-out. Most `RunSubmenu` paths remain live wrappers; its result is still an `int`, and `ApplyScreenExit` still clears shared submenu state. Controller parity and compatibility retirement are not demonstrated.

Earlier checkpoints: [Options](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7303808131), [Rename](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7304033745), [Unlock and Manual](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7304832690), [Game Over and Data](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7305744663), [Data picker](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7307111179), [Container Save](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7307941771), [Title and Options](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7308623618), [Magic owned state](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7308968397), and [Magic teleport](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7309143229).

## Next

Continue Status ownership by moving `TerminalFrame` and its persistent actor/selection/animation state into the screen owner while preserving the mapped legacy entry. Then work through the other partially owned screens and shared presentation state. Keep ownership, behavior, lifecycle, parity and compatibility retirement as separate gates.

Do not close #60 until all 17 screens and the framework meet the owner-directed acceptance criteria.

## Open limits

- Shared live MCMAN/GPU resources and framework-global state remain in migrated paths.
- #542: live inventory remains PS1-shaped `InventoryContents`; capacity/narrow-ID hazards and material/workshop limits remain open.
- #540: AI state, room AI storage and arena orbit remain in the game heap behind slot-indexed globals.
- #541: hit-resolution scratch and damage calculators still bind live action state and stats.
- #488: the overlay arena retains overlapping slot offsets (EC-05).
- Re-entered prologue captures after soft reset differ in animated sprite/background-effect pixels while the event VM timeline matches; presentation timing is outside the VM.
- Release Desktop builds intentionally omit frame traces and detailed logs.
- After local quality checks, remove every `build` child other than `Debug` and `Release`.

Keep disc-derived captures, saves, data, dumps and BIOS files out of commits and issue attachments. Native code and Git history are the behavior reference. Post evidence once, on the relevant issue.
