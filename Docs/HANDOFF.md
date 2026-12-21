# Current Handoff

## Code checkpoint

`592f8da03` on `main` (scene-notification fix for native-only actions, #650), followed by the #646 closing documentation commit.

- **#646 (closed):** Action unlocks use semantic identities. The owner verified stock (Part A) and authored native-only (Part B) unlocks through controller play: learned, used, saved and reloaded. Legacy-card export of the owner's authored save refuses before writing. Evidence is on the issue.
- **#650 (open, owner check):** Native-only action banners and learned notices were refused at runtime index 256 or above. The fix is in `592f8da03`, with Debug/Release unit coverage. Remaining: an owner controller check that using Authored Gale shows its name banner. Run `build\Debug\Desktop\VS.Desktop.exe --data build\player\authored-action-data --save-dir build\Debug\replay-saves\action646-playtest --trace-frames`, continue from slot 3 and use Authored Gale in battle with Information on. `session.log` must show no `Scene notification refused` line.
- **Legacy card writer:** `Menu::Files` `UpdateSaveCard`/`UpdateSaveFiles` have no live caller. Native saves are the only in-game save path, so card export is reachable only from tests and internal calls.

## Next step

#217 step 15 (#58): #647 retires the remaining `BuildActionTable`/`ActionDefinition` consumers (cost, hit dispatch, AI, presentation) and the 256-action and four-bit category limits. #648 holds the matching item limits.

## Open limits

- #647: native-only actions still pass through the rebuilt compatibility table for cost, hit dispatch, AI and presentation.
- `Native\Player\README.md` describes an external keyboard-message combat player. It is not in-game AI and cannot provide learning, save or card evidence.
