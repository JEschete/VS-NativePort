# Current Handoff

## Code checkpoint

`f079392d9af3601e2c8194f55bacaa236361f579` repairs native-width equipment
comparison rendering under
[#643](https://github.com/JEschete/VS-NativePort/issues/643).
Confirm its exact-revision CI, then close that verified blocker.

The directed-native-recipe milestone is published and verified under
[#542](https://github.com/JEschete/VS-NativePort/issues/542#issuecomment-7864195061).
Storage withdrawal/cancellation/re-entry is repaired under closed
[#642](https://github.com/JEschete/VS-NativePort/issues/642#issuecomment-7863814909);
the earlier #640/#641 gate blockers are closed.
These milestones do not complete #542.

## Work in progress

Inventory consumers use owned models and checked handles. Workshop item/material
rules use directed semantic lookups and native-width attributes/recovery;
legacy matrices and byte reconstruction are offline-only. Original formulas,
capacities and material restrictions are unchanged. Native-only materials need
authored recipes, independently of their explicit appearance reuse.

Original and authored combinations now pass normal controller confirmation and
saving. The authored item has also passed reload, equipment selection, unequip,
re-entry, re-equip, saving and a fresh equipped reload. Wide comparisons retain
complete values, signs and colors without overlapping columns; ordinary stock
presentation is unchanged. Evidence belongs on #542/#643.

## Next step

After #643's CI/closure, finish #542's remaining original loot/controller gate.
Rebuild all affected hosts, including Combat Lab and the launcher, before final
current-source Debug/Release regression and canonical replay verification.
Keep the assertion floor and replay fingerprints unchanged.

Close #542 only after every acceptance criterion is satisfied; continue with
#499 afterward and apply #520's authoring rules throughout.

## Open limits

Final issue-wide regression and original loot/controller evidence are still
open. Earlier interrupted Debug/full-regression runs are not passing evidence
for the current revision. Shared item-definition authoring and remaining action
catalog adoption belong to #499.

The native renderer foundation is closed under #604; remaining EC-01 families
belong to #635/#638/#636/#556/#639 and final retirement #637. Physical input is
unchanged; the camera uses the physical left stick. Phase 2 follows base-game
gates and the live-toggle contract. Widescreen #90/#92 remains hidden preparation
until a separate exposure decision.
