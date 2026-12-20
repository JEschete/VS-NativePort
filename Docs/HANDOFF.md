# Current Handoff

## Code checkpoint

`dbb513114` is the final slice of
[#499](https://github.com/JEschete/VS-NativePort/issues/499) (gameplay CSV
catalogs). Equipment parts carry their semantic item definition and kind;
original item numbers are import mappings only. Authored enemy loadouts can name
native-only blades and grips, and saves validate definition, kind and mappings.
[Item contract](pipeline/ITEM_DEFINITIONS.md).

#499 is closed with a criterion-by-criterion disposition on the issue. Every
gameplay table is a CSV catalog with a schema, round trip, diagnostics and layer
support. Its unmet gates moved, unweakened, into three focused issues:

- [#646](https://github.com/JEschete/VS-NativePort/issues/646): action unlocks
  and learning progress keyed by semantic action identity (prerequisite for #647).
- [#647](https://github.com/JEschete/VS-NativePort/issues/647): retire
  EC-04-T-ACTION; battle reads native action rules directly. Carries the action
  damage controller check, an edited status rule in combat and the action
  narrow-field classification.
- [#648](https://github.com/JEschete/VS-NativePort/issues/648): present, use and
  equip native-only items by semantic identity. Carries item names/help, the
  remaining numeric item bindings, appearance (EC-04-T-WEP), one shared item
  definition and the item hazard rows.

[#645](https://github.com/JEschete/VS-NativePort/issues/645) (callback cleanup)
and [#590](https://github.com/JEschete/VS-NativePort/issues/590) (regression
runner configuration) are fixed and closed.

## Next step

Start #646. Mutable action unlocks span abilities/rewards, menus, diagnostics,
encounter setup, ending scores, script unlocks, title-menu defaults and
native/card saves. Separate them from immutable rules with capture, apply,
rollback and persisted identities intact. The 256-entry learned-action limit
and byte/halfword action numbers are the boundary to replace; card saves keep
their fixed layout through an explicit codec that refuses unrepresentable
actions. Then #647 retires the action-table bridge
([remaining readers](pipeline/GAMEPLAY_CATALOGS.md#47-native-actions-499)).

#648 is independent of #646/#647. Native item names/help must use the native
text/catalog infrastructure: menu rows draw at overlay bucket 2, and the queued
text helper is topmost and still uses compatibility packets. Preserve ordering,
animation, palette, scrolling, cancellation, repeat entry and teardown at the
NativeRenderer destination (coordinate with #636) rather than extending
PageSpace.

After these, follow the approved order: #500, #501, #502, #498, applying #520
throughout.

## Recurrence watch and open limits

[#644 remains owner-closed as unreproduced](https://github.com/JEschete/VS-NativePort/issues/644#issuecomment-7870821166),
not causally fixed. Inspect retained failure command/status/XML/console before
retrying; reopen it on an actual heap recurrence. The retained sanitizer image
predates these catalog changes and is not current-source verification.

Do not repeat the unchanged Debug corpus timeout: normal regression checks use
the requested configuration for non-corpus tests and replays and Release for
corpus preservation, so a Debug gate needs both builds.

Renderer retirement remains #635/#638/#636/#556/#639/#637 after #604.
Physical input is unchanged; the camera uses the physical left stick. Phase 2
follows base-game acceptance and live toggles. Widescreen #90/#92 remains hidden
preparation pending a separate exposure decision.
