# Current Handoff

## Current state

Source revision: `3f24af7525eae85ffc4c761ff579922c55a09099` on `main`. The verified Map and Status milestones, exact checks and CI are recorded in [the #60 evidence comment](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7329947006). [#60](https://github.com/JEschete/VS-NativePort/issues/60) remains open.

The Map screen is dispatched through an owned screen and typed `Framework::Context`. Its instance owns chooser progress and rows, background loading, initial ARM-read state, the loader view, room-name records and its scene-buffer pointer. Owned loading, drawing, navigation, room text and release use that pointer. New owned allocations and transitions no longer mirror it into `VS::Battle::sceneBuffer`; legacy allocations still publish the alias, and a new screen can adopt an existing alias for compatibility. Pending reads are cancelled before their destinations are released. The owned draw frame uses `SceneMapView` for scene/paling, camera, menu-frame, controls and room geometry; owned center, snap, animation and room selection use its view state.

Break Arts, Options, Rename, MENU2 Battle Abilities/Unlock Notifications and MENUF Results have owned-screen conversions. Status owns its screen instance, step, terminal controller states, frame and view, and destroys the instance on MENU4 reload. Its owned equipment-list route receives the same `Framework::Context`, frame and view; common row/list operations and item-row string-buffer/deactivation/creation use typed APIs. Equipment detail transitions and exit also use Context rows, title, flyout and sound operations.

Three defects on the owned Status path are fixed and closed. The screen opened blank ([#547](https://github.com/JEschete/VS-NativePort/issues/547)). The equipment list refused an equipped weapon row ([#548](https://github.com/JEschete/VS-NativePort/issues/548)). The list then closed as soon as it opened ([#549](https://github.com/JEschete/VS-NativePort/issues/549)). Status now draws from the main menu, the equipment list opens, and Down moves its cursor, with no `menu` refusals; Inventory also draws.

The owned screen keeps only its own frame fields (`BorrowFrame`), and the owned runners read their step from the framework State (`SubmenuStep`). Because Status still runs inside a whole-run `CallOutScope`, each typed Context operation in the Status, transition and item-row hosts is bracketed by `Framework::LiveContextSync` so its writes reach the legacy globals.

Ownership, behavior verification, C++ promotion and compatibility retirement remain separate gates. The handoff describes partial adoption, not completion of #60.

## Next

- Give the equipment-details path a Context host.
- Route Status limb controllers, actor switch and vitals, item text, camera and field rendering through the typed context.
- Then retire the Status whole-run `CallOutScope`. That also removes the need for the `LiveContextSync` brackets.
- Convert Inventory, GameOver, Data, ContainerSave, Manual, Score, Setup, Container and Loot to Context and owned contracts.
- Continue per-screen workspace and rows ownership, the `ResetLoadedSubmenu` fan-out, module statics, and the remaining Map compatibility work.

## Open limits

- `VS::Battle::sceneBuffer` remains for legacy callers and existing-screen adoption; it is no longer mirrored for new owned scenes. Map's `legendOffset`, remaining `LiveMapMenu::Call` paths and other aliases are not retired.
- Status's `Framework::Context` still borrows shared framework state/workspace. Item-text tables, inventory data, equipment-stat operations, `CallOutScope`, module statics and the central overlay reset path remain. Any new Context operation called inside the Status `CallOutScope` must use `LiveContextSync` (or the host's `OnContext`) until that scope is retired.
- Other screen lifecycles and shared framework state still need migration and behavior verification.
- #60 requires explicit view-model/domain-command and entry/exit/reset contracts across its owner-directed scope, plus separate ownership, behavior, quality and retirement evidence. No single screen conversion closes it.