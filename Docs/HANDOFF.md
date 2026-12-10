# Current Handoff

## Current state

Branch: `work/shp-production`. It is intentionally unmerged; the owner will
authorize merging separately. CI-verified base of the current SFX checkpoint:
`e8fdf744eccfc649fe5afb4d3031bb60a8f91649`.

[#541](https://github.com/JEschete/VS-NativePort/issues/541#issuecomment-7580666596)
is verified and closed. Hit resolution owns scratch and captured action inputs;
lazy preview copies preserve aliases across callbacks, while execution keeps live
owners. Explicit historical snapshot/copy policies remain separate.

[AI runtime ownership (#540)](https://github.com/JEschete/VS-NativePort/issues/540#issuecomment-7589130629)
is verified and closed. Identity-keyed actor AI, room storage, arena orbit and
navigation overrides have explicit owners. All three storage globals and module
exports are retired. Room exit retains Ashley's AI but releases its override;
actor removal retires AI too. Captures retain owner and generation checks.
Explicit unbound frame records remain caller-managed, never fallbacks for
retired native bindings.

The adopted room-spawning path resolves typed archetype bodies, catalog-selected
secondary geometry, textures, equipment and animation banks without rebuilding a
ZUD. See the
[#203 checkpoint](https://github.com/JEschete/VS-NativePort/issues/203#issuecomment-7571145819).
The encounter projection cache and absent weapon-attachment state are published;
their remaining acceptance limits are below.

## Work in progress

[Remaining explicit transforms (#495)](https://github.com/JEschete/VS-NativePort/issues/495)
is the next bounded migration. World SFX now project through the existing native
math kernel with a frame transform and per-request projection snapshot. Focused
tests preserve pan/attenuation and show that another transform and its results
remain untouched, including repeated calls with a changed camera. The shared
projection producer and other register consumers remain; this is not EC-03
retirement. Publication and verification status belong on the issue.

The [#556 assessment](https://github.com/JEschete/VS-NativePort/issues/556#issuecomment-7576637792)
found that `FrameDrawList` still depends on ordering-table links and `PageSpace`.
Using that bridge alone cannot satisfy ending/title retirement; a native
render-target/material submission path is prerequisite work.

## Next step

Publish the verified SFX slice with its remaining replay limit, confirm
exact-revision CI, and continue the next explicit-transform consumer.
Do not repeat #540's completed broad validation for this local projection change.

The separate `easy/closures` branch contains #558 and is not an ancestor here.
This branch's Continue picker starts on slot 1, so its ending route retains
Down. Reconcile the route only when integration is authorized.

## Open limits

- [#566](https://github.com/JEschete/VS-NativePort/issues/566#issuecomment-7589602345)
  still needs matched-state MAP172 visibility/transform evidence. Its typed
  attachment-state repair does not establish the correct shot. The extended
  controller route yielded D'tok shots, not the target shot. The isolated
  DuckStation file dialog could not be observed through the UI engine; that
  process was stopped, with no reference game started. Installed settings and
  the external BIOS were not changed.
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
