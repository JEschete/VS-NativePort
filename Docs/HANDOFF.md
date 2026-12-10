# Current Handoff

## Current state

Branch: `work/shp-production`. It is intentionally unmerged; the owner will
authorize merging separately. Latest CI-verified revision:
`b8b1a6d475ad1cd5e3916e41d0a754c332ec056a`.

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

The [#540 room-owner slice](https://github.com/JEschete/VS-NativePort/issues/540#issuecomment-7581007971)
is published and CI-verified. Room release and session reset retire captures
and release the native map without consulting reclaimed game-heap bindings.

The [actor-owner slice](https://github.com/JEschete/VS-NativePort/issues/540#issuecomment-7581421117)
is also published and CI-verified. Creation,
retirement, handle invalidation and session reset use that owner; room exit
retains Ashley's state. Borrowed slot views and existing AI-binding generations
remain.

The [scene-owner slice](https://github.com/JEschete/VS-NativePort/issues/540#issuecomment-7582147761)
and corrected native allocation control are published and CI-verified.
Navigation storage can be reused within a scene, but each lifetime has a distinct
generation. Room replacement/release and resets retire scene storage without
freeing borrowed actor records or reading reclaimed component links.

Arena captures now retain their supplied scene owner and generation. Planning,
blocked movement and boss callbacks consume the captured arena; reaction and
lifecycle producers use the scene store. The arena global and module export are
removed. This slice awaits publication and exact-revision CI. Actor and room
capture globals remain; their migration and integrated combat gates are still
required for #540.

The room teardown deliberately retains Ashley's AI state while releasing its
navigation override. Preserve that distinction when giving room resources and
actor resources explicit owners. Existing actor identities and frame-generation
checks are the starting point, not a replacement compatibility pointer table.

The [#556 assessment](https://github.com/JEschete/VS-NativePort/issues/556#issuecomment-7576637792)
found that `FrameDrawList` still depends on ordering-table links and `PageSpace`.
Using that bridge alone cannot satisfy the ending/title retirement gate; a
native render-target/material submission path is prerequisite work.

## Next step

Publish and confirm arena-retirement CI. Continue
#540 with explicit actor/room store-bound capture consumers and global retirement;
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
