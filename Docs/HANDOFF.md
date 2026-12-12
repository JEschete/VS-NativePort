# Current Handoff

## Current state

Branch: `main`. Native presentation base:
`e59856018aa9fcb1b7b9e143287dd3f0186cae25`.
The current checkpoint adds production-state character inspection and labeled
PNG/index exports to the owned-texture actor drawing and production ETM
retirement for [#207](https://github.com/JEschete/VS-NativePort/issues/207),
a prerequisite of [#206](https://github.com/JEschete/VS-NativePort/issues/206).
[#610](https://github.com/JEschete/VS-NativePort/issues/610),
[#611](https://github.com/JEschete/VS-NativePort/issues/611) and
[#612](https://github.com/JEschete/VS-NativePort/issues/612) are closed.
Evidence and exact-revision CI are maintained on #207, not duplicated here.

The owner requires completing #206, not stopping at adoption checkpoints.
Define and finish prerequisites, then return to #206; only an owner decision
requires a pause. Assemble coherent implementation batches before their focused
validation; do not repeat broad checks after individual edits. Preserve the seven
unrelated solution/tool-project edits.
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
and image-local `origin_y`. `source_texture_row` remains offline reconstruction
provenance. Source-verified staged upgrades preserve labels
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

World actors and menu previews draw native polygons using exact-record owned
textures, image-local UVs and normal/pulsed materials. Culling, splitting,
appearance, limb selection, ordering offsets and equivalent primitive budgets
remain shared with the legacy output. Native keyed, scripted and scrolling
updates no longer duplicate compatibility writes; same-model owned textures each
advance independently. Weapons, gimmicks and legacy-only actor geometry retain
their existing outputs.

Paired requests preserve their staging tick but read, allocate and upload no
packed ETM. Texture-only replacement requires the current native set and
preflights all actors. Retirement queues outgoing restoration before clearing
source owners. Original ETM reconstruction remains offline-only; initial palette
publication and request-table identities remain compatibility adapters.

CombatLab's read-only character inspector selects live actors and exposes the
actual model/texture sources, shared-set association, skeletal pose and facial
channels. Pause/step uses the production clock. Palette-selected PNG exports
retain exact indices and label their derivative status; the snapshot does not
mutate live state. Unresolved retained bank associations are explicitly labeled,
not attributed to the current replacement set.

Contracts: [shared animation sets](pipeline/SHARED_ANIMATION_SETS.md),
[model geometry](pipeline/MODEL_GEOMETRY.md) and
[character inspection](COMBAT_LAB.md#character-inspection).

## Next steps

Establish semantic set/actor/skeleton/clip identities and explicit skeleton compatibility before
assigning unproven names. Complete native binding/frame edits, seeded cold reads
and NativePort/Workshop/standard-tool interoperability. Keep compound acceptance
open until all its behavior, authoring and lifecycle requirements are established.

## Open limits

- Original set tables and selectors remain identity adapters. ESQ/ETM
  reconstruction is offline-only; initial palette publication remains bridged.
- E087 needs MAP101's original room events/placements and predecessor sound-bank
  setup. Use the original E087 -> MAP415 -> E089 chain, not direct MAP415
  ([#608](https://github.com/JEschete/VS-NativePort/issues/608)).
- Campaign progression and interactive combat completion are not established by
  those event-component replays.
- Slot 16's pulsed palette policy is unresolved; do not invent a binding.
- Live inspection is not an arbitrary-character/clip authoring player. Shared
  Workshop/glTF interchange and full #206 acceptance remain open.
