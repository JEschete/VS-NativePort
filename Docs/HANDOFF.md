# Current Handoff

## Code checkpoint

`9751d77f7600541bb9c9b3a5f3849198a705750d` moves live inventory ownership and
consumers to native models for
[#542](https://github.com/JEschete/VS-NativePort/issues/542).
The native-helper ledger classification blocker
[#640](https://github.com/JEschete/VS-NativePort/issues/640) is closed.
This is a verified integration milestone, not completion of #542.

## Work in progress

The live owner and gameplay, equipment/menu, storage, loot, workshop and native
save consumers now use owned `InventoryModel` instances and checked handles.
There is no mirrored live record inventory. Default capacities are unchanged.
Fixed records remain at explicit old-save/card and built-in template boundaries;
ZND equipment import records are separate from native loadouts.

Integration includes recoverable empty-container catalog failure and misc-only
transfer previews that preserve unrelated preview contents. Verification
references now describe the native contracts rather than obsolete raw-byte,
alias and partial-write expectations. Retained gameplay, UI, failure and re-entry
controls remain required. Regression assertion and replay gates are unchanged.
Evidence belongs on #542.

## Next step

Confirm the exact-revision publication gates for the live-owner milestone.
Remove the remaining native material/recipe compatibility restrictions, then
complete issue-wide Debug/Release and controller-driven storage/save verification
before closing #542.
Continue with #499 only after #542 closes; apply #520's authoring rules throughout.

## Open limits

Material identity/appearance and workshop recipe lookup still retain the eight
legacy material kinds. Recipe catalogs retain their compatibility matrices;
native combination instance attributes no longer have byte storage.
Legacy export refuses unrepresentable values instead of truncating.
Controller-driven storage/save completion and final issue-wide verification
remain open; synthetic/Live unit tests are not substitutes for those gates.

Physical input behavior is unchanged; the camera uses the physical left stick.
The native renderer foundation is closed under #604, while remaining EC-01
families belong to #635/#638/#636/#556/#639 and final retirement #637.
Phase 2 follows the base-game gates and live-toggle contract. Widescreen
#90/#92 remains hidden preparation until a separate exposure decision.
