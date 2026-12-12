# Current Handoff

## Current state

Branch: `main`. Published baseline:
`a789893b8b9e7bf8e5675f0c402eb6e510862cc7`.
[#602](https://github.com/JEschete/VS-NativePort/issues/602),
[#603](https://github.com/JEschete/VS-NativePort/issues/603),
[#606](https://github.com/JEschete/VS-NativePort/issues/606),
[#607](https://github.com/JEschete/VS-NativePort/issues/607#issuecomment-7639371756)
and [#608](https://github.com/JEschete/VS-NativePort/issues/608#issuecomment-7639919106)
are closed.
Production shared-scene playback and a native binding edit are recorded on
[#206](https://github.com/JEschete/VS-NativePort/issues/206#issuecomment-7637763739).
Current work is the typed actor-texture prerequisite on
[#207](https://github.com/JEschete/VS-NativePort/issues/207#issuecomment-7640868304).
Use production definitions and playback to build the shared inspector before
assigning unproven semantic names to the remaining shared clips.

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

SHP/SEQ/ESQ/ZUD banks now author named commands and scale flags. Staged upgrades
retain authored values and labels; current readers have no legacy-form fallback.

Actor texture definitions resolve independent indexed regions and their current
model/base-palette owners. Retained snapshots survive edits and store teardown;
the live effect stream still uses the explicit ETM reconstruction reader.
Native texture instances own their current pixels, atomically replace ordered
patches and restore earlier footprints without changing a shared base or its
palettes. Typed polygon materials can render those owned images with explicit
palette/blend selection and frame-held ownership, without source page uploads.
Production actors still need the drawing and lifecycle bindings.

Paired effect reads stage until publication, release on cancellation/refusal,
and do not acquire pages before validation. Shared retirement prechecks
texture ownership and displaced-vertex unwind, preserving state on refusal.
Whole actor-owner reset also clears its awareness markers, preventing the
old world's alert icon from surviving scene re-entry.

Contracts and remaining authoring limits are in
[shared animation sets](pipeline/SHARED_ANIMATION_SETS.md).
Ordinary actor/equipment/material adoption remains partial progress on
[#203](https://github.com/JEschete/VS-NativePort/issues/203),
[#204](https://github.com/JEschete/VS-NativePort/issues/204) and
[#205](https://github.com/JEschete/VS-NativePort/issues/205).

## Next steps

Bind owned textures to typed model drawing and preserve deferred update ordering;
do not replace queued copies with immediate uploads. Resolve complete actor
palettes explicitly, including equipment colors addressed past the model's
palette. Replace paired-set ETM reconstruction with native texture definitions
and actor-local application/restoration under #207. Integrate shared skeletal/facial
inspection and exports using the production definitions and clock.
Continue #206's semantic set/actor/skeleton/clip identities and explicit
skeleton compatibility with proven meanings, then standard-tool/editor
interoperability.

Complete necessary #207/Workshop work rather than waiting on another issue.
Keep all unmet #206 criteria open and follow
[#217](https://github.com/JEschete/VS-NativePort/issues/217)'s integration order.

## Open limits

- ESQ request lookup/selectors retain source-table identities. Bone-count
  matching is not a semantic skeleton contract. ETM still reconstructs its
  import container; #206's shared inspector/interchange gates remain open.
- E087's original predecessor chain supplies MAP415's required SFX bank;
  direct MAP415 is an invalid fresh-scene fixture. Actor-point warnings in the
  predecessor chain came from the isolated fixture's absent actor 2. Keep
  MAP101's original entry events and placements as specified by #608.
  Scene playback is not earned campaign progression or interactive combat
  verification.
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
