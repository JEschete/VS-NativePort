# Current Handoff

## Current revision and work

Last verified code revision before this documentation-only handoff update:
`d35bdc98678a6213f56770ab00883d561268f8b7` on `main`. Exact-revision CI
passed both jobs:
[run 49650109742](https://github.com/JEschete/VS-NativePort/actions/runs/49650109742).

The #211 DIS image checkpoint converts 28 named images across the 22 configured
`SMALL/*.DIS` files to PNG and sidecars under `textures/dis`. Conversion
reconstructs the original source bytes, including IQ.DIS's trailing 64-record
payload. The content ledger marks IQ.DIS partial until its challenge table is
native. The typed challenge catalog, production consumer migration and
challenge/result-flow verification remain open. The checkpoint was verified
in Debug and Release with 93 `[content-images]` cases and 11,366 assertions
each; Python ledger tests passed 18 cases, source quality reported 0 new
findings, the ledgers reported 0 violations, and the static regression check
reported 0 regressions. Details are recorded in the
[#211 checkpoint comment](https://github.com/JEschete/VS-NativePort/issues/211#issuecomment-7750172186).

Issue #209 (GIM) remains open. A controller-driven New Game route presents
ENKEI.GIM; a follow-up Start-skip route releases it and loads subsequent GIMs
again. Matched story/credits/background reference output is still unverified:
the approved accessibility capture of portable DuckStation and its disc picker
timed out, and skip-time native frames are black. Existing conversion,
reset/forget retirement, composition/atlas edit evidence and the new
controller-route trace are recorded in the
[#209 checkpoint comments](https://github.com/JEschete/VS-NativePort/issues/209#issuecomment-7746772973)
and [controller-route update](https://github.com/JEschete/VS-NativePort/issues/209#issuecomment-7750915536).
The generic #209 retirement gate still needs confirmation; the EC-04-T-EVT
ledger row is already marked retired by #202.

The `work/562-489` worktree (`VS-NativePort-side`) carries separate open
[#489](https://github.com/JEschete/VS-NativePort/issues/489) work; leave it
alone. Only owner decisions block. Log missing prerequisites as issues, finish
them and return to the ordered issue. Keep `build\` limited to current
binaries, tools, saves and evidence needed for active work.

## Next step

Continue in #217 order: obtain matched #209 story/credits/background reference
comparisons through an approved capture path. The controller skip/re-entry path
is demonstrated for one story route, but does not establish visual parity or
all consumers. If the reference UI remains blocked, continue #211's native IQ
challenge catalog and production consumers while keeping #209 open. Continue
next with
[#213](https://github.com/JEschete/VS-NativePort/issues/213), then
[#212](https://github.com/JEschete/VS-NativePort/issues/212). Do not close an
issue on conversion, synthetic fixtures, a single route or successful CI
alone.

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
