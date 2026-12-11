# Current Handoff

## Current state

Branch: `main`. Published baseline:
`799f8b023703ba6df905e0e2b55ab58a0dcbf473`.
The current checkpoint adopts typed production shared animation sets for
[#206](https://github.com/JEschete/VS-NativePort/issues/206) and repairs their
transactional lifecycle under
[#603](https://github.com/JEschete/VS-NativePort/issues/603).
Publication/CI evidence belongs on those issues.
The unavailable-mapping prerequisite
[#602](https://github.com/JEschete/VS-NativePort/issues/602) is closed.

The owner requires completing #206, not stopping at an adoption checkpoint.
Define and finish prerequisites, then return to #206; only an owner decision
requires a pause. Preserve the unrelated solution/tool-project edits.
Only the primary worktree remains; recovery is under
`D:\Dev\NativePort\worktree-recovery-20261211`, with unmerged heads under
`refs/archive/worktrees/20261211/`.

## Current implementation

Production shared requests load immutable typed sets without rebuilding ESQ.
Animation and texture selectors remain independent; current and later actors
check bone compatibility. Actor-local poses retain their bank owners. Native
sets can exceed the original entry table.

Paired effect reads stage until publication, release on cancellation/refusal,
and do not acquire pages before validation. Shared retirement prechecks
texture ownership and displaced-vertex unwind, preserving state on refusal.
The focused live fixture covers actual converted ETM reads, cancellation,
actor incompatibility, publication and retirement.

Contracts and remaining authoring limits are in
[shared animation sets](pipeline/SHARED_ANIMATION_SETS.md).
Ordinary actor/equipment/material adoption remains partial progress on
[#203](https://github.com/JEschete/VS-NativePort/issues/203),
[#204](https://github.com/JEschete/VS-NativePort/issues/204) and
[#205](https://github.com/JEschete/VS-NativePort/issues/205).

## Next steps

Finish the current checkpoint's publication and exact-revision CI; close #603
only after its evidence is posted. Continue #206's semantic set/actor/skeleton/
clip identities, readable authoring, native binding edits, bank switches and
scene repeat entry, shared skeletal/facial inspection and exports, and
standard-tool/editor interoperability. The prologue comparison is not complete
MAP145/MAP415 scene or interactive combat verification.

Complete necessary #207/Workshop work rather than waiting on another issue.
Keep all unmet #206 criteria open and follow
[#217](https://github.com/JEschete/VS-NativePort/issues/217)'s integration order.

## Open limits

- ESQ request lookup/selectors retain source-table identities. Bone-count
  matching is not a semantic skeleton contract. ETM still reconstructs its
  import container; #206's shared inspector/interchange gates remain open.
- #203-#205 retain semantic authoring, broader native edits and matched-reference
  presentation/interchange work. Blender re-export strips required metadata;
  validation must refuse loss rather than graft it onto changed topology.
- Borrowed textures and secondary geometry retain source/model numbers;
  #593 tracks inherited actor field/range limits.
- #566 needs matched-state MAP172 visibility/transform evidence. #562 retains
  cold-rebuild and whole-manifest equality work. #556 retains native renderer
  submission work. EC-03 and EC-05 are already retired; do not recreate them.
- Opening data still validates the enemy graph per process, and CombatLab's
  catalog reads original ZND records as an import source.
