# Current Handoff

## Current state

Code revision: `5bd1f3842835f3a2282bd757660303aa9e077b11` ([CI](https://github.com/JEschete/VS-NativePort/actions/runs/46588378495) green).

[#60](https://github.com/JEschete/VS-NativePort/issues/60) is complete:
- `Menu/Framework/Screen.hpp` adds `OwnedScreen<T>` and `ScreenOutcome`. `Framework::ApplyScreenExit` maps an outcome
  onto the framework: return, close, or execute an action with a resume step.
- Break Arts (MENU1) runs as an owned `break_arts::Screen`:
  - It takes entry facts at `Enter` and reaches the framework only through typed calls on the caller's `Context`.
  - `DestroyScreens` and `DestroyLiveMenuScreens` destroy it once.
  - The global `breakArtsState`, its module pointers and its reset fan-out work are retired.

Evidence is on the [issue](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7302620610): tests, and a
Release controller route that is frame-identical to the pre-change build.

## Work in progress

None.

## Next

[#203](https://github.com/JEschete/VS-NativePort/issues/203), step 16 of #217 (actor shapes), unless #4's
maintained-code priorities say otherwise.

## Open limits

- [#543](https://github.com/JEschete/VS-NativePort/issues/543): the other menu screens still run on global submenu bytes
  through `CallOutScope` and the `ResetLoadedSubmenu` fan-out. Break Arts is the reference adoption.
- [#542](https://github.com/JEschete/VS-NativePort/issues/542) covers the remaining inventory work:
  - The live game-memory inventory is still PS1-shaped `InventoryContents`, which menus, loot staging, the workshop,
    battle equipment reads and the storage chest's container save read directly.
  - The step-15 `CAPACITY`/`NARROW-ID` hazard rows stay open with those records.
  - The eight material kinds and the signed-byte workshop results stay refused beyond their limits.
- [#540](https://github.com/JEschete/VS-NativePort/issues/540): AI states, room AI storage and the arena orbit still live
  in the game heap behind slot-indexed globals.
- [#541](https://github.com/JEschete/VS-NativePort/issues/541): hit-resolution scratch and the damage calculators' live
  action-state and stat bindings.
- [#488](https://github.com/JEschete/VS-NativePort/issues/488): the overlay arena keeps the original's overlapping slot
  offsets (EC-05).
- After a soft reset, re-entered prologue captures differ from the first run in an animated sprite and background
  effect pixels while the event VM timeline matches exactly; this is presentation timing outside the VM.
- Release Desktop builds write no frame trace or detailed log by design (`kEnableDetailedGameLogging`), so Release
  controller evidence is files and captures.

Keep disc-derived captures, saves, data, dumps and BIOS files out of commits or issue attachments. The decomp submodule
was removed (plan D2); native code and its Git history are the behavior reference. Evidence belongs on the issue, not in
this handoff.
