# Current Handoff

## Current state

Source revision: `8e5b4e2504b9f869412fc2d744dd1decd1ada8b8` on `main`. The verified Map and Status lifecycle milestones and exact-revision CI are recorded in [the #60 evidence comment](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7329947006). [#60](https://github.com/JEschete/VS-NativePort/issues/60) remains open.

The Map screen is dispatched through an owned screen and typed `Framework::Context`. Its instance owns chooser progress and rows, background loading, initial ARM-read state, the loader view, room-name records and its scene-buffer pointer. Owned loading, drawing, navigation, room text and release use that pointer. New owned allocations and transitions no longer mirror it into `VS::Battle::sceneBuffer`; legacy allocations still publish the alias, and a new screen can adopt an existing alias for compatibility. Pending reads are cancelled before their destinations are released.

The owned draw frame reads scene/paling, camera, menu-frame, controls and room-geometry inputs from `SceneMapView`, persists calculated camera position and controls slide state there, and bypasses `LiveMapMenu::Call` for `DrawFrame`. Owned center, snap and animate operations use the view's `MapPoint`. Owned room selection uses its view's current room and screen-owned room-name records.

Break Arts, Options, Rename, MENU2 Battle Abilities/Unlock Notifications and MENUF Results have owned-screen conversions. Map remains partial. Status now destroys its owned instance on MENU4 reload, but its dispatch still uses the legacy callout. Ownership, behavior verification, C++ promotion and compatibility retirement remain separate gates.

## Verification

- Debug and Release Map selections each passed 61 cases and 1,139 assertions.
- Debug and Release Status selections each passed 4 cases and 95 assertions.
- `python tools\port\test_encounter_fixups.py` passed 230 tests; scoped C++/Python quality and static regression/ledger checks passed.
- Exact-revision CI `46777052756` for `8e5b4e2504b9f869412fc2d744dd1decd1ada8b8` passed both Tool and ledger controls and Source quality.
- `VERIFY_LEDGER.csv` records the Map scene-buffer and Status owner-teardown evidence and limits.

## Next

Reduce the remaining Map compatibility paths without breaking legacy loading. Convert Status's remaining callout-based dispatch and module state to the typed context, then continue the unconverted screens and shared framework state: Inventory, Manual, Files, Score, Setup, Container and Loot. Remove legacy dispatch and reset fan-out only after callers are migrated and tested.

## Open limits

- `VS::Battle::sceneBuffer` remains for legacy callers and existing-screen adoption; it is no longer mirrored for new owned scenes. Map's `legendOffset`, remaining `LiveMapMenu::Call` paths and other aliases are not retired.
- Status's `CallOutScope`, legacy framework state and central reset path remain; instance destruction on reload is not a full owned-context conversion.
- The remaining screens and shared framework state still need migration and lifecycle verification.
- #60 requires explicit view-model/domain-command and entry/exit/reset contracts across its owner-directed scope, plus separate ownership, behavior, quality and retirement evidence. No single screen conversion closes it.
