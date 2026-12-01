# Current Handoff

## Current state

Source revision: `9abcf7a4f4f50570296fd7cf991bde35a9bb8394` on `main`. The verified Map scene-buffer milestone and exact-revision CI are recorded in [the #60 evidence comment](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7329947006). [#60](https://github.com/JEschete/VS-NativePort/issues/60) remains open.

The Map screen is dispatched through an owned screen and typed `Framework::Context`. Its instance owns chooser progress and rows, background loading, initial ARM-read state, the loader view, room-name records and its scene-buffer pointer. Owned loading, drawing, navigation, room text and release use that pointer. Pending reads are cancelled before their destinations are released.

The owned draw frame reads scene/paling, camera, menu-frame, controls and room-geometry inputs from `SceneMapView`, persists calculated camera position and controls slide state there, and bypasses `LiveMapMenu::Call` for `DrawFrame`. Owned center, snap and animate operations use the view's `MapPoint`. Owned room selection uses its view's current room and screen-owned room-name records.

Break Arts, Options, Rename, MENU2 Battle Abilities/Unlock Notifications and MENUF Results have owned-screen conversions. Map is still partial. Ownership, behavior verification, C++ promotion and compatibility retirement remain separate gates.

## Verification

- Debug and Release Map selections each passed 61 cases and 1,139 assertions.
- `python tools\port\test_encounter_fixups.py` passed 230 tests; scoped C++/Python quality and static regression/ledger checks passed.
- Exact-revision CI `46773815900` for `9abcf7a4f4f50570296fd7cf991bde35a9bb8394` passed both Tool and ledger controls and Source quality.
- `VERIFY_LEDGER.csv` records the scene-buffer ownership evidence and limits.

## Next

Reduce the remaining Map compatibility paths without breaking legacy loading. Then continue the unconverted screens and shared framework state: Magic, Status, Inventory, Manual, Files, Score, Setup, Container and Loot; remove the remaining legacy dispatch and reset fan-out only after its callers are migrated and tested.

## Open limits

- `VS::Battle::sceneBuffer` is still mirrored/adopted for compatibility; Map's `legendOffset`, remaining `LiveMapMenu::Call` paths and other aliases are not retired.
- The remaining screens and shared framework state still need migration and lifecycle verification.
- #60 requires explicit view-model/domain-command and entry/exit/reset contracts across its owner-directed scope, plus separate ownership, behavior, quality and retirement evidence. No single screen conversion closes it.
