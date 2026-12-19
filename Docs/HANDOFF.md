# Current Handoff

## Code checkpoint

`be7a8c8a9` moves live action targeting geometry, cancelled target selection and
hit-reaction category decisions onto immutable layered `ActionRule` definitions
under [#499](https://github.com/JEschete/VS-NativePort/issues/499).
Missing native rules refuse rather than falling back to rebuilt records.

This follows the optional item import-identity foundation and native item-name
data. Names are shared text references; the version-3 item converter preserves
authored tables, foreign text contributors and original import bytes.
[Item contract](pipeline/ITEM_DEFINITIONS.md);
[remaining action bridge](pipeline/GAMEPLAY_CATALOGS.md#47-native-actions-499).

## Current state

The current Debug/Release hosts and focused checks pass. The complete gameplay
gate passes with unchanged test floors and replay baselines. Its initial coupled
AI fixture failures were corrected at their data producers, not by changing
expected behavior. Evidence and exact-revision CI status belong on #499.

[#590](https://github.com/JEschete/VS-NativePort/issues/590) is repaired in
`2d8259dc9`: normal regression checks use the requested configuration for
non-corpus tests and replays, and Release for corpus preservation. Both builds
are required for a Debug gate. Timeouts, test coverage and failure retention are
unchanged; do not repeat the unchanged Debug corpus timeout.

**#499 remains open.** Cost, hit-dispatch, AI, presentation and mutable-unlock
consumers still use the action-table bridge. Action/category domains, native
item presentation and remaining equipment/item-use bindings still need migration.

## Next step

Continue #499, preserving the already completed inventory/material/recipe work
from [#542](https://github.com/JEschete/VS-NativePort/issues/542).
Native-only items are owned and saved, but loadout construction still explicitly
requires an import alias. EquipmentPart carries native material identity, not
item identity; its presence/kind readers still use the numeric item field.
Migrate that identity through construction, consumers and boundaries together;
do not just remove the refusal or invent a zero alias.

Native item names/help must use the native text/catalog infrastructure. Menu
rows draw at overlay bucket 2; the existing queued text helper is topmost and
still uses compatibility packets. Preserve ordering, animation, palette,
scrolling, cancellation, repeat entry and teardown at the NativeRenderer
destination rather than extending PageSpace as the destination.

Mutable action unlocks also span abilities/rewards, menus, diagnostics, encounter
setup, ending scores and native/card saves. Separate them from immutable rules
with their capture/apply/rollback and persisted identities intact before
retiring the remaining bridge. No complete authored-item/action playability or
issue-wide authoring acceptance is claimed yet.

## Recurrence watch and open limits

[#644 remains owner-closed as unreproduced](https://github.com/JEschete/VS-NativePort/issues/644#issuecomment-7870821166),
not causally fixed. Inspect retained failure command/status/XML/console before
retrying; reopen it on an actual heap recurrence. The retained sanitizer image
predates these catalog changes and is not current-source verification.

Renderer retirement remains #635/#638/#636/#556/#639/#637 after #604.
Physical input is unchanged; the camera uses the physical left stick. Follow the
approved completion order after #499; apply #520 throughout. Phase 2 follows
base-game acceptance and live toggles. Widescreen #90/#92 remains hidden
preparation pending a separate exposure decision.
