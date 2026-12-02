# Current Handoff

## Current state

Source revision: `414d29067` on `main`. The verified milestones, exact checks and CI for each are in the [#60 evidence comments](https://github.com/JEschete/VS-NativePort/issues/60). [#60](https://github.com/JEschete/VS-NativePort/issues/60) remains open.

All 18 MAINMENU.PRG submenus are dispatched through `TryRunOwnedSubmenu` as owned screens on the framework State. The framework's copied globals mirror is retired: `SessionState()` (`Menu/Framework/FrameworkLiveState.hpp`) is the only storage for menu control, submenu states, the main-menu presentation statics, restrictions, unlocks and loot. The list rows are `SessionItemRows()` (rows with their count) and the overlay read is `MenuOverlayRequest()`. `LiveCallOut`, `CallOutScope` and the Load/Store functions no longer exist.

- Map owns chooser progress, rows, background loading, the loader view, room-name records and its scene-buffer pointer.
- Status owns its screen instance, step, terminal controller states, frame and view, and destroys the instance when MENU4 reloads.
- Inventory, Manual, Score, Data, GameOver, ContainerSave, Loot, Container, Setup, Break Arts, Options, Rename, MENU2 Battle Abilities/Unlock Notifications and MENUF Results run as owned screens.
- Tests save and restore the session with `menu_session_tests` helpers (`Native/Tests/include/Menu/MenuSessionRestore.hpp`).

Ownership, behavior verification, C++ promotion and compatibility retirement remain separate gates. This handoff describes the state of the work, not completion of #60.

## Next

- Criterion 2: replace the central `ResetLoadedSubmenu` LBA switch and the `Boot::ResetMenu*Statics` fan-out with per-overlay reset contracts. Screen state must still persist across exits and reset only when its overlay reloads.
- Criterion 1: move module statics into owned instances and decide workspace ownership (rows, strings and text boxes are shared with the main menu by design).
- Replace the remaining Status `Invoke` and Inventory `Call` bodies with typed Context APIs.

## Open limits

- `VS::Battle::sceneBuffer` remains for legacy callers and existing-screen adoption. Map's `legendOffset`, remaining `LiveMapMenu::Call` paths and other aliases are not retired.
- The workspace the copied menus address directly (menu table, string buffer, row types, item lists, text boxes, inventory cursors, item names) remains shared storage.
- Live entries remain for registered IDs (F02636 `Inventory::UpdateLiveInventoryScreen`, F02682 `Status::LiveUpdateStatusTerminal`, F04149 `map::LiveUpdateScreen`).
- ContainerSave, Loot, Container and Setup have State unit tests but no replay: no route from the first save point is known to reach them. GameOver has neither a State-specific test nor a replay (it needs a legitimate death). Menu replays load the first save point instead of replaying the prologue (route in `.github\copilot-instructions.md`, Replay saves).
- #60 requires explicit view-model/domain-command and entry/exit/reset contracts across its owner-directed scope, plus separate ownership, behavior, quality and retirement evidence. No single screen conversion closes it.