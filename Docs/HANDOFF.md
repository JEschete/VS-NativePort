# Current Handoff

## Current state

Branch: `work/shp-production`. It is intentionally unmerged; the owner will
authorize merging separately. Latest CI-verified revision:
`7c08bd76c1f2e5172e16f33c11d018a04cc9aa08`.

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

Room/map captures and mutation bindings retain the supplied `RoomAiRuntime`
and its generation; arena captures retain their scene owner and generation.
Flags, heights, routes and bounds are copied from owned storage, and refreshes
check the captured owner. Room-state and arena globals/exports are retired.
Geometry-only queries remain value-only; map writer aliases remain separate debt.

Encounter/player observations, reaction-delay writes and relation/alliance/link
adapters use the identity-keyed actor store. The
[perception-capture checkpoint](https://github.com/JEschete/VS-NativePort/issues/540#issuecomment-7584900520)
is published and CI-verified, including its source-control repair. Published
identities use the supplied actor store; caller-managed actors use explicit
frame records. Captured shapes survive source retirement without borrowing
another owner's records.

[Vertical movement writes](https://github.com/JEschete/VS-NativePort/issues/540#issuecomment-7585165028)
are published and CI-verified, resolving owned AI by current identity. Captured
planning and combat records share the same field-application helper; the
signed maximum/byte-packing policy is unchanged.

[Navigation adapters](https://github.com/JEschete/VS-NativePort/issues/540#issuecomment-7585374028)
are published and CI-verified. They receive the owned actor store; canonical
identities preserve the mismatched-actor refusal. Foreign AI aliases cannot
supply state or redirect routes. Native fixtures own their AI, and the
missing-map refusal removes the actual runtime map.

[Engagement entries](https://github.com/JEschete/VS-NativePort/issues/540#issuecomment-7585571328)
are published and CI-verified. By-ID disengagement and identity-based unlink
resolve owned AI; the unused global-reading list adapter is removed. Captured
list/pose rules are unchanged.

[Creation/cleanup adapters](https://github.com/JEschete/VS-NativePort/issues/540#issuecomment-7585728539)
are published and CI-verified. They receive the actor store. Creation admission
checks the owner and real AI binding, not a foreign slot alias. Cleanup reads
captured actor bindings; unused frameless fallbacks are removed.

[Combat presentation](https://github.com/JEschete/VS-NativePort/issues/540#issuecomment-7585990904)
is published and CI-verified. It checks owned AI against the native binding,
ignoring compatibility aliases while refusing genuine binding/model
replacements. Native combat fixtures test successors without reading retired
records.

Roster target captures and refreshes now receive the actor store and explicit
frame. Native entries require matching ownership and captured AI generation;
unbound query records remain caller-managed. Roster order, actor bindings and
conditions stay separate from refreshed AI fields. Dependent native geometry,
frame-stage and settings fixtures now own their records; missing-AI route
tests retire the actual AI owner. This slice awaits publication and CI.
Native actor-binding capture and compatibility publication/clearing remain
before `actorAiStates` retirement.

The [#556 assessment](https://github.com/JEschete/VS-NativePort/issues/556#issuecomment-7576637792)
found that `FrameDrawList` still depends on ordering-table links and `PageSpace`.
Using that bridge alone cannot satisfy the ending/title retirement gate; a
native render-target/material submission path is prerequisite work.

## Next step

Publish and confirm roster/target-capture CI. Continue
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
