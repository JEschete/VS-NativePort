# Current Handoff

## Current state

Branch: `work/shp-production`. It is intentionally unmerged; the owner will
authorize merging separately. CI-verified revision:
`30c6cf41028ddca57fea0eebf282187e6dcf914c`.

Boot/title flags are session-owned and clear-save offers own immutable
committed inputs. [#557](https://github.com/JEschete/VS-NativePort/issues/557#issuecomment-7576575387)
is verified and closed. Its shared text-reader quality repair
[#597](https://github.com/JEschete/VS-NativePort/issues/597#issuecomment-7576572651)
and ending replay maintenance
[#598](https://github.com/JEschete/VS-NativePort/issues/598#issuecomment-7576572606)
are also closed.

The adopted room-spawning path resolves typed archetype bodies, catalog-selected
secondary geometry, texture sources, equipment and animation banks without
rebuilding a ZUD. See the
[#203 checkpoint](https://github.com/JEschete/VS-NativePort/issues/203#issuecomment-7571145819).
The encounter projection cache and absent weapon-attachment state are published;
their remaining acceptance limits are below.

## Work in progress

The [#541 scratch checkpoint](https://github.com/JEschete/VS-NativePort/issues/541#issuecomment-7577507172)
is CI-verified. Hit/stat/effect dispatch passes resolution-owned scratch and no
longer exports the three shared values.

The next slice captures queue and selected-action amounts, effect, affinity,
type and cost once, sharing them through preview, resolution and calculators.
Framed previews remain stable after live selection changes or disappears;
unused invalid selected definitions retain their lazy validation. This slice
is locally verified and pending exact-revision CI. Preview actors still borrow
live stats and the planner's stats restore remains.

The [#556 assessment](https://github.com/JEschete/VS-NativePort/issues/556#issuecomment-7576637792)
found that `FrameDrawList` still depends on ordering-table links and `PageSpace`.
Using that bridge alone cannot satisfy the ending/title retirement gate; a
native render-target/material submission path is prerequisite work.

## Next step

Confirm the captured-input checkpoint's CI, then bind preview actors to owned
stats. Preserve explicit carry-over and frame captures.
#541 closure requires its full Debug/Release regression and full-prologue combat
evidence, not just scratch ownership.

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
