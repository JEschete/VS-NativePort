# Current Handoff

## Current state

Code revision: `e0620640fdbfab570a681fdd6ede5288793e5dd3` on `main`. The verified Map milestone and its exact-revision CI are recorded in [the #60 evidence comment](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7328695637). [#60](https://github.com/JEschete/VS-NativePort/issues/60) remains open.

The production Map screen dispatches through an owned screen and typed `Framework::Context`. Its instance owns chooser progress and rows, background loading, initial ARM-read state, the loader view and room-name records. Room text and adjacent-room selection use screen-owned room-name records; pending reads are cancelled before their destinations are released.

The owned draw frame now reads scene/paling, camera, menu-frame, controls and room-geometry inputs from `SceneMapView`, persists the calculated camera position there, and bypasses `LiveMapMenu::Call` for `DrawFrame`. The registered legacy entries retain their original global inputs.

This is partial Map adoption, not complete ownership or compatibility retirement. Owned controls still use the module-global `legendOffset`; `VS::Battle::sceneBuffer` remains shared; other `LiveMapMenu::Call` paths and compatibility aliases remain. Other screens, including Break Arts, Options, Rename, MENU2 Battle Abilities/Unlock Notifications, MENUF Results and Magic, also require adoption work. Ownership, behavior verification, C++ promotion and compatibility retirement remain separate gates.

## Verification

The scoped code, test, source-quality, ledger and exact-revision CI evidence is linked from the #60 comment above. `VERIFY_LEDGER.csv` records the current Map context behavior and remaining limits.

## Next

Move the owned controls' slide offset into `SceneMapView`, preserving legacy module reset behavior, and verify isolation between owned screens. Then continue retiring the remaining Map view/global bridge and shared scene storage while preserving legacy adapters until their callers and tests are migrated.

## Open limits

- Map still shares `VS::Battle::sceneBuffer`, `legendOffset` and compatibility aliases; most menu-host actions still use `LiveMapMenu::Call`.
- Other listed screens and shared framework state still need migration and lifecycle verification.
- #60 requires explicit view-model/domain-command and entry/exit/reset contracts, adoption across its full owner-directed scope, and separate ownership, behavior, quality and retirement evidence. No single screen conversion closes it.
