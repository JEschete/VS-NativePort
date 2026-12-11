# Current Handoff

## Current state

Branch: `main`. Verified runtime revision:
`0817f70d8d9c9fb594f928f96768106dd4b43609`
(latest implementation `d68b40f83a8dca159838615b515ee69baf177ec6`).
Publication and exact-revision CI evidence belong on
[#203](https://github.com/JEschete/VS-NativePort/issues/203) and the
[#204 equipment checkpoint](https://github.com/JEschete/VS-NativePort/issues/204#issuecomment-7628487872).

The owner merged `work/shp-production` in #601. Only the primary worktree
remains. Removed worktrees' uncommitted sources and patches are retained in
`D:\Dev\NativePort\worktree-recovery-20261211`; unmerged heads remain under
`refs/archive/worktrees/20261211/`. The current checkout's unrelated generated
solution/tool-project edits are preserved.

EC-03 is retired
([#495](https://github.com/JEschete/VS-NativePort/issues/495#issuecomment-7620279598)).
Transforms and projection use typed math and `Render::LiveFrameProjection`,
not a GTE register bridge. EC-05 overlay storage is also retired
([#488](https://github.com/JEschete/VS-NativePort/issues/488#issuecomment-7595156878)).

## Current asset milestone

Actual equipment replacement now has controller-driven verification: one-handed
and two-handed weapons, shield exclusion/restoration, material selection, field
attachments and repeated menu entry. An isolated native palette edit changes the
equipped blade without changing item statistics or repacking WEP. This establishes
#204's production adoption checkpoint, not whole-format completion.

Ordinary model-load requests resolve registered native body and texture
definitions. Body-associated common/battle and special banks use the retained
model's stable references, preserving sequence staging and Ashley's material
follow-up. Shared-resource menu clones retain the native body and current
texture snapshot, including a texture-only reload.

Catalog room spawning and the
[encyclopedia preview](https://github.com/JEschete/VS-NativePort/issues/203#issuecomment-7625908269)
already submit owned body, companion, equipment and animation definitions.
Native resolution errors never select a reconstructed-file fallback. Explicit
compatibility hosts and file/parser paths remain separate migration debt.

## Next step

Continue with [#205](https://github.com/JEschete/VS-NativePort/issues/205):
trace the remaining material-model/shared bank selection paths against the
retained native body and exact-tick playback contracts. Ordinary common/battle
and special banks already use stable native references. Preserve real action
timing and actor isolation while removing the remaining producers, and keep
ESQ/ETM work in the shared integration checkpoint. Follow
[#217](https://github.com/JEschete/VS-NativePort/issues/217)'s integration order;
an adoption checkpoint is not whole-issue completion.

## Open limits

- #203/#204 remain open for semantic authoring, native edits beyond legacy
  limits, editor interoperability and matched-reference poses, attachments,
  targeting and shading. The shared #205-#207 inspector/playback checkpoint
  remains open.
- Blender re-export strips required weapon `asset.extras.vs` even with extras
  and custom attributes enabled; native validation correctly refuses it.
  Do not weaken validation or graft metadata onto changed topology as a shortcut.
  Authored palette previews also lack a native refresh operation; forced
  conversion reimports original data rather than refreshing authored edits.
- Material-model selection, material/shared animation work, ESQ and ETM still
  have compatibility paths. This milestone does not retire EC-04-T-SHP/SEQ.
- Borrowed textures still name an original numeric source. Secondary geometry
  is catalog-selected, but its compatibility model number remains
  `template.model_id + 1`.
- [#593](https://github.com/JEschete/VS-NativePort/issues/593): native enemy
  definitions still encounter inherited live actor field/range limits.
- [#566](https://github.com/JEschete/VS-NativePort/issues/566#issuecomment-7589602345)
  needs matched-state MAP172 visibility/transform evidence. The earlier
  controller route reached D'tok shots, not the target shot; the isolated
  reference emulator dialog could not be observed through the UI engine.
- [#562](https://github.com/JEschete/VS-NativePort/issues/562#issuecomment-7574513949)
  remains open for cold rebuild cost and literal whole-manifest equality.
- [#556](https://github.com/JEschete/VS-NativePort/issues/556#issuecomment-7576637792)
  needs native render-target/material submission; `FrameDrawList` still uses
  ordering-table links and `PageSpace`.
- Opening data validates the complete enemy graph per process. CombatLab's
  catalog still reads original ZND records as an import source.
- Persistent state, score and entry records remain bridged for other consumers;
  #557 does not complete the unified `GameState` migration.
