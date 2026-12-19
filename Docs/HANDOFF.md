# Current Handoff

## Code checkpoint

`44d7343c245a150ff426395a2649b2c72ac3efa0` implements the native item-identity
foundation under [#499](https://github.com/JEschete/VS-NativePort/issues/499).
Item import numbers are optional; original aliases stay checked. The v2
converter preserves authored CSV/import data, native inventories/snapshots retain
alias-free identities, and explicit legacy boundaries refuse unrepresentable
items. [Contract and remaining limits](pipeline/ITEM_DEFINITIONS.md).

## Current state

The focused identity/cache/conversion/native-save/export controls pass in both
configurations. Current Debug/Release hosts build, original item/save/room/event/
archetype/trace integration passes, and a stock controller load/equipment route
remains functional. The real-data upgrade preserves authoring/provenance, and a
second generation is stable. Evidence and publication status belong on #499.

This is **not #499 completion**. Numeric-only presentation, item-use, equipment
and enemy bindings still require their mapping and refuse unsupported native
definitions. The fixed action/category bridge and remaining authoring acceptance
are also open. No complete native-only item playability is claimed.

[#542 is closed](https://github.com/JEschete/VS-NativePort/issues/542#issuecomment-7870834220),
as are #489 and the coupled #640/#641/#642/#643 repairs. Their native ownership,
policy and save contracts must be preserved. No broad regression baseline or
expected output has been weakened.

## Next work

Continue #499 with native item presentation and use/equipment bindings, then the
remaining native action/category consumers and their authoring/retirement gates.
Reuse the existing native text/catalog infrastructure; do not add a runtime
string-table repacker or invent numeric aliases for new identities. Preserve
stock behavior and prove authored changes through the actual controller paths.
Apply #520 throughout; do not restore fixed live inventory records.

## Recurrence watch

[#644 remains owner-closed as unreproduced](https://github.com/JEschete/VS-NativePort/issues/644#issuecomment-7870821166),
not causally fixed. Inspect retained native failure diagnostics before rerunning;
reopen it on recurrence with revision, partition, seed/test, status and stack.
The retained sanitizer image predates the item-identity change and is not
current-source verification. Do not repeat unchanged wide matrices without a
new observation, invent a causal fix, or weaken checks.

## Open limits

Shared definition presentation and remaining action catalogs remain #499.
The completed inventory migration and this identity foundation do not hide
their retained limits. #644's unknown cause is not a current closure gate.

Renderer retirement remains #635/#638/#636/#556/#639/#637 after the closed #604
foundation. Physical input is unchanged; the camera uses the physical left stick.
Phase 2 follows base-game gates and live toggles; widescreen #90/#92 remains
hidden preparation pending a separate exposure decision.
