# Current Handoff

## Current revision and work

Branch: `main`. Steps 1–29 of the
[#217](https://github.com/JEschete/VS-NativePort/issues/217) order are closed,
most recently FAR backgrounds
([#210](https://github.com/JEschete/VS-NativePort/issues/210)): the four
`backgrounds\<slug>.background.json` layouts load as owned typed cells bound to
their PNG by `image_id`, match the original game's placement, gradients, seams
and parallax through the castle-silhouette to dark-clouds transition and
re-entry, and have a seeded cold read
([FAR_COLD_READ.md](pipeline/FAR_COLD_READ.md)). The FAR disc request and module
pointers are retired (EC-04-T-FAR). Fixing revisions, commands and
exact-revision CI are on the issues, not in this document.

The `work/562-489` worktree (`VS-NativePort-side`) carries the other agent's
open [#489](https://github.com/JEschete/VS-NativePort/issues/489) work; leave it
alone.

Owner direction: only owner decisions block. Log missing prerequisites as
issues, finish them and return to the ordered issue. Assemble coherent changes
before focused validation; do not repeat broad checks after individual edits.
Keep `build\` to the current work (`.github\WORK_PROCEDURES.md`). Subagents use
only Opus 5.5, GPT-6 Astra or GPT-6.1 Sol.

## Next step

The first open #217 step is
[#201](https://github.com/JEschete/VS-NativePort/issues/201) (area maps); then
#253, #216, #209, #211, #213 and #212.

## Open limits

- Sun-on-horizon (MAP007) and grey-clouds (MAP008) were not reached on a
  reference route; tests cover their conversion, load and draw.
- Event vibration patterns stay packed bytes
  ([#621](https://github.com/JEschete/VS-NativePort/issues/621)); the combat
  lab's scene catalog still reads raw event bytes
  ([#622](https://github.com/JEschete/VS-NativePort/issues/622)); XA streams are
  addressed by sector
  ([#623](https://github.com/JEschete/VS-NativePort/issues/623)); authored
  events need a disc source
  ([#624](https://github.com/JEschete/VS-NativePort/issues/624)).
- E087 needs MAP101's original room events/placements and predecessor sound
  setup ([#608](https://github.com/JEschete/VS-NativePort/issues/608)).
- Event-component replays do not establish campaign progression or interactive
  combat completion.
- Item weapon appearances are selected by the byte `weapon_model_id`
  ([#542](https://github.com/JEschete/VS-NativePort/issues/542)).
- The bestiary's legacy mapping keeps disc-path archetype ids by design.
- Clip identities remain source positions; untitled sets keep request-number
  names.
- Previews play in place, show live-only bones in their keyed pose, and differ
  from production by its Q12 truncation (4.43 units on model 83's deepest
  chain).
- The ZUD cold read and production edit ran through the scripted combat lab,
  not controller play. An archetype header's movement, equipment and materials
  reach only the encyclopedia preview; room spawns read the zone template's.
- Initial palette publication remains bridged. Slot 16's normal source is slot
  1's pulse source; slot 16's pulsed policy is unresolved.
