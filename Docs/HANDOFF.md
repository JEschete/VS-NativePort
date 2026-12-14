# Current Handoff

## Current revision and work

Branch: `main`. Steps 1–31 of the
[#217](https://github.com/JEschete/VS-NativePort/issues/217) order are done.
Step 32, effect packages
([#216](https://github.com/JEschete/VS-NativePort/issues/216)), is in
progress. Phase A converted the 290 `EFFECT\ENNN.P` packages to typed
`effects\<slug>.json` definitions with a byte-exact offline import. Phase B
binds production from those definitions: `Effects::BindLiveEffectPackage`
builds sprites, particles, curves, script, transforms, timelines, vibrations,
the sound bank and the stream before binding any of them, and refuses a bad
package whole. The raw `.P` binders (`PackageExtents`, `TextureBindings`,
`PFile`) and their 20 catalog functions are retired (ASSET_PIPELINE §6.11).
Fixing revisions, commands and exact-revision CI are on the issues, not in
this document.

The `work/562-489` worktree (`VS-NativePort-side`) carries the other agent's
open [#489](https://github.com/JEschete/VS-NativePort/issues/489) work; leave it
alone.

Owner direction: only owner decisions block. Log missing prerequisites as
issues, finish them and return to the ordered issue. Assemble coherent changes
before focused validation; do not repeat broad checks after individual edits.
Keep `build\` to the current work (`.github\WORK_PROCEDURES.md`). Subagents use
only Opus 5.5, GPT-6 Astra or GPT-6.1 Sol.

## Next step

#216 Phase C: validate the cross-references and budgets inside a package
before publication; move `actions.csv` `effect_package` and event references
to effect ids; then the lifecycle tests, a native edit through the real
consumer, controller-action traces and the D26 cold read. After #216: #209,
#211, #213 and #212.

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
