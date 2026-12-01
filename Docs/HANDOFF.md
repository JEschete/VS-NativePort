# Current Handoff

## Current state

Code revision: `8deda0d29` on `main`; exact-revision [Source Quality CI](https://github.com/JEschete/VS-NativePort/actions/runs/46747139281) passed. [#60](https://github.com/JEschete/VS-NativePort/issues/60) remains open.

Magic now runs per entry in a `Framework::OwnedScreen` through `RunContextScreen` on the caller's `Framework::Context`. Teleport results distinguish back/quit from a confirmed destination, and exits apply through `ApplyScreenExit`. Legacy Magic screen-state globals, MENU0 bindings and session reset fan-out were removed. The [Magic checkpoint](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7326144545) records the source commit, checks and remaining limits.

Break Arts, Options, Rename, MENU2 Battle Abilities/Unlock Notifications and MENUF Results also have committed owned-screen work. Their ownership, lifecycle, parity and compatibility-retirement gates are not interchangeable; the remaining issue scope is not complete.

## Next

Continue the remaining partially-owned screens: Map, Status, Inventory, Manual, Data, Game Over, Container Save, Score, Setup, Container and Loot. For each, trace the producer-to-consumer and reset/cleanup paths, then verify ownership and behavior separately in Debug and Release.

After screen adoption, retire the dead `RunSubmenu` cases, `CallOutScope`, shared framework state and the remaining `OverlayReset`/`SessionLive` fan-out. Recheck all #60 acceptance criteria and exact-revision CI before closing the issue.

## Open limits

- #60 still requires owned per-screen state, explicit view-model/domain/navigation contracts and demonstrated adoption across the full owner-directed scope.
- Shared rows, strings, cursors, actions, ordering, submenu state and background storage remain in the framework.
- No controller replay or visual capture was recorded for the Magic checkpoint; it does not claim complete parity.
- Compatibility bridges and reset fan-out remain until their consumers are migrated and their retirement gates are evidenced.
