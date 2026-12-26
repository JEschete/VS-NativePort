# Current Handoff

## Current work

`main` at `9f9efeea1`: [#647](https://github.com/JEschete/VS-NativePort/issues/647#issuecomment-8097647045)
retires EC-04-T-ACTION. [#648](https://github.com/JEschete/VS-NativePort/issues/648) is next: item use,
presentation and equipment identity.

## Next step

Bind item actions by identity and carry the selected stack through commit and cancellation. Verify stock
shortcut use and authored item references before removing the remaining numeric presentation paths.
Keep the historical test names and the regression baseline intact. Use focused Catch2 selections and run
data-dependent checks in Release, not a full Debug suite.

## Open limits

- The targeting volume accepts combined weapon extents through 255; larger sums are refused rather than wrapped.
- Item names/help must preserve row ordering at the native presentation destination (#636).
- The legacy card writer has no live caller. Native saves are the in-game path; the external combat player
  does not establish learning, save or card acceptance.