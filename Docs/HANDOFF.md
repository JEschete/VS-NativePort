# Current Handoff

## Current state

Source revision: `f0041064aada29367e021da22f184f5803c8893d` on `main`. The verified Map and Status milestones, exact checks and CI are recorded in [the #60 evidence comment](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7329947006). [#60](https://github.com/JEschete/VS-NativePort/issues/60) remains open.

The Map screen is dispatched through an owned screen and typed `Framework::Context`. Its instance owns chooser progress and rows, background loading, initial ARM-read state, the loader view, room-name records and its scene-buffer pointer. Owned loading, drawing, navigation, room text and release use that pointer. New owned allocations and transitions no longer mirror it into `VS::Battle::sceneBuffer`; legacy allocations still publish the alias, and a new screen can adopt an existing alias for compatibility. Pending reads are cancelled before their destinations are released. The owned draw frame uses `SceneMapView` for scene/paling, camera, menu-frame, controls and room geometry; owned center, snap, animation and room selection use its view state.

Break Arts, Options, Rename, MENU2 Battle Abilities/Unlock Notifications and MENUF Results have owned-screen conversions. Status owns its screen instance, step, terminal controller states, frame and view, and destroys the instance on MENU4 reload. Its owned equipment-list route now receives the same `Framework::Context`, frame and view, and routes common row/list operations through typed APIs. The context itself still uses shared `frameworkState` and the live framework host; many Status callbacks and detail operations still use compatibility wrappers and `CallOutScope`.

Ownership, behavior verification, C++ promotion and compatibility retirement remain separate gates. The handoff describes partial adoption, not completion of #60.

## Next

Continue routing Status detail-transition and equipment operations through the typed context, then retire `CallOutScope` only after every migrated caller has stopped using the compatibility path. Continue the remaining Map compatibility work and unconverted screen/framework ownership, including Inventory, Manual, Files, Score, Setup, Container and Loot.

## Open limits

- `VS::Battle::sceneBuffer` remains for legacy callers and existing-screen adoption; it is no longer mirrored for new owned scenes. Map's `legendOffset`, remaining `LiveMapMenu::Call` paths and other aliases are not retired.
- Status's `Framework::Context` still borrows shared framework state/workspace, and `CallOutScope`, module statics and the central overlay reset path remain.
- Other screen lifecycles and shared framework state still need migration and behavior verification.
- #60 requires explicit view-model/domain-command and entry/exit/reset contracts across its owner-directed scope, plus separate ownership, behavior, quality and retirement evidence. No single screen conversion closes it.
