# Current Handoff

## Current revision and work

Branch: `main`. This checkpoint retires EC-04-T-ESQ for
[#206](https://github.com/JEschete/VS-NativePort/issues/206) on top of
`cd3c87bbf` (glTF animation previews). Fixing revisions, commands and
exact-revision CI belong on #206, not in this document.

An animation-set definition is a list of entries, each with its actor models
(each carrying its own texture region), skeleton and bank. `source_selector`
and `source_texture_row` are offline provenance, null for an entry authored
natively; production binding, texture resolution and inspection never read
them, and only `AnimationSetSourceFileOf` uses them to rebuild the ESQ. The
remaining explicit mappings are `legacy_model_id` (actor identity, #48/#200)
and the request catalog's `legacy_request` (event-script set numbers). See
[shared animation sets](pipeline/SHARED_ANIMATION_SETS.md), its
[cold read](pipeline/ANIMATION_SETS_COLD_READ.md) and the
[EC register](plan/EC_REGISTER_2.md).

The owner requires completing #206 rather than stopping at checkpoints.
Define and finish prerequisites, then return to #206. Assemble coherent changes
before focused validation; do not repeat broad checks after individual edits.
Preserve the unrelated solution/tool-project edits. Recovery of the removed
worktrees is under `D:\Dev\NativePort\worktree-recovery-20261211`, with
unmerged heads under `refs/archive/worktrees/20261211/`.

## Next step

Remaining #206 gates: named authoring fields and semantic IDs (boxes on
identities, enums/flags and field names), then the provenance record and
exact-revision CI for closure. Do not invent anatomical or clip meanings.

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
