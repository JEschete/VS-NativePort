# Current Handoff

## Current revision and work

Branch: `main`. This checkpoint adds glTF animation previews for #205/#206 on
top of `99710cf2d` (shared-set cold read). Fixing revisions, commands and
exact-revision CI belong on
[#206](https://github.com/JEschete/VS-NativePort/issues/206) and the preview
slice issue, not in this document.

CombatLab `--export-animation-preview` writes a self-contained `.glb` of one
model playing every clip of one of its own SEQ banks or its bound shared set,
sampled through the production pose tracks at 30 fps, with a scene marker
`extras.vs` and no model payload. `--check-animation-preview` compares an edited
re-export with the native reference and reports a stripped or altered marker.
The Khronos validator, Blender 5.1 and three.js accept the previews; the tool
scripts are in `tools\test\gltf_preview\`. See
[animation previews](pipeline/ANIMATION_PREVIEWS.md). No glTF extension is
adopted ([character models](pipeline/CHARACTER_MODELS.md#621-container-schema-and-optional-extension)).

Shared sets have semantic IDs (plan D26, `esq-json` 8) named after the rooms
that load them; native requests resolve through
`catalogs\actors\animation-set-requests.csv`. Shared playback is native-only,
binding selects the entry listing the actor's model, and each entry declares
one normalized parent hierarchy. See
[shared animation sets](pipeline/SHARED_ANIMATION_SETS.md) and its
[cold read](pipeline/ANIMATION_SETS_COLD_READ.md).

The owner requires completing #206 rather than stopping at checkpoints.
Define and finish prerequisites, then return to #206. Assemble coherent changes
before focused validation; do not repeat broad checks after individual edits.
Preserve the unrelated solution/tool-project edits. Recovery of the removed
worktrees is under `D:\Dev\NativePort\worktree-recovery-20261211`, with
unmerged heads under `refs/archive/worktrees/20261211/`.

## Next step

Remaining #206 gates: named authoring fields and semantic IDs (boxes on
identities, enums/flags and field names), EC-04-T-ESQ retirement and its
[EC register](plan/EC_REGISTER_2.md) row, then the provenance record and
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
