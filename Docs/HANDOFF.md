# Current Handoff

## Current state

Source revision: `9c4c0b4cf` on `main`. The verified Map, Status, Inventory, Manual, Score, Data and ContainerSave milestones, exact checks and CI are recorded in the [#60 evidence comments](https://github.com/JEschete/VS-NativePort/issues/60). [#60](https://github.com/JEschete/VS-NativePort/issues/60) remains open.

The Map screen is dispatched through an owned screen and typed `Framework::Context`. Its instance owns chooser progress and rows, background loading, initial ARM-read state, the loader view, room-name records and its scene-buffer pointer. Owned loading, drawing, navigation, room text and release use that pointer. New owned allocations and transitions no longer mirror it into `VS::Battle::sceneBuffer`; legacy allocations still publish the alias, and a new screen can adopt an existing alias for compatibility. Pending reads are cancelled before their destinations are released.

Break Arts, Options, Rename, MENU2 Battle Abilities/Unlock Notifications and MENUF Results have owned-screen conversions. Status owns its screen instance, step, terminal controller states, frame and view, and destroys the instance on MENU4 reload; its equipment list and detail transitions use typed Context row, title, flyout and sound operations.

Status, Inventory, Manual, Score, Data, ContainerSave and GameOver now run on the framework State without a whole-run `CallOutScope`. Typed Context operations act on the State directly. Each call into copied code opens a `Framework::LiveCallOut`, which stores the State to the legacy globals before the call and reloads it afterwards (Status through `HostBase::Invoke`, Inventory through `LiveTerminalHost::Call`, Manual around help initialization, help pages and teardown, Score around progress, field rendering, HUD hiding and the Gazette run, Data and GameOver around the save and load pickers, menu resources, battle entry, title reset, field rendering and the intro snapshot, ContainerSave around the save pickers, menu resources and storage copies). The hosts route the fields they own through the State: Status adopts and publishes `cursor_color` and `current_menu`; Inventory reads and writes menu control, action selection and restrictions, and reads rows and the background fade step, from the State; Manual and Score read the fade step and write `current_menu` and `hide_menu` on the State; the Files host given a framework Context (Data, GameOver, container confirmation) uses typed row, cursor, label, information and fade operations and keeps `current_menu`, the save location and the fade step on the State; ContainerSave hands off to the container screen by writing `current_menu` and its return state on the State. Owned Manual help pages draw their content from the screen's own help text ([#550](https://github.com/JEschete/VS-NativePort/issues/550)). Nested hosts created inside a call-out keep global behaviour. The legacy Inventory entry is unchanged.

Ownership, behavior verification, C++ promotion and compatibility retirement remain separate gates. The handoff describes partial adoption, not completion of #60.

## Next

- Convert Container, Setup and Loot to the Context in the same way (State routing for mirrored fields, per-call `LiveCallOut`), then remove the `RunSubmenu` whole-run `CallOutScope` and its dead Inventory/Status/Map cases.
- Replace the remaining Status `Invoke` and Inventory `Call` bodies with typed Context APIs where the copied code only touches menu state.
- Continue per-screen workspace and rows ownership, the `ResetLoadedSubmenu` fan-out, module statics, and the remaining Map compatibility work.

## Open limits

- `VS::Battle::sceneBuffer` remains for legacy callers and existing-screen adoption. Map's `legendOffset`, remaining `LiveMapMenu::Call` paths and other aliases are not retired.
- Status, Inventory, Manual, Score, Data, ContainerSave and GameOver Contexts still borrow shared framework state/workspace. Inventory cursors, presentation statics, item names, text boxes and menu rows remain shared globals. Any new call from an owned host into copied code must open a `LiveCallOut` so the globals it reads match the State; a Live entry (`LiveCall`, including `Framework::LiveMenuRow`) must not run while the State is authoritative.
- `CallOutScope` remains around Container, Setup and Loot, and in the `LiveHost` information-box, `FinishOverlayLoad`, `ResetMainMenuOverlay`, `StoreEquippedStats`, `UpdateMiscItemShortcut`, `UpdateStatPanels`, `ResetBattleInterface` and actor-preview operations.
- GameOver has no State-specific test or replay (it needs a legitimate death), and ContainerSave has no replay (no container event is reachable from the first save point). Replays for the other milestones ran in Debug only. Menu replays can load the first save point instead of replaying the prologue (route in `.github\copilot-instructions.md`, Replay saves).
- #60 requires explicit view-model/domain-command and entry/exit/reset contracts across its owner-directed scope, plus separate ownership, behavior, quality and retirement evidence. No single screen conversion closes it.