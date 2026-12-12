# Current Handoff

## Current state

Branch: `main`. Published baseline:
`d8d3b18ca468d1684371959bef2c39b6301054f0`.
Native shared-region bindings and facial producers are published for
[#207](https://github.com/JEschete/VS-NativePort/issues/207), a prerequisite of
[#206](https://github.com/JEschete/VS-NativePort/issues/206).
[#610](https://github.com/JEschete/VS-NativePort/issues/610) is closed.
The current integration removes placement-dependent reset gates under
[#611](https://github.com/JEschete/VS-NativePort/issues/611).
Evidence belongs on those issues, not in this document.

The owner requires completing #206, not stopping at adoption checkpoints.
Define and finish prerequisites, then return to #206; only an owner decision
requires a pause. Preserve the seven unrelated solution/tool-project edits.
Only the primary worktree remains; recovery is under
`D:\Dev\NativePort\worktree-recovery-20261211`, with unmerged heads under
`refs/archive/worktrees/20261211/`.

## Current implementation

Production shared requests load immutable typed sets without rebuilding ESQ.
Animation-kind and exact-model texture selection remain independent. Actor-local
poses retain their bank owners; native sets can exceed the original entry table.
Bone counts are checked for current and later actors, but are not semantic
skeleton identities.

Animation-set schema/converter 5 names `texture_region` by native region-model ID
and image-local `origin_y`. `source_texture_row` remains reconstruction and
temporary placement provenance. Source-verified staged upgrades preserve labels
and motion edits. Local `Native\data` is upgraded; other copied roots may still
be v4. Current readers do not fall back to older schemas.

Paired definitions validate explicit regions, image bounds and recipient depth
before publication. Requests, banks, exact-record actors and queued copies retain
immutable sources. Keyed channels, scripted overlays and frame-zero resets queue
image-local copies; missing scripted sources are not inferred from original rows.

Initial body targets bind after palette/record preparation and before facial
callbacks. Completion reuses the exact-record instance. Motion reset now checks
that actor's native source rather than a global compatibility page. Bank switching
uses typed source availability and restores the outgoing source only when the
incoming bank removes it, preserving the channel threshold. Raw row/page adapters
remain confined to records without a native animation owner.

Native texture instances own independent pixels and sparse normal/pulsed palette
bindings. Palette presentation consumes actual emitted colors; locked writes do
not authorize colors, and accepted animated writes remain staged until emission.
Slot 16's normal source is slot 1's pulse source; its pulsed source is unresolved.
Slots 12-15 use slot 1's sources; actor 9 shares scene-effect/gimmick sources.
Initial palette writes still use the compatibility adapter.

Deferred copies execute FIFO at the visited pre-scene bucket's exit, retain
source/target ownership, and preserve palettes and untouched pixels. Self-copies
snapshot after earlier writes. Clear, rebind, next-frame generation, close and
abandonment discard queued ownership. Scrolling retains original quantization,
timer and bounce policy.

Model drawing has native and compatibility outputs sharing culling, splitting,
appearance, limb selection and depth policy. Native UVs are image-local.
Production still uses compatibility output and reconstructs paired ETM for it.
Neither bridge is retired.

Contracts: [shared animation sets](pipeline/SHARED_ANIMATION_SETS.md) and
[model geometry](pipeline/MODEL_GEOMETRY.md).

## Next steps

Publish #611 with exact-revision CI and its verified reset/scene evidence, then
close it. Continue native world and menu/preview drawing with the complete
binding/update/restoration lifecycle and actual palette policy. Retire production
ETM reconstruction once it no longer supplies the drawn compatibility output;
preserve staged completion, cancellation/re-entry and all-actor preflight without
imposing packed-sheet bounds on native images.

Verify actual native facial presentation, frame/binding edits without repacking,
untouched pixels, palette effects, interruption/re-entry and simultaneous actors.
Integrate shared skeletal/facial inspection and labeled exports using production
definitions and the logical clock. Establish semantic set/actor/skeleton/clip
identities and explicit skeleton compatibility before assigning unproven names.
Complete seeded cold reads and NativePort/Workshop/standard-tool interoperability.

## Open limits

- Original set tables and selectors remain identity adapters. ESQ reconstruction
  is offline-only; production ETM reconstruction and compatibility drawing remain.
- E087 needs MAP101's original room events/placements and predecessor sound-bank
  setup. Use the original E087 -> MAP415 -> E089 chain, not direct MAP415
  ([#608](https://github.com/JEschete/VS-NativePort/issues/608)).
- Campaign progression and interactive combat completion are not established by
  those event-component replays.
- Shared inspection/interchange and full #206 acceptance remain open.
