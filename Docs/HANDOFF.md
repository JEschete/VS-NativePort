# Current Handoff

## Current revision and work

Branch: `main`. This checkpoint is based on
`3d59793db96812c2ce2af5bfbbf7d7203ec235ab`, including the shared skeleton
contracts and native mapping-edit evidence. Fixing revisions, commands and
exact-revision CI belong on [#206](https://github.com/JEschete/VS-NativePort/issues/206) and
[#207](https://github.com/JEschete/VS-NativePort/issues/207), not in this document.

Animation-set schema/converter 6 requires one normalized parent hierarchy per
entry. Current and later actors match it through their owned native model;
equal bone counts alone do not authorize playback. Root-parent source bytes
remain offline provenance; bone lengths may differ. This is structural
compatibility, not semantic joint identity or retargeting.

The source-verified version-5 upgrade preserves authored values, checks
dependencies and unresolved bindings, validates interrupted current files and
publishes the manifest last. Local `Native\data` uses version 6; older copied
roots may still need `VS.Extract authoring`.

A native slot-to-clip edit now has
[production timing and separate-entry actor isolation evidence](https://github.com/JEschete/VS-NativePort/issues/206#issuecomment-7649524580),
without legacy repacking or changes to the original data.

The original prologue's simultaneous actors now demonstrate exact-entry bank
sharing, independent clip/cursor timing and distinct mutable texture instances.
The inspector distinguishes a shared entry from separate entries with a common
set owner, and exports frozen peer observations. This cohort has no facial source;
it does not add facial-animation or interactive-combat evidence.

The owner requires completing #206 rather than stopping at checkpoints.
Define and finish prerequisites, then return to #206. Assemble coherent changes
before focused validation; do not repeat broad checks after individual edits.
Preserve the seven unrelated solution/tool-project edits. Only the primary
worktree remains; recovery is under
`D:\Dev\NativePort\worktree-recovery-20261211`, with unmerged heads under
`refs/archive/worktrees/20261211/`.

## Integrated behavior

- Shared sets and paired textures load typed immutable definitions without
  reconstructing ESQ or ETM. Animation-kind and exact-model texture searches
  remain independent. Playback cursors and destination pixels are actor-local.
- Publication preflights every actor. Cancellation, refusal, retirement and
  queued restoration retain the appropriate immutable owners. Native entry
  counts are not constrained by the original ESQ table.
- Image-local facial and scrolling copies execute through the presentation FIFO.
  Initial targets bind before facial callbacks. World actors and menu previews
  draw exact-record owned textures without duplicate compatibility uploads.
- CombatLab inspection reads the actual production clock, poses and facial
  sources. Chosen-palette PNG exports retain exact indices separately.
  Unresolved retained bank associations are labeled rather than guessed.

Contracts: [shared animation sets](pipeline/SHARED_ANIMATION_SETS.md),
[model geometry](pipeline/MODEL_GEOMETRY.md) and
[character inspection](CHARACTER_INSPECTION.md).

## Next step

Complete semantic set/actor/skeleton/clip identities and retire original-table
identity adapters.
Preserve proven distinctions and do not invent anatomical or clip meanings.
Seeded cold reads and NativePort/Workshop/standard-tool interoperability remain
required. Keep compound acceptance open until every constituent gate is met.

## Open limits

- Initial palette publication remains bridged. Slot 16's normal source is slot
  1's pulse source; slot 16's pulsed policy is unresolved. Slots 12-15 use slot
  1's sources, and actor 9 shares scene-effect/gimmick sources.
- E087 needs MAP101's original room events/placements and predecessor sound
  setup. Use the original E087 -> MAP415 -> E089 chain, not direct MAP415
  ([#608](https://github.com/JEschete/VS-NativePort/issues/608)).
- Event-component replays do not establish campaign progression or interactive
  combat completion.
- Live inspection is not an arbitrary-character/clip authoring player. Shared
  Workshop/glTF interchange, semantic authoring and full #206 acceptance remain
  open.
