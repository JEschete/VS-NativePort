# Current Handoff

## Current state

Branch: `main`. Latest implementation: `2655a3778a40e39930e4946f5fbeb29f8962eb0d`.
The owner merged `work/shp-production` in #601. The obsolete worktrees are
removed; their uncommitted sources and patches are retained locally in
`D:\Dev\NativePort\worktree-recovery-20261211`, with unmerged heads kept under
`refs/archive/worktrees/20261211/`. The current checkout's unrelated generated
project edits remain untouched.

The ending route opens Continue on the newest save and no longer presses Down.
Ending results use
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

EC-03 is retired ([#495](https://github.com/JEschete/VS-NativePort/issues/495#issuecomment-7620279598)):
`Core/Gte.hpp` and `Gte.cpp` are deleted. Callers pass explicit transforms and
projections to `Core/Math/Projection.hpp`, and the frame projection lives in
`Render::LiveFrameProjection`. Tests compute expected values through
`TestSupport/LiveProjection.hpp`. All 25 EC-03 slices measure 0 old-bridge
consumers, and the libgte rows the bridge backed are `[x]` in the SDK ledger.

## Work in progress

[#203's encyclopedia-preview adoption](https://github.com/JEschete/VS-NativePort/issues/203#issuecomment-7625908269)
is published. The live producer resolves typed archetype, companion, texture
and animation definitions before publication; the existing owned queue binds
them without rebuilding ZUD/SHP/WEP/SEQ bytes. The explicit compatibility-host
path and its byte-source ownership fixtures remain. The issue checkpoint records
the verification and exact-revision CI status, including the derived-summary
correction. No broader format or bridge retirement is claimed.

## Next step

Continue the shared #203/#204 character/equipment adoption in
[#217](https://github.com/JEschete/VS-NativePort/issues/217) order without treating
an adoption checkpoint as whole-issue completion. Ordinary scripted SHP loads
still resolve through `LoadConvertedModel`; trace their native resolution,
shared-texture and load-staging contracts before the next bounded change.

## Open limits

- [#566](https://github.com/JEschete/VS-NativePort/issues/566#issuecomment-7589602345)
  still needs matched-state MAP172 visibility/transform evidence. The extended
  controller route yielded D'tok shots, not the target shot. The isolated
  DuckStation file dialog could not be observed through the UI engine; that
  process was stopped, with no reference game started. Installed settings and
  the external BIOS were not changed.
- [#562](https://github.com/JEschete/VS-NativePort/issues/562#issuecomment-7574513949)
  stays open for cold rebuild cost and literal whole-manifest equality.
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
