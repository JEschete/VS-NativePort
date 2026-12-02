# Current Handoff

## Current state

Source revision: `35850a676` on `main` (CI run 46829273092 succeeded). The verified milestones, exact checks and CI for each are in the [#60 evidence comments](https://github.com/JEschete/VS-NativePort/issues/60). [#60](https://github.com/JEschete/VS-NativePort/issues/60) remains open.

All 18 MAINMENU.PRG submenus are dispatched through `TryRunOwnedSubmenu` as owned screens on the framework State. `RunSubmenu` no longer has a whole-run `CallOutScope` or a fallback switch. Typed Context operations act on the State directly. Each call into copied code opens a `Framework::LiveCallOut`, which stores the State to the legacy globals before the call and reloads it afterwards.

- Map owns chooser progress, rows, background loading, the loader view, room-name records and its scene-buffer pointer. New owned allocations no longer mirror the pointer into `VS::Battle::sceneBuffer`.
- Status owns its screen instance, step, terminal controller states, frame and view, and destroys the instance when MENU4 reloads.
- Inventory, Manual, Score, Data, GameOver and ContainerSave route the fields they own (menu control, `current_menu`, `hide_menu`, restrictions, rows, fade step, save location, return state) through the State.
- Loot writes its result, Container its transfer return and Setup its workshop return (`current_menu`, `return_state`, restrictions) on the State.
- Break Arts, Options, Rename, MENU2 Battle Abilities/Unlock Notifications and MENUF Results have owned-screen conversions.

Ownership, behavior verification, C++ promotion and compatibility retirement remain separate gates. This handoff describes the state of the work, not completion of #60.

## Next

- Retire the helper `CallOutScope`s in the FrameworkLive `LiveHost`. Drop the ones whose callees touch no synced globals or Live entries (information box, actor preview, equipped stats, battle interface reset), and give `UpdateStatPanels` and `UpdateMiscItemShortcut` typed Context paths.
- Criterion 2: replace the central `ResetLoadedSubmenu` LBA switch and the `Boot::ResetMenu*Statics` fan-out with per-overlay reset contracts. Screen state must still persist across exits and reset only when its overlay reloads.
- Criteria 1 and 6: move module statics into owned instances, decide workspace ownership (rows, strings and text boxes are shared with the main menu by design), and replace the remaining Status `Invoke` and Inventory `Call` bodies with typed Context APIs.

## Open limits

- `VS::Battle::sceneBuffer` remains for legacy callers and existing-screen adoption. Map's `legendOffset`, remaining `LiveMapMenu::Call` paths and other aliases are not retired.
- The Contexts still borrow shared framework workspace. Menu rows, strings, text boxes, inventory cursors, presentation statics and item names remain shared globals. Any new call from an owned host into copied code must open a `LiveCallOut`. A Live entry (`LiveCall`, including `Framework::LiveMenuRow`) must not run while the State is authoritative.
- Live entries remain for registered IDs (F02636 `Inventory::UpdateLiveInventoryScreen`, F02682 `Status::LiveUpdateStatusTerminal`, F04149 `map::LiveUpdateScreen`).
- ContainerSave, Loot, Container and Setup have State unit tests but no replay: no route from the first save point is known to reach them. GameOver has neither a State-specific test nor a replay (it needs a legitimate death). Menu replays load the first save point instead of replaying the prologue (route in `.github\copilot-instructions.md`, Replay saves).
- #60 requires explicit view-model/domain-command and entry/exit/reset contracts across its owner-directed scope, plus separate ownership, behavior, quality and retirement evidence. No single screen conversion closes it.