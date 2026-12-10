# Current Handoff

## Current state

Branch: `work/shp-production`. It is intentionally unmerged; the owner will
authorize merging separately. CI-verified base of the current effect-image checkpoint:
`80e42f7047e4550c336330bf3e356f4c86169977`.

The [hit-resolution ownership work (#541)](https://github.com/JEschete/VS-NativePort/issues/541#issuecomment-7580666596)
and [AI runtime ownership work (#540)](https://github.com/JEschete/VS-NativePort/issues/540#issuecomment-7589130629)
are verified and closed. Explicit historical snapshot/copy policies remain
separate from live ownership.

The adopted room-spawning path resolves typed archetype bodies, catalog-selected
secondary geometry, textures, equipment and animation banks without rebuilding a
ZUD. See the
[#203 checkpoint](https://github.com/JEschete/VS-NativePort/issues/203#issuecomment-7571145819).

## Work in progress

[Overlay storage retirement (#488)](https://github.com/JEschete/VS-NativePort/issues/488)
is the active migration. Its pending-read prerequisite,
[#599](https://github.com/JEschete/VS-NativePort/issues/599#issuecomment-7590915654),
is published, CI-verified and closed.

The [screen-image checkpoint](https://github.com/JEschete/VS-NativePort/issues/488#issuecomment-7591570846),
[menu checkpoint](https://github.com/JEschete/VS-NativePort/issues/488#issuecomment-7592471511)
and [module checkpoint](https://github.com/JEschete/VS-NativePort/issues/488#issuecomment-7593223887)
are published and CI-verified. Images own file-sized bytes and generation-checked
reads. Main and submenu images are separate; background reads are bounded.
BATTLE and INITBTL reads own their transport bytes through completion or fiber
unwind, without slot-number selection.

The current effect-image checkpoint replaces the purge/plugin slot with owned
storage and the mirrored loader globals with one authoritative typed state.
`Content::DiscReadLease` shares request ownership between these loaders and
`DiscImage`. Cleanup cancels matching generations and destination writes before
freeing storage, including a fallback that has not returned a handle. Package
allocations remain visible to abandonment while a blocking read yields.
The [effect investigation](https://github.com/JEschete/VS-NativePort/issues/488#issuecomment-7593390593)
records the reproduced failures.

## Next step

Finish verification and publication of the effect checkpoint, then continue #488
with the audio sequence bounds and slot-table export. Trace legitimate audio
producers before removing the arena fallback; picture equality alone does not
establish audio correctness. Retire the arena and EC-05 rows only after their
remaining consumers are gone. Full regression and broader effect/menu/room
comparisons remain acceptance gates for the complete migration.

The separate `easy/closures` branch contains #558 and is not an ancestor here.
This branch's Continue picker starts on slot 1, so its ending route retains
Down. Reconcile the route only when integration is authorized.

## Open limits

- [#566](https://github.com/JEschete/VS-NativePort/issues/566#issuecomment-7589602345)
  still needs matched-state MAP172 visibility/transform evidence. The extended
  controller route yielded D'tok shots, not the target shot. The isolated
  DuckStation file dialog could not be observed through the UI engine; that
  process was stopped, with no reference game started. Installed settings and
  the external BIOS were not changed.
- [#562](https://github.com/JEschete/VS-NativePort/issues/562#issuecomment-7574513949)
  stays open for cold rebuild cost and literal whole-manifest equality.
- [#495](https://github.com/JEschete/VS-NativePort/issues/495) remains open after
  its [world-SFX](https://github.com/JEschete/VS-NativePort/issues/495#issuecomment-7589934149)
  and [feedback](https://github.com/JEschete/VS-NativePort/issues/495#issuecomment-7590446828)
  checkpoints. Gameplay-loop register loads and projection publication through
  the shared bridge remain; this is not EC-03 retirement.
- [#556](https://github.com/JEschete/VS-NativePort/issues/556#issuecomment-7576637792)
  needs native render-target/material submission. `FrameDrawList` still depends
  on ordering-table links and `PageSpace`.
- #203 remains open for semantic authoring, native edits beyond legacy limits,
  reference poses/attachments/targeting/shading, compatibility callers and the
  shared #205-#207 inspector/playback checkpoint. #204 is the next broad equipment
  adoption handoff.
- Borrowed textures still name an original numeric source. Secondary geometry
  is catalog-selected, but its compatibility model number remains
  `template.model_id + 1`.
- [#593](https://github.com/JEschete/VS-NativePort/issues/593): native enemy
  definitions still encounter inherited live actor field/range limits.
- Opening data validates the complete enemy graph per process. The CombatLab
  catalog still reads original ZND records as an import source.
- Persistent state, score and entry records remain bridged for other consumers;
  #557 does not complete the unified `GameState` migration.
