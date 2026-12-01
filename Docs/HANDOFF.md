# Current Handoff

## Current state

Code revision: `f3de2444a842328e0fb123a6a87f9716e218c52e` on `main`; exact-head [Source Quality CI](https://github.com/JEschete/VS-NativePort/actions/runs/46648614290) passed.

[#60](https://github.com/JEschete/VS-NativePort/issues/60) remains open. The owner-directed scope is migrating the 17 menu screens beyond Break Arts. Break Arts and Options use owned screens and `ScreenOutcome`; Rename, Unlock Notifications, a Manual slice, Data, Game Over and Container Save have owned state/resources to varying degrees. Magic owns its terminal step, per-school spell state and nested teleport state. Its framework-owned path receives `Framework::Context` and uses typed framework operations for row/navigation, teleport, header, spell-cost and rank drawing without an outer `CallOutScope`; the mapped legacy entry remains. Rank text and icon rendering now request separate overlay and scene queues through `Framework::Host::Queue`, with cursor brightness from the typed table. The focused integration test verifies glyphs remain on the overlay chain and the rank arrow on the scene chain. Debug/Release `[magic-terminal-live]` pass 294 assertions in 11 cases; scoped local quality found 0 new findings; exact-head CI passed. Checkpoint evidence: [Magic typed-context milestone](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7309300167), [Magic teleport ownership](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7309143229), and earlier [ownership checkpoints](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7308623618).

Data owns its `DataMenuScreen`, `Files::State` and nested file-picker resources, but still depends on shared MCMAN text and GPU/save-summary resources. Game Over owns its picker and game-over resources; its nested load and framework callout remain compatibility paths. Unlock Notifications owns Break Art and Ability progress on its owned path, while the legacy MENU2 path and live callout remain. Manual still has shared presentation/cursor state.

Battle Abilities routes framework entry through an owned `AbilityScreenState` containing the screen phase/animation, Chain and Defense list phases, assignment animation, ability-row state, learned action arrays, and row-text storage. MENU2 generation changes reset those owned records. The owned path no longer mirrors row state or allocates row text through shared globals; cursor forcing uses an explicit framework option, and risk-cost text is stack scratch. Typed context calls still use the live framework host, while the mapped legacy entry retains global and heap-backed behavior. Complete lifecycle/parity and compatibility retirement remain outstanding. [Latest typed-context checkpoint](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7311556097).

Title now owns its file-screen state and picker resources for load/save/draw, with reset on run/session reset. This is adjacent to, but does not complete, the 17-screen migration. Container Save owns picker state/resources but still has a shared lifecycle byte and MCMAN/GPU dependencies.

The framework still shares menu rows, strings, cursors, action state, ordering tables, submenu bytes and background storage, with central overlay reset fan-out. Magic's owned path retains a live host adapter for frame resources and some gameplay inputs; the mapped legacy entry still uses the live frame-ordering and cursor-animation resources. Most `RunSubmenu` paths still use live wrappers; its result is still an `int`, and `ApplyScreenExit` still clears shared submenu state. Controller parity and compatibility retirement are not demonstrated.

Related checkpoints: [Options](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7303808131), [Rename](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7304033745), [Unlock and Manual](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7304832690), [Game Over and Data](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7305744663), [Data picker](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7307111179), [Unlock progress](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7307458830), [Container Save](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7307941771), [Title and Options](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7308623618), [Magic owned state](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7308968397), [Magic teleport](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7309143229).

## Next

Continue Battle Abilities by tracing remaining shared state and reset/exit paths, then verify shortcut, battle-return, MENU2 reload and teardown behavior before retiring its mapped compatibility path. Continue the owner-directed migration across the other menu screens; the latest checkpoints improve row/action/text ownership but do not complete the full-screen acceptance.

Do not close #60 until all 17 screens and the framework meet the owner-directed ownership, behavior, lifecycle, parity and compatibility-retirement criteria.

## Open limits

- Shared live MCMAN/GPU resources and framework-global state remain in migrated paths.
- #542: live inventory remains PS1-shaped `InventoryContents`; capacity/narrow-ID hazards and material/workshop limits remain open.
- #540: AI state, room AI storage and arena orbit remain in the game heap behind slot-indexed globals.
- #541: hit-resolution scratch and damage calculators still bind live action state and stats.
- #488: the overlay arena retains overlapping slot offsets (EC-05).
- Re-entered prologue captures after soft reset differ in animated sprite/background-effect pixels while the event VM timeline matches; presentation timing is outside the VM.
- Release Desktop builds intentionally omit frame traces and detailed logs.

Keep disc-derived captures, saves, data, dumps and BIOS files out of commits and issue attachments. Native code and Git history are the behavior reference. Post evidence once, on the relevant issue.
