# Current Handoff

## Current state

Branch: `work/shp-production`. It is intentionally unmerged; the owner will
authorize merging separately. Latest CI-verified revision:
`c7edab4b7055ce3ac9ed40bb305afaf6e3c86e86`.

[#541](https://github.com/JEschete/VS-NativePort/issues/541#issuecomment-7580666596)
is verified and closed. Hit resolution owns scratch and captured action inputs;
lazy preview copies preserve aliases across callbacks, while execution keeps live
owners. Explicit historical snapshot/copy policies remain separate.

The adopted room-spawning path resolves typed archetype bodies, catalog-selected
secondary geometry, textures, equipment and animation banks without rebuilding a
ZUD. See the
[#203 checkpoint](https://github.com/JEschete/VS-NativePort/issues/203#issuecomment-7571145819).
The encounter projection cache and absent weapon-attachment state are published;
their remaining acceptance limits are below.

## Work in progress

[AI runtime ownership (#540)](https://github.com/JEschete/VS-NativePort/issues/540)
covers identity-keyed actor AI, room storage, arena orbit and navigation overrides.
Room replacement/release and resets retire resources without reading reclaimed
game-heap links. Navigation storage reuse advances its generation. Room exit
retains Ashley's AI but releases its override; actor removal retires AI too.
Preserve this distinction and the actor/AI-binding generations.

Room/map and arena captures retain their supplied owners and generations. Room
and arena globals/exports are retired. Geometry-only queries remain value-only;
map writer aliases remain separate debt. Encounter/player observations,
reaction-delay writes, relations, perception, movement, navigation, engagement,
creation/cleanup and combat presentation resolve owned AI.

[Roster/target capture](https://github.com/JEschete/VS-NativePort/issues/540#issuecomment-7586408366)
is published and CI-verified. Native entries require matching ownership and
captured AI generation; unbound query records remain caller-managed. Roster
order, actor bindings and conditions stay separate from refreshed AI fields.
Native fixtures own their records, test successors without reading retired
records, and retire actual ownership for missing-AI cases.

[Native actor-binding capture](https://github.com/JEschete/VS-NativePort/issues/540#issuecomment-7587420123)
is published and CI-verified, including its evidence-name repairs. It receives
the store through query capture, working-state caching and maintained callers.
It preserves explicit caller-managed records, requires native bindings to match
the supplied store, and never converts a retired bound pointer into a
caller-managed record.

The final compatibility array and module export are removed in the worktree.
Tests resolve actual owners or supply caller-managed frame records instead of
publishing aliases. Room release retains genuinely owned AI; module-address
coverage includes all three retired storage exports. The integrated gate found
and corrected a
[resume fixture ownership gap](https://github.com/JEschete/VS-NativePort/issues/540#issuecomment-7587167372).
Full regression and full-prologue verification passed. Publication and
exact-revision CI remain before closure.

The [#556 assessment](https://github.com/JEschete/VS-NativePort/issues/556#issuecomment-7576637792)
found that `FrameDrawList` still depends on ordering-table links and `PageSpace`.
Using that bridge alone cannot satisfy ending/title retirement; a native
render-target/material submission path is prerequisite work.

## Next step

Publish the compatibility retirement and confirm exact-revision CI before
closing #540, then continue with the remaining ownership/adoption work.

The separate `easy/closures` branch contains #558 and is not an ancestor here.
This branch's Continue picker starts on slot 1, so its ending route retains
Down. Reconcile the route only when integration is authorized.

## Open limits

- [#566](https://github.com/JEschete/VS-NativePort/issues/566#issuecomment-7574971775)
  still needs matched-state MAP172 visibility/transform evidence. Its typed
  attachment-state repair does not establish the correct shot.
- [#562](https://github.com/JEschete/VS-NativePort/issues/562#issuecomment-7574513949)
  stays open for cold rebuild cost and literal whole-manifest equality.
- #203 remains open for semantic authoring, native edits beyond legacy limits,
  reference poses/attachments/targeting/shading, remaining compatibility callers
  and the shared #205-#207 inspector/playback checkpoint. #204 remains the next
  broad equipment adoption handoff.
- Borrowed textures still name an original numeric source. Secondary geometry
  is catalog-selected, but its compatibility model number is still
  `template.model_id + 1`.
- [#593](https://github.com/JEschete/VS-NativePort/issues/593): native enemy
  definitions still encounter inherited live actor field/range limits.
- Opening data validates the complete enemy graph per process. The CombatLab
  catalog still reads original ZND records as an import source.
- Persistent state, score and entry records remain bridged for other consumers;
  #557 does not complete the unified `GameState` migration.
