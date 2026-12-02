# Current Handoff

## Current state

Source revision: `8b5ccb150eb2eec3dadf664dc32c752a7b57ca0d` on `main`. The verified Map and Status milestones, exact checks and CI are recorded in [the #60 evidence comment](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7329947006). [#60](https://github.com/JEschete/VS-NativePort/issues/60) remains open.

The Map screen is dispatched through an owned screen and typed `Framework::Context`. Its instance owns chooser progress and rows, background loading, initial ARM-read state, the loader view, room-name records and its scene-buffer pointer. Owned loading, drawing, navigation, room text and release use that pointer. New owned allocations and transitions no longer mirror it into `VS::Battle::sceneBuffer`; legacy allocations still publish the alias, and a new screen can adopt an existing alias for compatibility. Pending reads are cancelled before their destinations are released. The owned draw frame uses `SceneMapView` for scene/paling, camera, menu-frame, controls and room geometry; owned center, snap, animation and room selection use its view state.

Break Arts, Options, Rename, MENU2 Battle Abilities/Unlock Notifications and MENUF Results have owned-screen conversions. Status owns its screen instance, step, terminal controller states, frame and view, and destroys the instance on MENU4 reload. Its owned equipment-list route receives the same `Framework::Context`, frame and view; common row/list operations and item-row string-buffer/deactivation/creation use typed APIs. Equipment detail transitions and exit also use Context rows, title, flyout and sound operations.

Three defects on the owned Status path are fixed and closed: the blank screen ([#547](https://github.com/JEschete/VS-NativePort/issues/547)), the refused equipped weapon row ([#548](https://github.com/JEschete/VS-NativePort/issues/548)) and the list that closed as soon as it opened ([#549](https://github.com/JEschete/VS-NativePort/issues/549)).

The owned Status screen now runs on the framework State: it no longer opens a whole-run `CallOutScope`, and typed Context operations act on the State directly. Each call from a Status host into copied code goes through `HostBase::Invoke`, which opens a `Framework::LiveCallOut`: the State is stored to the legacy globals before the call and reloaded afterwards. Nested owned calls use `Nest` without a call-out. The hosts adopt `cursor_color` and `current_menu` from the State and publish them back before each call and on teardown, so the exit to the battle menu reaches the State. The `LiveContextSync` brackets are retired. Inventory still runs inside a whole-run `CallOutScope`.

Ownership, behavior verification, C++ promotion and compatibility retirement remain separate gates. The handoff describes partial adoption, not completion of #60.

## Next

- Route the remaining Status calls into copied code (limb controllers, actor switch and vitals, stat pages, DP/PP bars, cursor, item text, camera and field rendering) through typed Context APIs so `Invoke` call-outs disappear.
- Retire the Inventory whole-run `CallOutScope` the same way, then convert GameOver, Data, ContainerSave, Manual, Score, Setup, Container and Loot to Context and owned contracts.
- Continue per-screen workspace and rows ownership, the `ResetLoadedSubmenu` fan-out, module statics, and the remaining Map compatibility work.

## Open limits

- `VS::Battle::sceneBuffer` remains for legacy callers and existing-screen adoption; it is no longer mirrored for new owned scenes. Map's `legendOffset`, remaining `LiveMapMenu::Call` paths and other aliases are not retired.
- Status's `Framework::Context` still borrows shared framework state/workspace. Item-text tables, inventory data, equipment-stat operations, module statics and the central overlay reset path remain. Any new Status call into copied code must go through `Invoke` (or open a `LiveCallOut`) so the globals it reads match the State.
- `CallOutScope` remains for Inventory, GameOver, `ReleaseActorPreview`, `StoreEquippedStats`, `ResetMainMenuOverlay` and `UpdateMiscItemShortcut`.
- Other screen lifecycles and shared framework state still need migration and behavior verification.
- #60 requires explicit view-model/domain-command and entry/exit/reset contracts across its owner-directed scope, plus separate ownership, behavior, quality and retirement evidence. No single screen conversion closes it.