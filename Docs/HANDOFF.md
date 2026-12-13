# Current Handoff

## Current revision and work

Branch: `main`. [#206](https://github.com/JEschete/VS-NativePort/issues/206)
(shared animation sets) is complete: its last change, `e8d63a61e`, gives every
named animation event field a unit, range, role and native consumer in
`actor-animation.schema.json`. Fixing revisions, commands and exact-revision CI
are on the issue, not in this document.

An animation-set definition is a list of entries, each with its actor models
(each carrying its own texture region), skeleton and bank. `source_selector`
and `source_texture_row` are offline provenance used only to rebuild the ESQ.
The remaining explicit mappings are `legacy_model_id` (actor identity,
#48/#200) and the request catalog's `legacy_request` (event-script set
numbers). See [shared animation sets](pipeline/SHARED_ANIMATION_SETS.md), its
[cold read](pipeline/ANIMATION_SETS_COLD_READ.md) and the
[event op table](pipeline/ACTOR_ANIMATION.md).

Owner direction: only owner decisions block. Log missing prerequisites as
issues, finish them and return to the ordered issue. Assemble coherent changes
before focused validation; do not repeat broad checks after individual edits.
Preserve the unrelated solution/tool-project edits. Recovery of the removed
worktrees is under `D:\Dev\NativePort\worktree-recovery-20261211`, with
unmerged heads under `refs/archive/worktrees/20261211/`.

## Next step

Take the first open [#217](https://github.com/JEschete/VS-NativePort/issues/217)
step: [#203](https://github.com/JEschete/VS-NativePort/issues/203) (SHP), then
#204, #205, #207 and #200. #205's enums box needs a versioned authoring
migration that names the `gimmick-interaction` command (2 push, 1 drop, else
pick up); the finding is on #205.

## Open limits

- Clip identities remain source positions; untitled sets (no named room loads
  them) keep request-number names.
- Previews play in place, show live-only bones in their keyed pose, and differ
  from production by its Q12 truncation (4.43 units on model 83's deepest
  chain).
- Initial palette publication remains bridged. Slot 16's normal source is slot
  1's pulse source; slot 16's pulsed policy is unresolved.
- E087 needs MAP101's original room events/placements and predecessor sound
  setup ([#608](https://github.com/JEschete/VS-NativePort/issues/608)).
- Event-component replays do not establish campaign progression or interactive
  combat completion.