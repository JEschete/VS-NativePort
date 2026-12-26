# Current Handoff

## Current work

`main` after `2108a8149`: [#647](https://github.com/JEschete/VS-NativePort/issues/647) removed G01904 and
G00032. Hit sequences extend beyond the import pair. [Equipment changes](https://github.com/JEschete/VS-NativePort/issues/647#issuecomment-8096593039)
use native stat widths. Catalog costs now travel separately from availability through AI, battle and menus.

## Next step

Continue #647 before [#648](https://github.com/JEschete/VS-NativePort/issues/648). Finish actor reach and
recovery delays, including combined range, timer accumulation and persistence boundaries.
Keep the historical test names and the regression baseline intact. Use focused Catch2 selections and run
data-dependent checks in Release, not a full Debug suite.

## Open limits

- EC-04-T-ACTION remains open. Release controller replays cover stock damage, a cost and hit edit, an
  independent status-rule edit and a native-only action. Debug replay parity and independent controller
  acceptance remain outstanding. See [#647](https://github.com/JEschete/VS-NativePort/issues/647).
- The legacy card writer has no live caller. Native saves are the in-game path; the external combat player
  does not establish learning, save or card acceptance.