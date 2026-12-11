# Current Handoff

## Current state

Branch: `main`. Published baseline:
`6a92ba2e392608801ffb9a38be84f3148c5d5835`.
Current work is [#602](https://github.com/JEschete/VS-NativePort/issues/602),
the imported shared-set mapping prerequisite for
[#206](https://github.com/JEschete/VS-NativePort/issues/206).
Fixing revision, CI and verification evidence belong on those issues.

The owner requires completing #206, not stopping at an adoption checkpoint.
Define and complete prerequisites, then return to #206; only an actual owner
decision requires a pause. Preserve the unrelated generated solution/tool-project
edits. Only the primary worktree remains; recovered edits are under
`D:\Dev\NativePort\worktree-recovery-20261211` and unmerged heads under
`refs/archive/worktrees/20261211/`.

## Current asset work

Imported mappings outside declared clip headers are explicit unavailable
definitions, not invented clips or silent empty slots. Their original values
remain available for exact offline reconstruction. Native selection reports an
error without a packed-bank fallback. Shared-set schema/converter version 3
upgrades older outputs in place, checking ambiguous mappings against their
hash-verified original and retaining authored values.

Ordinary actor, encyclopedia and equipment producers already consume retained
native bodies, geometry and textures. Common/battle, material-work and
category-special banks use immutable native definitions with independent pose
state. The native idle-edit checkpoint and remaining animation limits are on
[#205](https://github.com/JEschete/VS-NativePort/issues/205#issuecomment-7629719313);
actor and equipment adoption evidence is on
[#203](https://github.com/JEschete/VS-NativePort/issues/203#issuecomment-7627572028)
and [#204](https://github.com/JEschete/VS-NativePort/issues/204#issuecomment-7628487872).
These checkpoints do not complete the whole format issues.

## Next step

Finish #602's exact-revision publication gates and close it. Then adopt typed
shared sets in production, preserving separate animation/texture selector
searches, actors created after publication, immutable actor-local poses,
staging, interruption/reset and texture isolation. Normal shared ESQ slots
still use the explicit compatibility path; the alias representation does not
itself retire that path.

Complete #206's native authoring, semantic IDs, beyond-limit content, dependency
and ownership checks, scene playback and repeat-entry evidence, shared
skeletal/facial inspection and exports, and interoperability gates. Define and
complete necessary #207/Workshop work rather than treating that handoff as an
external waiting condition. Follow
[#217](https://github.com/JEschete/VS-NativePort/issues/217)'s integration order
without mistaking a partial adoption checkpoint for issue closure.

## Open limits

- #203/#204 still need semantic authoring, beyond-legacy-limit edits,
  interoperability and matched-reference presentation evidence. #205 still
  needs standard animation interchange and matched-reference bone/event
  evidence. The shared #205-#207 inspection/playback checkpoint remains open.
- Blender re-export strips required weapon `asset.extras.vs`; validation must
  refuse metadata loss, not graft it onto changed topology. Authored palette
  previews still need a native refresh operation.
- Shared ESQ/ETM production compatibility and source-table selection remain.
  This work does not retire EC-04-T-SHP/SEQ. EC-03 and EC-05 are already retired
  under #495 and #488; do not recreate their bridges.
- Borrowed textures and secondary geometry retain compatibility source/model
  numbers. #593 tracks inherited actor field/range limits.
- #566 needs matched-state MAP172 visibility/transform evidence. #562 retains
  cold-rebuild and whole-manifest equality work. #556 still needs native
  render-target/material submission instead of ordering-table/PageSpace state.
- Opening data still validates the complete enemy graph per process, and
  CombatLab's catalog reads original ZND records as an import source.
  Persistent state, score and entry bridges remain outside #557's completed
  slice.
