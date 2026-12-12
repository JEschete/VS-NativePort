# Current Handoff

## Current state

Branch: `main`. Published baseline:
`93eb0957ca46e7d6ef081b147fd02eb3f291c4dc`.
[#602](https://github.com/JEschete/VS-NativePort/issues/602),
[#603](https://github.com/JEschete/VS-NativePort/issues/603),
[#606](https://github.com/JEschete/VS-NativePort/issues/606),
[#607](https://github.com/JEschete/VS-NativePort/issues/607#issuecomment-7639371756)
and [#608](https://github.com/JEschete/VS-NativePort/issues/608#issuecomment-7639919106)
are closed.
Production shared-scene playback and a native binding edit are recorded on
[#206](https://github.com/JEschete/VS-NativePort/issues/206#issuecomment-7637763739).
Current work is the actor-texture prerequisite on
[#207](https://github.com/JEschete/VS-NativePort/issues/207#issuecomment-7641930351):
dynamic palette ownership, followed by production actor texture bindings and
deferred updates.

The owner requires completing #206, not stopping at an adoption checkpoint.
Define and finish prerequisites, then return to #206; only an owner decision
requires a pause. Preserve the unrelated solution/tool-project edits.
Only the primary worktree remains; recovery is under
`D:\Dev\NativePort\worktree-recovery-20261211`, with unmerged heads under
`refs/archive/worktrees/20261211/`.

## Current implementation

Production shared requests load immutable typed sets without rebuilding ESQ.
Animation and texture selectors remain independent; current and later actors
check bone counts. Actor-local poses retain their bank owners. Native
sets can exceed the original entry table.

SHP/SEQ/ESQ/ZUD banks author named commands and scale flags. Staged upgrades
retain authored values and labels; current readers have no legacy-form fallback.

Actor texture definitions resolve independent indexed regions and current
model/base-palette owners. Snapshots survive edits and store teardown;
the live effect stream still uses the explicit ETM reconstruction reader.
Native texture instances own current pixels and atomically replace ordered
patches, restoring old footprints without changing the shared base.
They can replace complete palette rows at fixed entry capacity; pixel updates
and restoration preserve current palette animation.
Typed materials render those images with explicit palette/blend selection and
frame-held ownership, without source page uploads.

Model drawing now has direct native and compatibility packet outputs sharing
culling, adaptive splitting, appearance, limb selection and depth policy.
Actor mesh UVs remain image-local; atlas placement belongs only to packet output.
Production actors still use that compatibility output until their complete
texture/palette bindings and update lifecycle are adopted.

Paired effect reads stage until publication, release on cancellation/refusal,
and do not acquire pages before validation. Shared retirement prechecks
texture ownership and displaced-vertex unwind, preserving state on refusal.
Whole actor-owner reset also clears its awareness markers.

Contracts and authoring limits are in
[shared animation sets](pipeline/SHARED_ANIMATION_SETS.md) and
[model geometry](pipeline/MODEL_GEOMETRY.md).
Ordinary actor/equipment/material adoption remains partial on
[#203](https://github.com/JEschete/VS-NativePort/issues/203),
[#204](https://github.com/JEschete/VS-NativePort/issues/204) and
[#205](https://github.com/JEschete/VS-NativePort/issues/205).

## Next steps

Bind owned actor textures to direct model submission. Resolve complete normal,
transition and pulsed palettes, including equipment colors beyond the model's
palette. Preserve queued FIFO updates at the pre-scene presentation boundary,
their owners, cancellation, repeat entry and restoration; do not replace queued
copies with immediate uploads. Replace paired-set ETM reconstruction with
native region definitions and verify production lifecycle/native edits.

Then integrate shared skeletal/facial inspection and exports using production
definitions and the logical clock. Use that inspection to establish semantic
set/actor/skeleton/clip identities and explicit skeleton compatibility before
assigning unproven names. Finish standard-tool/editor interoperability.
Complete necessary #207/Workshop work rather than waiting on another issue.
Keep unmet #206 criteria open and follow
[#217](https://github.com/JEschete/VS-NativePort/issues/217)'s integration order.

## Open limits

- ESQ request lookup/selectors retain source-table identities. Bone-count
  matching is not a semantic skeleton contract. ETM still reconstructs its
  import container; the shared inspector/interchange gates remain open.
- E087's predecessor chain supplies MAP415's SFX bank; direct MAP415 is an
  invalid fresh-scene fixture. Keep MAP101's original entry events and
  placements as specified by #608. Its actor-point warnings came from the
  isolated fixture's absent actor 2. Scene playback is not earned campaign
  progression or interactive combat verification.
- #203-#205 retain semantic authoring, broader native edits and matched-reference
  presentation/interchange work. Blender re-export strips required metadata;
  refuse metadata loss rather than grafting it onto changed topology.
- Borrowed textures and secondary geometry retain source/model numbers;
  #593 tracks inherited actor field/range limits.
- #566 needs matched-state MAP172 visibility/transform evidence. #562 retains
  cold-rebuild and whole-manifest equality work. #556 retains production native
  renderer submission work. EC-03 and EC-05 are retired; do not recreate them.
- Opening data validates the enemy graph per process, and CombatLab's
  catalog reads original ZND records as an import source.
