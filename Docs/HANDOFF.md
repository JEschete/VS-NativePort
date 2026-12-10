# Current Handoff

## Current state

Branch: `work/shp-production`. It is intentionally unmerged; the owner will
authorize merging separately. Latest CI-verified revision:
`ef7556f68e07200cab789be9c8b75a555c3f0be5`.

[#541](https://github.com/JEschete/VS-NativePort/issues/541#issuecomment-7580666596)
is verified and closed. Hit resolution owns scratch and captured
action inputs. Preview stats bind lazily to per-resolution copies shared by
prerequisites, calculators, effects, injuries and cost; aliases and cached
owners survive callback rebinding. Real execution retains live owners. The
planner validates captures and cleans up readiness without restoring live stats.
Explicit historical snapshot/copy policies remain separate.

The adopted room-spawning path resolves typed archetype bodies, catalog-selected
secondary geometry, texture sources, equipment and animation banks without
rebuilding a ZUD. See the
[#203 checkpoint](https://github.com/JEschete/VS-NativePort/issues/203#issuecomment-7571145819).
The encounter projection cache and absent weapon-attachment state are published;
their remaining acceptance limits are below.

## Work in progress

[AI runtime ownership (#540)](https://github.com/JEschete/VS-NativePort/issues/540)
now covers room storage, identity-keyed actor AI, arena orbit and navigation
overrides. Room replacement/release and resets retire their resources without
reading reclaimed game-heap links. Navigation storage reuse advances its
generation. Room exit retains Ashley's AI but releases its navigation override;
actor removal retires the AI too. Preserve this distinction and the existing
actor/AI-binding generations.

The [room-capture slice](https://github.com/JEschete/VS-NativePort/issues/540#issuecomment-7583304596)
is published and CI-verified. Captures retain the existing `RoomAiRuntime` owner and its
generation. Actor mutation bindings retain that same owner, and fresh contact
operations explicitly capture it. Room-state and arena globals/module exports
are retired; arena captures retain their scene owner and generation. Geometry-only
query frames retain value inputs without a room mutation binding.

The [map-capture slice](https://github.com/JEschete/VS-NativePort/issues/540#issuecomment-7583743062)
is published and CI-verified. Navigation captures read flags, heights, route
tables and bounds from their supplied runtime, independently of other rooms and
later source changes. Flag refresh checks the current owner.
Existing map writer aliases remain separate compatibility debt; actor-state
capture globals and the integrated combat gates remain required for #540.

The [observation-reader slice](https://github.com/JEschete/VS-NativePort/issues/540#issuecomment-7584067905)
is published and CI-verified. Encounter/player observation helpers receive the
owned actor store and resolve current actor identities, ignoring foreign AI
slot aliases after reuse.

The [reaction-delay slice](https://github.com/JEschete/VS-NativePort/issues/540#issuecomment-7584319678)
is published and CI-verified. Writes use the owned store and current identity,
preserving Ashley's exclusion and leaving absent/foreign records untouched.

The [relation-reader slice](https://github.com/JEschete/VS-NativePort/issues/540#issuecomment-7584626230)
is published and CI-verified. Relation initialization, saved/alliance restoration,
linked actors and action reactions receive the owned store without changing
relation, RNG or callback policies.

Target-perception capture now accepts an explicit actor store for published
identities. Caller-managed actors use their frame's explicit records instead of
global AI aliases. Captured values survive source retirement; native model and
identity isolation remain intact. This slice awaits publication and CI.
Combat presentation and the remaining AI-module readers/captures still need
migration before retiring `actorAiStates`.

The [#556 assessment](https://github.com/JEschete/VS-NativePort/issues/556#issuecomment-7576637792)
found that `FrameDrawList` still depends on ordering-table links and `PageSpace`.
Using that bridge alone cannot satisfy the ending/title retirement gate; a
native render-target/material submission path is prerequisite work.

## Next step

Publish and confirm perception-capture CI. Continue
#540 with explicit actor store-bound capture consumers and global retirement;
run the shared regression/combat gates at that package boundary before closure.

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
