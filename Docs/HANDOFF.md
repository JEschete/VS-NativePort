# Current Handoff

## Code checkpoint

`2b7894f81` publishes native item-name data under
[#499](https://github.com/JEschete/VS-NativePort/issues/499), following the
optional import-identity foundation. Definitions refer to shared native text;
the version-3 converter preserves authored tables, other text contributors and
original import bytes. DataStore validates merged and cached references.
[Item definition contract](pipeline/ITEM_DEFINITIONS.md).

## Work in progress

The data/import milestone is verified locally, including the real-data upgrade,
repeat-generation stability and a stock load/equipment controller control.
Publication and exact-revision CI evidence belong on #499, not here.

**#499 remains open.** Runtime names/help, remaining item-use/equipment/enemy
bindings and the fixed action/category bridge are not retired. The name-data
milestone does not establish complete authored-item playability.

The current menu row draws at overlay bucket 2. The existing queued native-text
helper draws after the whole ordering walk and still uses the compatibility
packet backend. It is not a drop-in native item-row renderer: preserve relative
ordering, animation, palette, scrolling, cancellation, repeat entry and teardown
while moving presentation to NativeRenderer.

## Next step

Continue the native item presentation/action gates in #499. Do not invent import
numbers, repack native strings for the old parser, or extend PageSpace as the
destination. Reuse shared text/catalog and native renderer ownership. Complete
the remaining preservation, layered authoring, cold-read and actual-controller
acceptance before closing the issue, then follow the approved completion order.

[#542 is closed](https://github.com/JEschete/VS-NativePort/issues/542#issuecomment-7870834220),
as are #489 and the coupled #640/#641/#642/#643 repairs. Preserve their native
inventory, material, recipe, policy and save contracts; no baseline or expected
output has been weakened.

## Recurrence watch

[#644 remains owner-closed as unreproduced](https://github.com/JEschete/VS-NativePort/issues/644#issuecomment-7870821166),
not causally fixed. Inspect retained native failure diagnostics before rerunning;
reopen it on recurrence with revision, partition, seed/test, status and stack.
The retained sanitizer image predates the item-identity/name changes and is not
current-source verification. Do not repeat unchanged wide matrices without a
new observation or invent a causal fix.

## Open limits

Renderer retirement remains #635/#638/#636/#556/#639/#637 after the closed #604
foundation; shared groundwork needed by an earlier consumer must preserve these
family-wide gates. Physical input is unchanged; the camera uses the physical
left stick. Phase 2 follows base-game gates and live toggles; widescreen #90/#92
remains hidden preparation pending a separate exposure decision.
