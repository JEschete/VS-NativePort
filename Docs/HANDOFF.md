# Current Handoff

## Code checkpoint

`16a05985754c269db4ac441486d115e7e1f56dac` adds native material identity support
on top of the owned-inventory milestone for
[#542](https://github.com/JEschete/VS-NativePort/issues/542).
The gate/source-control blockers #640 and #641 are closed.
These are verified milestones, not completion of #542.

## Work in progress

Live inventory, equipment, menu, loot, storage and save paths use owned models
and generation-checked handles. Material identities are no longer limited to the
eight imported kinds: native-only definitions retain their names and identities
through equipment, descriptions, enemy templates and native saves. Appearance
reuse is explicit, not a replacement for identity. Imported names retain their
localization unless explicitly overridden.

Material-csv version 3 upgrades version 1/2 tables without discarding edits or
import provenance. Legacy export refuses identities it cannot represent.
Default capacities and original template behavior are unchanged.
Evidence belongs on #542.

## Next step

Confirm exact-revision CI for the material milestone, then replace the workshop's
runtime recipe matrices with directed semantic item/material lookups. Preserve
original combination formulas and workshop rules; declare native-only material
eligibility independently of appearance. Keep byte reconstruction offline.

Complete final Debug/Release and controller-driven combination, storage, save,
failure and re-entry verification before closing #542. Continue with #499 only
after #542 closes; apply #520's authoring rules throughout.

## Open limits

Workshop recipe lookup still uses the original material/index matrices and
cannot combine native-only material kinds yet. Recipe base definitions retain
compatibility field restrictions. Legacy model/presentation mappings remain
separate from inventory instance identity.

Controller-driven storage/save completion and final issue-wide verification
remain open; synthetic/Live unit tests are not substitutes for those gates.
Physical input behavior is unchanged; the camera uses the physical left stick.
The native renderer foundation is closed under #604, while remaining EC-01
families belong to #635/#638/#636/#556/#639 and final retirement #637.
Phase 2 follows the base-game gates and live-toggle contract. Widescreen
#90/#92 remains hidden preparation until a separate exposure decision.
