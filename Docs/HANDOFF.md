# Current Handoff

## Current state

Branch: `main`. Shared-set preflight is based on
`65ed748f0f09359f85b00faaca5fe27833706d29`; current runtime revision:
`101c52a29f1be3b6a0a9acf6c630a7f60f8999e0`.
Publication and exact-revision CI evidence belong on the
[#205 material-bank checkpoint](https://github.com/JEschete/VS-NativePort/issues/205#issuecomment-7629371807),
the
[#205 native-motion checkpoint](https://github.com/JEschete/VS-NativePort/issues/205#issuecomment-7629719313),
the
[#203 actor checkpoint](https://github.com/JEschete/VS-NativePort/issues/203#issuecomment-7627572028)
and the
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

An isolated native idle root-pose edit plays in Desktop without SEQ repacking.
The recorded simulation/event timing stays unchanged; Release renders the same
authored poses as Debug. Actor travel remains separate and unmodified. The
isolated data fixture is removed, original data is unchanged and evidence stays
local. This demonstrates native motion authoring, not standard-tool interchange
or whole-format completion.

Material work and category-special requests resolve registered native banks,
preserving source-table fallback and special-slot normalization. The work bank
is an immutable session resource; each playing pose retains its own snapshot
through replacement. No SEQ reconstruction or scratch-buffer copy lies between
these producers and native playback.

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

Resolve the [#206 shared-set preflight blocker](https://github.com/JEschete/VS-NativePort/issues/206#issuecomment-7630214886)
before switching every production shared-set request to typed definitions.
Some imported maps name headers beyond declared clips and fail current native
validation. Observe whether real actor/event consumers select those mappings
and what the existing bounded header/track readers produce; represent proven
behavior explicitly rather than dropping mappings, weakening validation or
adding fallback. No shared-set runtime change has been made.

The replacement must preserve separate animation/texture selector searches,
actors created after bank publication, immutable actor-local poses, staging,
interruption/reset and texture isolation. Skeletal/facial inspection also needs
the #207 handoff. Follow
[#217](https://github.com/JEschete/VS-NativePort/issues/217)'s integration order;
an adoption checkpoint is not whole-issue completion.

## Open limits

- #203/#204 remain open for semantic authoring, native edits beyond legacy
  limits, editor interoperability and matched-reference poses, attachments,
  targeting and shading. The shared #205-#207 inspector/playback checkpoint
  remains open.
- #205 still needs standard animation interchange, semantic identities,
  matched-reference bone/event evidence and shared-set/facial integration.
  The idle root-pose edit does not establish authored combat or actor travel.
- Blender re-export strips required weapon `asset.extras.vs` even with extras
  and custom attributes enabled; native validation correctly refuses it.
  Do not weaken validation or graft metadata onto changed topology as a shortcut.
  Authored palette previews also lack a native refresh operation; forced
  conversion reimports original data rather than refreshing authored edits.
- Material/category source selection still resolves loaded import tables.
  Explicit file/parser compatibility paths, shared ESQ and ETM remain.
  This milestone does not retire EC-04-T-SHP/SEQ.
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
