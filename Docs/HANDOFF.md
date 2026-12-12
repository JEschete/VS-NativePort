# Current Handoff

## Current state

Branch: `main`. Published baseline:
`6efd20cffea2c533bb8043f3ad811fcb6fde6f95`.
Current work integrates explicit native shared-texture sources and facial-copy
producers for [#207](https://github.com/JEschete/VS-NativePort/issues/207), a
prerequisite of [#206](https://github.com/JEschete/VS-NativePort/issues/206).
The initialization-order prerequisite is
[#610](https://github.com/JEschete/VS-NativePort/issues/610).
Evidence belongs on those issues, not in this document.

The owner requires completing #206, not stopping at an adoption checkpoint.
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
temporary placement provenance. Staged upgrades resolve current manifest IDs
against hash-verified original regions without replacing labels or motion edits.
Local `Native\data` has been upgraded; other copied data roots may still be v4.
Current readers do not fall back to older schemas.

Paired native texture definitions resolve all explicit references before
publication, checking unique regions, image validity and origin bounds. Recipient
binding checks indexed depth. Requests, banks, exact-record actors and queued
copies retain the relevant immutable owners. Both keyed channels, scripted
overlays and frame-zero resets queue native image-local copies independently of
compatibility placement. Missing scripted sources are not inferred from unset
original rows.

Initial body texture instances now bind after palette/record preparation and
before motion-reset callbacks. Resource completion reuses that exact-record
instance. Texture-only replacement remains staged; cancellation and refused
loads must retain the existing cleanup contract. #610 tracks the production
initial-frame regression and its acceptance.

Native texture instances own independent pixels and sparse normal/pulsed palette
bindings. Palette presentation consumes actual emitted colors; locked writes do
not authorize colors, and accepted animated writes remain staged until emission.
Slot 16's normal source is slot 1's pulse source; its pulsed source is unresolved.
Slots 12-15 use slot 1's sources; actor 9 shares scene-effect/gimmick sources.
Initial palette writes still use the compatibility adapter.

Deferred texture copies execute FIFO at the visited pre-scene bucket's exit,
retain source/target ownership, and preserve palettes and untouched pixels.
Self-copies snapshot after preceding writes. Clears, rebinds, next-frame
generation, close and abandonment discard queued ownership. Scrolling retains
the full actor texture owner and the original quantization/timer/bounce policy.

Model drawing has native and compatibility outputs sharing culling, splitting,
appearance, limb selection and depth policy. Native UVs are image-local.
Production drawing still uses compatibility output, and the paired effect stream
still reconstructs ETM for that parallel path. Neither bridge is retired.

Contracts: [shared animation sets](pipeline/SHARED_ANIMATION_SETS.md) and
[model geometry](pipeline/MODEL_GEOMETRY.md). #602, #603, #606, #607, #608 and #609
are closed; their prerequisites do not close #206.

## Next steps

Publish the verified native-region and #610 initialization milestone, confirm
exact-revision CI and close #610. Then retire production ETM reconstruction and remaining
page-dependent callback gates, without imposing original packed-sheet bounds on
native images. Enable native world and menu/preview drawing only after the full
binding/update/restoration lifecycle is verified. Establish actual slot-16 pulse
use from native drawing rather than guessing.

Verify actual native facial presentation, frame/binding edits without repacking,
untouched pixels, palette effects, interruption/re-entry and simultaneous actors.
Integrate shared skeletal/facial inspection and labeled exports using production
definitions and the logical clock. Establish semantic set/actor/skeleton/clip
identities and explicit skeleton compatibility before assigning unproven names.
Complete seeded cold reads and NativePort/Workshop/standard-tool interoperability.

## Open limits

- Original set tables and selectors remain identity adapters. ESQ reconstruction
  is offline-only, but production ETM reconstruction and original page gates
  remain.
- The initial E087 integration run's successful scene result did not prove its
  missing native frame-zero copies; #610 records that distinction.
- E087 needs MAP101's original room events/placements and predecessor sound-bank
  setup. Use the original E087 -> MAP415 -> E089 chain, not direct MAP415
  ([#608](https://github.com/JEschete/VS-NativePort/issues/608)).
- Campaign progression and interactive combat completion are not established by
  those event-component replays.
- Shared inspection/interchange and full #206 acceptance remain open.
