# Current Handoff

## Current work

`main` after `0ec7c77af`: [#647](https://github.com/JEschete/VS-NativePort/issues/647) removed G01904 and
G00032. Hits extend beyond the imported pair. Equipment changes and [costs](https://github.com/JEschete/VS-NativePort/issues/647#issuecomment-8096836787)
use native widths. Actor reach and recovery bonus use the full byte; native saves retain 32-bit recovery
separately from the original card record.

## Next step

Finish controller parity for #647, then continue [#648](https://github.com/JEschete/VS-NativePort/issues/648).
Keep the historical test names and the regression baseline intact. Use focused Catch2 selections and run
data-dependent checks in Release, not a full Debug suite.

## Open limits

- EC-04-T-ACTION remains open pending final replay parity. A combined weapon extent above 255 is refused
  at the targeting boundary rather than wrapped.
- The legacy card writer has no live caller. Native saves are the in-game path; the external combat player
  does not establish learning, save or card acceptance.