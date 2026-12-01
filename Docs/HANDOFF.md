# Current Handoff

## Current state

Code revision: `5bd1f3842835f3a2282bd757660303aa9e077b11` ([CI](https://github.com/JEschete/VS-NativePort/actions/runs/46588378495) green).

[#60](https://github.com/JEschete/VS-NativePort/issues/60) is reopened. Its closure covered Break Arts alone, and the
[reopen comment](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7302773229) lists what remains:
- Break Arts (MENU1) is the reference adoption:
  - `Menu/Framework/Screen.hpp` provides `OwnedScreen<T>` and `ScreenOutcome`.
  - `Framework::ApplyScreenExit` applies a screen's exit.
  - `break_arts::RunScreen` reaches the framework only through typed calls, and the screen is destroyed once.
- The other 17 submenus still run in `RunSubmenu` on their global `submenuStates` byte inside a `CallOutScope`.
  `ResetLoadedSubmenu` still fans out to 10 programs.
- The framework is still one global `frameworkState` that `CallOutScope` mirrors to the legacy globals, and Break Arts
  still mirrors its step into the shared `submenu_states` byte. Criteria 1, 2 and 6 are unticked.

## Work in progress

#60: no screen beyond Break Arts has been started.

## Next

Continue #60 as the owner directed: move the next screen onto `OwnedScreen`, following `break_arts::RunScreen`, with
identical-input controller parity against the pre-change build. After #60, [#203](https://github.com/JEschete/VS-NativePort/issues/203)
(step 16 of #217) is next, unless #4's maintained-code priorities say otherwise.

## Open limits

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
