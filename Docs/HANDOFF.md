# Current Handoff

## Current revision and work

Branch: `main`. This checkpoint follows `8bf673703` (packed shared-bank and
ETM load retirement) and retires the playback-side packed fields.
Fixing revisions, commands and exact-revision CI belong on
[#206](https://github.com/JEschete/VS-NativePort/issues/206) and
[#207](https://github.com/JEschete/VS-NativePort/issues/207), not in this document.

Native shared-set requests resolve through
`catalogs\actors\animation-set-requests.csv` (converter
`animation-set-requests-csv` 1): each legacy request number names a registered
set and effect texture ID. The production request path no longer translates
`BATTLE.PRG` file tables or sectors; a missing row is refused. The packed
bank parse, ETM read/upload and their module state (G00051-G00055, G00066,
G00393-G00395, G00404, G00414, G00418, G00421) are gone: a common or effect
bank or effect texture without a native definition is refused. Local
`Native\data` has the 97-row table; older roots need
`build\Release\VS.Extract.exe authoring`.

Shared playback is native-only. `ActorRecord` keeps the original's three
shared-bank pointers and texture-row bytes as reserved layout; slot 3 is
`special_sequence`. Shared lookups and facial frame, overlay, reset and update
paths read only native sources, the page globals (G00397, G00398) are retired,
and shared retirement only unwinds actors bound to the retiring native bank.
The texture-row union no longer aliases `momentum_distance`.

Animation-set schema/converter 7 lists each entry's actor models (registered
`model.obj.<xx>` ID, original model number and texture region). Native binding
selects the entry listing the actor's model; the kind table and selectors are
no longer consulted, and an unlisted model binds nothing. `source_selector`
remains provenance. Each entry also declares one normalized parent hierarchy
that bound actors must match through their owned native model; this is
structural compatibility, not semantic joint identity or retargeting.

The source-verified version 5/6-to-7 upgrade derives actor models with the
original first-match rule, preserves labels, motion edits, skeletons and
authored regions, and publishes the manifest last. Local `Native\data` uses
version 7; older copied roots need `build\Release\VS.Extract.exe authoring`.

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
  reconstructing ESQ or ETM. Explicit actor models select each actor's entry
  and texture region. Playback cursors and destination pixels are actor-local.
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

Complete semantic set/clip identities (legacy names as aliases); set
associations come from bound actors and event requests, the latter needing the
event-script decoder (#202). Preserve proven distinctions and do not invent anatomical or clip meanings.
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
