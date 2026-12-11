# Current Handoff

## Current state

Branch: `work/shp-production`. It is intentionally not merged into `main`; the
owner will authorize that separately. On owner request it now contains `main`
through the [`easy/closures` merge](https://github.com/JEschete/VS-NativePort/issues/558#issuecomment-7605477443)
(#558 with #552, #554, #570 and #588). Its ending route therefore opens Continue
on the newest save and no longer presses Down. Ending results use
`ending-results-csv` v2, so existing data needs
`VS.Extract.exe ending-results Native\data --force` once.

The [hit-resolution ownership work (#541)](https://github.com/JEschete/VS-NativePort/issues/541#issuecomment-7580666596)
and [AI runtime ownership work (#540)](https://github.com/JEschete/VS-NativePort/issues/540#issuecomment-7589130629)
are verified and closed. Explicit historical snapshot/copy policies remain
separate from live ownership.

The adopted room-spawning path resolves typed archetype bodies, catalog-selected
secondary geometry, textures, equipment and animation banks without rebuilding a
ZUD. See the
[#203 checkpoint](https://github.com/JEschete/VS-NativePort/issues/203#issuecomment-7571145819).

The [overlay storage retirement (#488)](https://github.com/JEschete/VS-NativePort/issues/488#issuecomment-7595156878)
and its [pending-read prerequisite (#599)](https://github.com/JEschete/VS-NativePort/issues/599#issuecomment-7590915654)
are verified and closed. EC-05 is retired: module, menu, screen and effect images
own their bytes and generation-checked reads; the arena, slot export and audio
bounds fallback are gone. The importer retains only its file-offset rule.

## Work in progress

The frame-view retirement checkpoint of [#495](https://github.com/JEschete/VS-NativePort/issues/495)
follows the [dead-register-write checkpoint](https://github.com/JEschete/VS-NativePort/issues/495#issuecomment-7609242922).
On owner decision the frame-view load F04193 (`Render::LoadFrameViewMatrix`
and its live binding) is retired: no non-test code reads the rotation or
translation registers, so the map screen release and the sphere cursor update
no longer load the view, and the sphere draw's hook becomes
`CaptureFrameView`, which only captures the view and projection. Non-test
users of `SetRotMatrix`, `SetTransMatrix` and `LoadLiveFrameViewMatrix` are now
only the GTE bridge's header and source. Earlier checkpoints cover the map
camera, particle spawns, the staff roll, sphere draws, terrain, target wires,
bone trails, sphere labels, trails, Analyze grids, particle renders, weather,
the minimap, platform shadows, effect transforms and camera/dialog anchors.

## Next step

Move the shared projection producers to typed state. `SetGeomOffset` and
`SetGeomScreen` are called from `GameplayLoopLive`, `DisplayControlLive`,
`CameraViewLive`, `TitleMenuLive` and `EndingLive`;
`SetLiveProjectionScreenOffset` from `MapTerminalLive`, `MapDrawingLive`,
`GazetteTerminalLive` and `GazetteCameraLive`. Twenty-four live sources read
them back through `Core::Gte::SharedProjection()`. These slices alone do
not retire EC-03. Do not merge this branch.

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
  checkpoints. Projection publication through the shared bridge remains; this
  is not EC-03 retirement.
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
