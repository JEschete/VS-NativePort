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

The sphere-draw checkpoint of [#495](https://github.com/JEschete/VS-NativePort/issues/495)
follows the [terrain checkpoint](https://github.com/JEschete/VS-NativePort/issues/495#issuecomment-7607140935):
sphere volume center depths and the registered position cursor project through
captured `FrameScratchpad().view_matrix` copies and the shared projection.
No non-test source outside `Gte` now names `LoadV0`/`Rtps`/`StoreSxy2`/`StoreSz3Otz`.
`DrawSphere` still loads the frame view into the GTE for later frame consumers.
Earlier checkpoints cover target wires, bone trails, sphere labels, trails,
Analyze grids, particle renders, weather, the minimap, platform shadows, effect
transforms and camera/dialog anchors.

[#600](https://github.com/JEschete/VS-NativePort/issues/600#issuecomment-7606954026)
is verified and closed: terrain lines reserve through
`Render::ReserveLivePrimitiveWords` and refuse lines that do not fit.

## Next step

Continue #495 with the remaining non-test consumers named by the EC-03 gate
slices (`build\quality\gates.json`): `SpritesLive`, `TargetingLive`,
`GameplayLoopLive`, `ParticleEmitterLive`/`ParticleMotionLive`,
`Plg128CameraLive`, `EndingLive`, `RoomRenderingLive` and the map
drawing/terminal menus, then the shared projection producers. The particle
emitter's rotation handoff needs a coordinated workspace and registered
spawn-entry migration, not an isolated register-write deletion. These slices
alone do not retire EC-03. Do not merge this branch.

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
