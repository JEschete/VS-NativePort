# Current Handoff

## Current state

Code revision: `3dc1e5f89` on `main`; exact-revision CI is pending. [#60](https://github.com/JEschete/VS-NativePort/issues/60) remains open.

Map now dispatches through the framework-owned screen runner and caller's typed `Framework::Context`. Area rows,
selection, visibility, background priority/fade and control drawing use the typed path. The production-dispatch test
creates Map rows and exercises the Triangle exit; teardown restores the display and closes the rows before destroying
the screen. The screen instance owns chooser progress, the scene-to-row map and remembered row; the typed path leaves
legacy chooser globals untouched. This is a partial Map adoption, not completion of Map ownership or compatibility
retirement. The owned screen also holds the MAPBG read, image and step; teardown cancels any in-flight background
write before freeing it.

Break Arts, Options, Rename, MENU2 Battle Abilities/Unlock Notifications, MENUF Results and Magic also have owned-screen
work. Ownership, behavior verification, C++ promotion and compatibility retirement remain separate gates.

## Next

Continue Map ownership by moving initial ARM scene loading, view and room-name state into its owned screen; preserve
asynchronous-read cancellation and reset ordering. Retire legacy Map bindings only after their callers and tests are
migrated. Then continue Status, Inventory, Manual, Data, Game Over, Container Save, Score, Setup, Container and Loot
before removing the dead `RunSubmenu` paths, `CallOutScope` and remaining framework/reset fan-out.

## Open limits

- Map still depends on module globals for initial scene loading, current scene, view, room-name and draw state.
  Background loading and chooser state are per-screen on the typed path; its legacy controller and
  `ModulePointers`/`copy_fixups` bindings remain.
- Other listed screens and shared framework state still require migration and lifecycle verification.
- #60 requires explicit view-model/domain/navigation contracts and demonstrated adoption across its full owner-directed
  scope; no single screen conversion closes it.
