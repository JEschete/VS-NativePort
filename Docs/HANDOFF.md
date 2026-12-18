# Current Handoff

## Code checkpoint

`e05e45eaa` adds checked native assembly and gem mutations for
[#542](https://github.com/JEschete/VS-NativePort/issues/542), following the
stack/order and invalid-table correction in `2129628b0`.
[#489](https://github.com/JEschete/VS-NativePort/issues/489) is closed; EC-07
retirement is recorded in `df7fc4278`. Evidence belongs on the issues.

## Work in progress

The owner authorizes the agreed completion queue. #542 is active.
`InventoryModel` now supports checked consumption, order repair, assembly,
in-place staged reassembly, disassembly and gem attachment. These operations
retain part ownership and reject invalid changes before publishing state.
The live game still uses the record inventory; this is a native-model
capability checkpoint, not live-consumer adoption or issue completion.

## Next step

Complete checked transfer/stacking and combination operations, then switch
the live owner and equipment/menu/loot/workshop consumers to handles without
adding a mirrored record inventory. Move new-game initialization and native
save capture/restore to the owned model; retain old-save decoding at import
boundaries. Retire the affected hazards only after the actual callers are
migrated, then verify controller-driven failure/re-entry and save behavior.
Continue with #499 after #542's complete acceptance and CI gates pass.
Apply #520's authoring rules throughout.

## Open limits

Inventory remains PS1-shaped in live memory. Workshop stat-byte and material
kind restrictions, raw new-game inventory initialization and the live save
record adapter remain #542 work. Default gameplay capacities must not change.
Physical input behavior is unchanged; the camera uses the physical left stick.
The native renderer foundation is closed under #604, but EC-01's remaining
families stay with #635/#638/#636/#556/#639 and final retirement #637.
Phase 2 follows the base-game gates and live-toggle contract. Widescreen
#90/#92 remains hidden preparation until a separate exposure decision.
