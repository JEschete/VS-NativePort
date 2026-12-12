# Current Handoff

## Current revision and work

Branch: `main`. This checkpoint follows `d61877bd0` (playback-side packed field
retirement) and names the shared animation sets. Fixing revisions, commands and
exact-revision CI belong on
[#206](https://github.com/JEschete/VS-NativePort/issues/206) and
[#207](https://github.com/JEschete/VS-NativePort/issues/207), not in this document.

Shared sets have semantic IDs (plan D26, converter `esq-json` 8): each set is
named after the first area-map-named room, in room path order, whose entry or
door scripts or reached event files load it with opcode 0x3A
(`animation-set.entrance-to-darkness` for `OBJ\E010.ESQ`); others are
`animation-set.untitled-<nnn>` by request number. Files are
`models\animation-sets\<slug>.json`. The source-derived ID
(`animation-set.obj.e010`) stays a manifest alias; native loading and the
request table refuse aliases. `VS.Extract authoring` upgrades version 7 roots
(moves files, renames request rows, publishes the manifest last). See
[shared animation sets](pipeline/SHARED_ANIMATION_SETS.md#semantic-set-ids).

Native shared-set requests resolve through
`catalogs\actors\animation-set-requests.csv` (converter
`animation-set-requests-csv` 1); a missing row is refused. The packed bank
parse, ETM read/upload and their module state are retired. Shared playback is
native-only: `ActorRecord` keeps the original's shared-bank pointers and
texture-row bytes as reserved layout, slot 3 is `special_sequence`, and shared
lookups and facial paths read only native sources.

Animation-set schema 7 lists each entry's actor models (registered
`model.obj.<xx>` ID, original model number and texture region). Native binding
selects the entry listing the actor's model; an unlisted model binds nothing.
Each entry declares one normalized parent hierarchy that bound actors must
match; this is structural compatibility, not semantic joint identity.

The owner requires completing #206 rather than stopping at checkpoints.
Define and finish prerequisites, then return to #206. Assemble coherent changes
before focused validation; do not repeat broad checks after individual edits.
Preserve the seven unrelated solution/tool-project edits. Only the primary
worktree remains; recovery is under
`D:\Dev\NativePort\worktree-recovery-20261211`, with unmerged heads under
`refs/archive/worktrees/20261211/`.

## Integrated behavior

- Shared sets and paired textures load typed immutable definitions without
  reconstructing ESQ or ETM. Explicit actor models select each actor's entry
  and texture region. Playback cursors and destination pixels are actor-local.
- Publication preflights every actor. Cancellation, refusal, retirement and
  queued restoration retain the appropriate immutable owners.
- Image-local facial and scrolling copies execute through the presentation FIFO.
  World actors and menu previews draw exact-record owned textures.
- CombatLab inspection reads the production clock, poses and facial sources.
  Chosen-palette PNG exports retain exact indices separately.
- A native slot-to-clip edit has production timing and actor isolation
  evidence; the prologue cohort demonstrates exact-entry bank sharing with
  independent cursors and textures (no facial source).

Contracts: [shared animation sets](pipeline/SHARED_ANIMATION_SETS.md),
[model geometry](pipeline/MODEL_GEOMETRY.md) and
[character inspection](CHARACTER_INSPECTION.md).

## Next step

Remaining #206 gates: production bank switch/interrupt/re-entry through the
original E087 -> MAP415 -> E089 chain (#608); skeletal and facial tracks
inspected together; glTF `extras.vs` and Workshop/Blender/viewer re-export;
named authoring fields and the seeded cold read; offline-only reconstruction;
EC-04-T-ESQ retirement (needs #202). Do not invent anatomical or clip meanings.
Keep compound acceptance open until every constituent gate is met.

## Open limits

- Clip identities remain source-derived; set display names come from rooms, so
  untitled sets (no named room loads them) keep request-number names.
- Initial palette publication remains bridged. Slot 16's normal source is slot
  1's pulse source; slot 16's pulsed policy is unresolved.
- E087 needs MAP101's original room events/placements and predecessor sound
  setup ([#608](https://github.com/JEschete/VS-NativePort/issues/608)).
- Event-component replays do not establish campaign progression or interactive
  combat completion.
