# Current Handoff

## Current revision and work

Branch: `main`. Steps 1–22 of the
[#217](https://github.com/JEschete/VS-NativePort/issues/217) order are closed,
including the character formats SHP, WEP, SEQ, ESQ, ETM and ZUD
([#203](https://github.com/JEschete/VS-NativePort/issues/203)–[#207](https://github.com/JEschete/VS-NativePort/issues/207),
[#200](https://github.com/JEschete/VS-NativePort/issues/200)). Actor bodies,
weapons, banks, textures, archetypes, room enemies and encyclopedia previews
bind only converted native definitions; `LoadConverted*` reconstruction is
offline-only (extractor and tests). Fixing revisions, commands and
exact-revision CI are on the issues, not in this document.

The `work/562-489` worktree (`VS-NativePort-side`) carries the other agent's
open [#489](https://github.com/JEschete/VS-NativePort/issues/489) work; leave it
alone.

Owner direction: only owner decisions block. Log missing prerequisites as
issues, finish them and return to the ordered issue. Assemble coherent changes
before focused validation; do not repeat broad checks after individual edits.
Keep `build\` to the current work (`.github\WORK_PROCEDURES.md`).

## Next step

The first open #217 step is 27,
[#202](https://github.com/JEschete/VS-NativePort/issues/202) (typed event
scripts and validated runtime timelines); then #210, #201, #253, #216, #209,
#211, #213 and #212.

## Open limits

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
- E087 needs MAP101's original room events/placements and predecessor sound
  setup ([#608](https://github.com/JEschete/VS-NativePort/issues/608)).
- Event-component replays do not establish campaign progression or interactive
  combat completion.