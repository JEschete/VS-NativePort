# Current Handoff

## Current state

Code revision: `999be57ee` on `main`; exact-revision CI passed in [run 46763772500](https://github.com/JEschete/VS-NativePort/actions/runs/46763772500). [#60](https://github.com/JEschete/VS-NativePort/issues/60) remains open.

The production Map screen dispatches through an owned screen and typed `Framework::Context`. Its instance owns chooser progress and rows, background loading, initial ARM-read state, the loader view and room-name records. The owned path uses its room-name records for room text and adjacent-room selection; a production-dispatch test poisons the legacy room-name alias and confirms Map text still displays. Owned visited-room drawing receives geometry offsets from the screen view, while the registered legacy drawing entry retains its original global inputs. Pending reads are cancelled before their destinations are released.

This is partial Map adoption, not complete ownership or compatibility retirement. `LiveMapMenu::Call` still bridges the owned view through `ReadState`/`StoreState` and legacy globals; `StoreView` still publishes view aliases, drawing still reads global scene/paling state, and `VS::Battle::sceneBuffer` remains shared. Legacy Map bindings remain separate.

Break Arts, Options, Rename, MENU2 Battle Abilities/Unlock Notifications, MENUF Results and Magic also have owned-screen work. Ownership, behavior verification, C++ promotion and compatibility retirement remain separate gates.

## Verification

- Debug and Release: `build\\Debug\\VS.Tests.exe "[map-terminal-integration],[map-terminal-framework],[map-drawing-live]"` and the corresponding `build\\Release\\VS.Tests.exe` selection; each passed 899 assertions in 33 cases.
- `python tools\\lint\\quality.py --files Native\\Game\\include\\Menu\\MapDrawingLive.hpp Native\\Game\\src\\Menu\\MapDrawingLive.cpp Native\\Game\\src\\Menu\\MapTerminalLive.cpp Native\\Tests\\src\\MapTerminalLiveTests.cpp --tidy`: 0 new findings.
- `python tools\\ledger\\gates.py --check`, `python tools\\ledger\\hazards.py --check` and `python tools\\test\\regression.py static`: passed.
- Exact pushed-revision CI passed on `999be57ee`; the hazard ledger was synchronized for the moved Map drawing site.

## Next

Continue the Map owned path by retiring its remaining view/global bridge and separating drawing state from legacy globals. Preserve the legacy controller adapters until their callers and tests are migrated. Then continue the remaining menu ownership and adoption work in the ordered tracker.

## Open limits

- Map still shares `VS::Battle::sceneBuffer`, publishes compatibility aliases for parts of its owned view, and draws through global scene/paling state.
- Other listed screens and shared framework state still require migration and lifecycle verification.
- #60 requires explicit view-model/domain-command and entry/exit/reset contracts, demonstrated adoption across its full owner-directed scope, and separate ownership, behavior, quality and retirement evidence. No single screen conversion closes it.
