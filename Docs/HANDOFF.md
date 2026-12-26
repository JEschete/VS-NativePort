# Current Handoff

## Current work

`main` after `2f17440db`: [#647](https://github.com/JEschete/VS-NativePort/issues/647) removed the rebuilt
action table. AI and physical impacts support native-only actions. Category references retain their identity
and select named policies. Hit effects now select native handlers without loading G00032. Item recovery
and defensive gems read the selected hit without copying two fields.

## Next step

Continue #647 before [#648](https://github.com/JEschete/VS-NativePort/issues/648). Extend the hit sequence
through resolution, reaction and traps; classify equipment, range, delay and cost widths.
Keep the historical test names and the regression baseline intact. Use focused Catch2 selections and run
data-dependent checks in Release, not a full Debug suite.

## Open limits

- EC-04-T-ACTION remains open. Release controller replays cover stock damage, a cost and hit edit, an
  independent status-rule edit and a native-only action. Debug replay parity and independent controller
  acceptance remain outstanding. See [#647](https://github.com/JEschete/VS-NativePort/issues/647).
- The legacy card writer has no live caller. Native saves are the in-game path; the external combat player
  does not establish learning, save or card acceptance.