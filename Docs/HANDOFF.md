# Current Handoff

## Current state

Source revision: `023138396` on `main` (CI Source Quality run 46921201202, success). [#60](https://github.com/JEschete/VS-NativePort/issues/60) is complete; the closing evidence for ownership, contracts, C++ promotion, quality, behavior parity and retirement is in [the final #60 comment](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7349801105). [#553](https://github.com/JEschete/VS-NativePort/issues/553) (prologue abort when the event detached the defeated guards) is fixed and closed. A Circle-only New Game replay now reaches the post-battle scene and MAP004.

- All 18 MAINMENU.PRG submenus run as owned screens through `TryRunOwnedSubmenu`. The central `OverlayReset` fan-out is gone; each program resets its own reload state.
- The presentation workspace, cursor memory, container session, text box ordering, equipment details and shown item tables are session objects in `Menu/Framework/FrameworkLiveState.hpp`, lent to screens.
- Owned-screen helpers take the screen's `Framework::Context`. `LiveBridgeCallsInOwnedFrames()` (`FrameworkLive.cpp`) counts context-free framework calls inside an owned menu frame, and the test runner's `OwnedFrameBridgeCheck` listener fails the run on any.
- Menu replays start from the first save point (`build\Debug\replay-saves\first-save`; route in `.github\copilot-instructions.md`). From the main menu: Items is row 0, Status 1, Map 2, Data 3, Options 4, Score 5, Manual 6. In the Items list, Left/Right (L1/R1) change category, Circle enters the list, a second Circle opens the highlighted item's actions, and Sort is the last action.

## Next

- Follow #217's order: [#209](https://github.com/JEschete/VS-NativePort/issues/209) (layered artwork: PNG atlases and composition definitions) is the step after #60.
- [#552](https://github.com/JEschete/VS-NativePort/issues/552): Setup list cancel passes the -2 sentinel to `UpdateInformationVisibility` (pre-existing, open).

## Open limits

- The registered context-free menu entries (for example F02636, F02682, F04149, F02689) remain original-address bindings in `ModulePointers.cpp`, which is EC-04 bridge debt. Only their tests call them; production `RunSubmenu` never does. Map's `LegacyScreen()` path keeps `VS::Battle::sceneBuffer` for them.
- Container, Loot, ContainerSave and Setup have unit tests under the listener but no replay: the first save point has no route to them. GameOver has no replay (it needs a legitimate death).
