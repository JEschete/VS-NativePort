# Current Handoff

## Current work

`main` after `3e8c92491`: [#647](https://github.com/JEschete/VS-NativePort/issues/647) removed G01904 and
G00032. Categories, hit handlers and primary effects are named, and [hit sequences](https://github.com/JEschete/VS-NativePort/issues/647#issuecomment-8096451980)
can extend beyond the import pair. Pending equipment changes now use native stat widths.

## Next step

Continue #647 before [#648](https://github.com/JEschete/VS-NativePort/issues/648). Finish action costs,
range and recovery delays.
Keep the historical test names and the regression baseline intact. Use focused Catch2 selections and run
data-dependent checks in Release, not a full Debug suite.

## Open limits

- EC-04-T-ACTION remains open. Release controller replays cover stock damage, a cost and hit edit, an
  independent status-rule edit and a native-only action. Debug replay parity and independent controller
  acceptance remain outstanding. See [#647](https://github.com/JEschete/VS-NativePort/issues/647).
- The legacy card writer has no live caller. Native saves are the in-game path; the external combat player
  does not establish learning, save or card acceptance.