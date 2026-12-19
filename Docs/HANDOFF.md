# Current Handoff

## Code checkpoint

`eeef334b1d96306c53b1d1243e17bc3482755669` replaces live workshop matrices
with directed semantic recipes for
[#542](https://github.com/JEschete/VS-NativePort/issues/542), on top of the
owned-inventory and native-material milestones. Confirm this checkpoint's
exact-revision CI before recording it as published verification.

Storage withdrawal, cancellation/re-entry and persistence are repaired under
closed [#642](https://github.com/JEschete/VS-NativePort/issues/642#issuecomment-7863814909).
The earlier gate/source-control blockers #640 and #641 are also closed.
These milestones do not complete #542.

## Work in progress

Inventory consumers use owned models and checked handles. Workshop item/material
rules now use directed semantic lookups and native-width attributes/recovery;
legacy matrices and byte reconstruction are offline-only. Original formulas,
capacities and material restrictions are unchanged. Native-only materials need
authored recipes, not inferred crafting permissions from their appearance.
Recipe version upgrades preserve edits, aliases and provenance.

Original and authored combinations have reached normal controller confirmation
and native saving. The authored-content route exposed
[#643](https://github.com/JEschete/VS-NativePort/issues/643): wide equipment stats
overlap the fixed comparison columns, despite correct arithmetic and persistence.
Its existing integer renderer also retains a narrower drawing guard.
Evidence and reproduction belong on the issues, not here.

## Next step

Fix #643 without changing ordinary stock-number placement, comparison colors or
stored values. Verify full signed native values, repeat the actual authored
preview/equipment/save/reload route, publish the scoped fix, confirm CI and close
that blocker.

Then finish #542's current-source Debug/Release regression and remaining
equipment/loot/controller gates. Keep the pinned assertion floor and replay
fingerprints unchanged. Close #542 only after all acceptance criteria pass;
continue with #499 afterward and apply #520's authoring rules throughout.

## Open limits

The primary-stat presentation defect and final issue-wide verification remain
open. Passing data/core tests or a successful save is not complete menu or
gameplay acceptance. Shared item-definition authoring and remaining action
catalog adoption belong to #499.

The native renderer foundation is closed under #604; remaining EC-01 families
belong to #635/#638/#636/#556/#639 and final retirement #637. Physical input is
unchanged; the camera uses the physical left stick. Phase 2 follows base-game
gates and the live-toggle contract. Widescreen #90/#92 remains hidden preparation
until a separate exposure decision.
