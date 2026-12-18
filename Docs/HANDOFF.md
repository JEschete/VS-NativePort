# Current Handoff

## Code checkpoint

`48d87265e` adds atomic native combination commits for
[#542](https://github.com/JEschete/VS-NativePort/issues/542), following the
copy/transfer checkpoint `d6720d4df` and the checked stack/order/assembly work.
[#489](https://github.com/JEschete/VS-NativePort/issues/489) is closed; EC-07
retirement is recorded in `df7fc4278`. Evidence belongs on the issues.

## Work in progress

The owner authorizes the agreed completion queue. #542 is active.
`InventoryModel` now supports checked consumption, order repair, assembly,
gem attachment, atomic copies/transfers and combination commits. Combined
results keep the first ingredient slot while the old identities go stale;
disassembled grips and gems remain held. These operations reject invalid
changes before publishing state.
The live game still uses the record inventory; this is a native-model
capability checkpoint, not live-consumer adoption or issue completion.

## Next step

Remove the inherited native-instance/calculator stat and material restrictions,
then switch the live owner and equipment/menu/loot/workshop consumers to handles
without adding a mirrored record inventory. Move new-game initialization and
native save capture/restore to the owned model; retain old-save decoding at
import boundaries. Retire the affected hazards only after the actual callers
are migrated, then verify controller-driven failure/re-entry and save behavior.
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
