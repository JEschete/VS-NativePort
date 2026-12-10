# Current Handoff

## Current state

Branch: `work/shp-production`. It is intentionally unmerged; the owner will
authorize merging separately. Latest CI-verified revision:
`09c18750f3350132ef481486568a2266d6049e9c`.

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

Arena orbit and navigation overrides now have a scene owner. Override backing
storage can be reused within a scene, but each use has a distinct generation;
stale captures and retirement requests cannot reach its successor. Arena
captures also retain a generation. Room replacement/release and resets retire
scene storage without freeing borrowed actor records or reading reclaimed
component links. The scene-owner slice is published and passes focused
Debug/Release tests. Its [CI allocation control](https://github.com/JEschete/VS-NativePort/issues/540#issuecomment-7582033815)
still expected the retired heap path; that control now checks native record
construction. Exact-revision CI for the correction remains to be confirmed.
Explicit store-bound producers and global retirement remain open.

The room teardown deliberately retains Ashley's AI state while releasing its
navigation override. Preserve that distinction when giving room resources and
actor resources explicit owners. Existing actor identities and frame-generation
checks are the starting point, not a replacement compatibility pointer table.

The [#556 assessment](https://github.com/JEschete/VS-NativePort/issues/556#issuecomment-7576637792)
found that `FrameDrawList` still depends on ordering-table links and `PageSpace`.
Using that bridge alone cannot satisfy the ending/title retirement gate; a
native render-target/material submission path is prerequisite work.

## Next step

Confirm corrected scene-owner CI. Continue
#540 with explicit store-bound capture consumers and global retirement;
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
