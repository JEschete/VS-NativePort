# Current Handoff

## Current revision and work

Branch: `main`. Steps 1–30 of the
[#217](https://github.com/JEschete/VS-NativePort/issues/217) order are done,
most recently area maps
([#201](https://github.com/JEschete/VS-NativePort/issues/201)): the 32
`areas\<slug>.json` maps (`area.<slug>` ids, rooms by `room.<slug>` id) load
through `Content::LoadAreaMaps`, and the map terminal draws an owned
`Menu::map::AreaScene` built from them (F00774). The save summary names the
saved room from the same catalog. No ARM bytes, disc request or in-place record
resolution remain at runtime (EC-04-T-ARM); a room with more than 256 vertices
or a name past 32 bytes reaches the map and the save screen. Fixing revisions,
commands, replays and exact-revision CI are on the issues, not in this
document.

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
[#253](https://github.com/JEschete/VS-NativePort/issues/253) (typed audio
voices and owned playback sessions); then #216, #209, #211, #213 and #212.

## Open limits

- After the map terminal's area chooser opens another area, no room caption
  shows until the next room step; the flow is unchanged by #201 and has not
  been compared with the original game.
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
