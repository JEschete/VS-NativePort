# Current Handoff

## Current state

Branch: `main`. Published baseline:
`12f284cd980b8cb0b9d94447627317ef5744f670`.
The actor-texture prerequisite on
[#207](https://github.com/JEschete/VS-NativePort/issues/207#issuecomment-7645703295)
now publishes actual emitted palette colors and has a frame-owned deferred
texture-copy consumer with owned actor scrolling. Current work separates
keyed facial and scripted copy coordinates from compatibility placement;
their producers still need retained native region bindings.
Parent progress is on
[#206](https://github.com/JEschete/VS-NativePort/issues/206#issuecomment-7644897888).

The owner requires completing #206, not stopping at an adoption checkpoint.
Define and finish prerequisites, then return to #206; only an owner decision
requires a pause. Preserve the seven unrelated solution/tool-project edits.
Only the primary worktree remains; recovery is under
`D:\Dev\NativePort\worktree-recovery-20261211`, with unmerged heads under
`refs/archive/worktrees/20261211/`.

## Current implementation

Production shared requests load immutable typed sets without rebuilding ESQ.
Animation and texture selectors remain independent; current and later actors
check bone counts. Actor-local poses retain their bank owners, and native sets
can exceed the original entry table. Paired effect reads stage until publication;
shared retirement prechecks ownership and displaced-vertex unwind.

SHP/SEQ/ESQ/ZUD banks author named commands and scale flags. Staged upgrades
retain authored values and labels; current readers have no legacy-form fallback.
Actor texture definitions resolve independent indexed regions and current
model/base-palette owners. The live effect stream still uses the explicit ETM
reconstruction reader.

Native texture instances own independent pixels and sparse normal/pulsed palette
bindings. Body queues preflight images before loader side effects; exact-record
bindings install after palette setup. Borrowing/cloning share immutable
definitions. Texture-only reload stages a replacement and retains the same
actor's supplied palette entries before applying new body colors. Cancellation
keeps the old component; unload/reset do not invalidate frame-held images.

The Game-owned palette binding publishes emitted colors at presentation.
Accepted normal/pulse/equipment writes authorize exact spans; scene transforms
refresh existing entries without authorizing padding. Locked writes do not
authorize colors. Animated writes remain staged until actually emitted, even
when initialization deferred their output. Slot 16's normal source is slot 1's
pulse source; its pulsed source remains unresolved. Slots 12-15 use slot 1's
sources, and actor 9 shares scene-effect/gimmick sources. Initial asset writes
still use the compatibility palette adapter.

The deferred-copy consumer retains immutable images or live instances and their
destinations, copies FIFO at the pre-scene bucket exit, and snapshots self-copy
sources after earlier writes. Unrelated walks do not execute it; repeated walks
replay it. Bucket clears, memory release/rebind, next-frame generation, closure
and abandonment drop queued ownership. Owned actors now queue image-local
scrolling in layer order, preserving the controller's timer/carry/bounce rules
and horizontal copy quantum. Their native copies do not need a compatibility
slot and retain their actor texture owners through retirement. Compatibility
copies remain for the current renderer. This is not facial-playback acceptance.
Keyed frames, scripted overlays and scrolling now share image-local coordinate
calculations. Compatibility placement alone adds the source page/bank row and
destination slot. Frame origins and cell strides retain independent horizontal
quantization; both keyed channels still use their existing fallback origins.

Model drawing has native and compatibility outputs sharing culling, splitting,
appearance, limb selection and depth policy. Native UVs are image-local.
Production actors still use compatibility output until texture updates,
bindings, restoration and lifetime are fully integrated.

Contracts are in [shared animation sets](pipeline/SHARED_ANIMATION_SETS.md) and
[model geometry](pipeline/MODEL_GEOMETRY.md). #602, #603, #606, #607 and #608 are
closed; their verified prerequisites do not close #206.

## Next steps

Adopt retained native texture-region definitions in the Game producers.
Replace paired-set ETM reconstruction, preserve both keyed
channels and scripted overlays, FIFO ordering, reset/cancellation and restoration.
Then enable native actor submission for world and menu/preview contexts,
establishing actual slot-16 pulse use from native drawing rather than guessing.
Verify changed and untouched pixels, palette effects, interruption/re-entry,
independent actors sharing a base and production native edits without repacking.

Integrate shared skeletal/facial inspection and labeled exports using production
definitions and the logical clock. Establish semantic set/actor/skeleton/clip
identities and explicit skeleton compatibility before assigning unproven names.
Complete seeded cold reads and NativePort/Workshop/standard-tool interoperability.
Finish necessary prerequisites rather than waiting on another issue; keep unmet
#206 criteria open and follow #217's integration handoffs.

## Open limits

- ESQ lookup/selectors retain source-table identities. Equal bone counts do not
  establish skeleton compatibility. ETM reconstruction and shared inspection/
  interchange gates remain open.
- E087's predecessor chain supplies MAP415's SFX bank; direct MAP415 is an invalid
  fresh-scene fixture. Keep MAP101's original events/placements as specified by
  [#608](https://github.com/JEschete/VS-NativePort/issues/608#issuecomment-7639919106).
  Its isolated fixture omitted actor 2. Scene playback is not earned campaign
  progression or interactive combat verification.
- #203-#205 retain semantic authoring, native edits and matched-reference/
  interchange work. Refuse Blender re-export metadata loss rather than grafting
  metadata onto changed topology.
- Borrowed textures and secondary geometry retain source/model numbers; #593
  tracks inherited actor field/range limits.
- #566 needs matched-state MAP172 visibility/transform evidence. #562 retains
  cold-rebuild and whole-manifest equality work. #556 retains production native
  renderer submission. EC-03 and EC-05 are retired; do not recreate them.
- Opening data validates the enemy graph per process; CombatLab's catalog reads
  original ZND records as an import source.
