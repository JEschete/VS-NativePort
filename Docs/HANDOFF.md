# Current Handoff

## Current revision and work

Branch: `main`, validated code revision `407fb9fcc`.

Issue #209 (GIM) remains active and open. The 49-file configured corpus converts
to native indexed atlases and composition documents, with source identity,
reload and repeat-conversion coverage
([2791fe7](https://github.com/JEschete/VS-NativePort/commit/2791fe733deeb91d1e4b98f8fc79074348af08da)).
Reset/forget now retires reserved texture pages even before upload completes;
ordinary release remains ready-only
([117d02c](https://github.com/JEschete/VS-NativePort/commit/117d02ca2de7d50fb4f12459e080526473712954)).
Focused live-render tests also show that authored composition edits change
render output and edits to both native indexed atlases reach the texture upload
without repacking GIM
([f1ada83](https://github.com/JEschete/VS-NativePort/commit/f1ada83e9de8ed6289b65342f76d24b49faf2814)).

At this checkpoint, Debug and Release `[render-gim]` each pass 532 assertions
in 36 cases;
`python tools\test\regression.py static` reports 0 regressions, and changed
source quality reports 0 new findings. Exact-revision CI for `407fb9fcc`
passed: [run 49629473116](https://github.com/JEschete/VS-NativePort/actions/runs/49629473116).
The reproduction and verification details are on the
[#209 checkpoint comment](https://github.com/JEschete/VS-NativePort/issues/209#issuecomment-7746772973).

A controller-driven New Game route now confirms a live room-entry request for
the ENKEI GIM and presents its castle image. This is one adopted story path,
not full story/credits/background parity. DuckStation captures did not leave
the title screen, and cancellation/re-entry remain unverified. The generic
#209 retirement gate still needs confirmation; the EC-04-T-EVT ledger row is
already marked retired by #202.

The `work/562-489` worktree (`VS-NativePort-side`) carries the other agent's
open [#489](https://github.com/JEschete/VS-NativePort/issues/489) work; leave
it alone.

Owner direction: only owner decisions block. Log missing prerequisites as
issues, finish them and return to the ordered issue. Assemble coherent changes
before focused validation; keep `build\` limited to current binaries, tools,
saves and evidence needed for the active issue.

## Next step

Proceed to [#211](https://github.com/JEschete/VS-NativePort/issues/211) per
the #217 handoff order; keep #209 open. Return to #209 for matched
story/credits/background reference output, controller-driven cancellation and
re-entry, and its remaining preservation and retirement gates. Do not close
#209 on conversion, synthetic fixtures, one story route or successful CI
alone. Then continue with [#213](https://github.com/JEschete/VS-NativePort/issues/213)
and [#212](https://github.com/JEschete/VS-NativePort/issues/212).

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
