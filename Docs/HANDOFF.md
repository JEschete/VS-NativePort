# Current Handoff

## Current state

Code revision: `e576b8c5f5fc16f17860de75be908253a105e87a` ([CI](https://github.com/JEschete/VS-NativePort/actions/runs/46567174622) green).

[#59](https://github.com/JEschete/VS-NativePort/issues/59) is complete:
- Event VM opcode handlers return typed `ScriptFlow` results from constinit tables; script offsets are bounds-checked.
- VM state is a host-owned `Event::ScriptExecution`. `CancelLiveScriptExecution()` stops every thread and clears it;
  `ResetLiveScriptRuntime()` cancels and unmounts sources on session transitions. The VM globals are retired.

Evidence is on the [issue](https://github.com/JEschete/VS-NativePort/issues/59#issuecomment-7299554759): tests,
regression baseline, and Debug and Release prologue, skip and soft-reset re-entry runs.

## Work in progress

None.

## Next

[#203](https://github.com/JEschete/VS-NativePort/issues/203), step 16 of #217 (actor shapes), unless #4's
maintained-code priorities say otherwise.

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
  controller evidence is files and captures matched to Debug.

Keep disc-derived captures, saves, data, dumps and BIOS files out of commits or issue attachments. The decomp submodule
was removed (plan D2); native code and its Git history are the behavior reference. Evidence belongs on the issue, not in
this handoff.