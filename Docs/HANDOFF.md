# Current Handoff

## Current revision and work

Branch: `main`, revision `6a8ecb5f0`. Steps 1–32 of the
[#217](https://github.com/JEschete/VS-NativePort/issues/217) order are done:
effect package conversion and production binding, controller-driven effect
traces, semi-transparent sprite preservation
([#627](https://github.com/JEschete/VS-NativePort/issues/627)), and the
menu-frame misc-item shortcut fix
([#628](https://github.com/JEschete/VS-NativePort/issues/628)).

The effect work was verified in Release and Debug. The six Release replays
match the baseline; the effect tags pass in both configurations; Release and
Debug captures are byte-identical; and the authored effect edit changes the
expected render region and shifts its sound by 1,320 ms. Exact-revision CI
status is still pending after the push.

The `work/562-489` worktree (`VS-NativePort-side`) carries the other agent's
open [#489](https://github.com/JEschete/VS-NativePort/issues/489) work; leave
it alone.

Owner direction: only owner decisions block. Log missing prerequisites as
issues, finish them and return to the ordered issue. Assemble coherent changes
before focused validation; keep `build\` limited to current binaries, tools,
saves and evidence needed for the active issue.

## Next step

Step 33: effect dependency and reference migration
([#209](https://github.com/JEschete/VS-NativePort/issues/209)). After #209:
[#211](https://github.com/JEschete/VS-NativePort/issues/211),
[#213](https://github.com/JEschete/VS-NativePort/issues/213), then
[#212](https://github.com/JEschete/VS-NativePort/issues/212).

## Open limits

- Zone-load music fades are cut when the native zone read lands, 16 of 120
  ticks on the New Game route; not yet compared with the original
  ([#625](https://github.com/JEschete/VS-NativePort/issues/625)).
- After the map terminal's area chooser opens another area, no room caption
  shows until the next room step; the flow is unchanged by #201 and has not
  been compared with the original game.
- Sun-on-horizon (MAP007) and grey-clouds (MAP008) were not reached on a
  reference route; tests cover their conversion, load and draw.
- Event vibration patterns stay packed bytes
  ([#621](https://github.com/JEschete/VS-NativePort/issues/621)); the combat
  lab's scene catalog still reads raw event bytes
  ([#622](https://github.com/JEschete/VS-NativePort/issues/622)); XA streams
  are addressed by sector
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
