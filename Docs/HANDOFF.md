# Current Handoff

## Current state

Code revision: `77adfddcd8de9f6a545a742061622ccc118efc0c` ([CI](https://github.com/JEschete/VS-NativePort/actions/runs/46482398255) green).

[#58](https://github.com/JEschete/VS-NativePort/issues/58) is complete for the native save persistence slice:
- `Content::ItemCatalog` holds immutable item definitions from `catalogs/items/*.csv`.
- `Items::InventoryModel` holds mutable instances behind generation-checked `ItemHandle`s, with explicit delivery,
  removal, equipment and update operations. Capacities are `InventoryPolicy` values with unchanged defaults.
- Native saves are version 5 (version 6 for a clear save) and store catalog definition IDs. Version 3 and 4 saves
  convert on load. Unknown definitions, broken links and over-capacity lists are refused.

Evidence is on the [issue](https://github.com/JEschete/VS-NativePort/issues/58#issuecomment-7287760915): tests, Debug
and Release controller load, save, re-entry and failure runs, and the v3 → v5 record comparison.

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
- [#59](https://github.com/JEschete/VS-NativePort/issues/59): only the trace observation is fixed; typed VM step results,
  bounded script views and owned cancellable execution remain.
- Release Desktop builds write no frame trace or detailed log by design (`kEnableDetailedGameLogging`), so Release
  controller evidence is files and captures matched to Debug.

Keep disc-derived captures, saves, data, dumps and BIOS files out of commits or issue attachments. The decomp submodule
was removed (plan D2); native code and its Git history are the behavior reference. Evidence belongs on the issue, not in
this handoff.