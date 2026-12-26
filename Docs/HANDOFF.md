# Current Handoff

## Current work

`main` from `a0f0e53d1`: [#647](https://github.com/JEschete/VS-NativePort/issues/647#issuecomment-8097647045)
retired EC-04-T-ACTION. [#648](https://github.com/JEschete/VS-NativePort/issues/648) is in progress.
The item catalog binds use actions by identity. The inventory list and shortcut queue a full action
index and the selected stack's checked handle, not a packed import number.

## Next step

Remove the remaining import-only sorting and equipment fields. Follow native item acquisition through
loot, presentation, container transfer and save/reload. Keep the regression baseline intact. Use focused
Catch2 selections and Release data-dependent checks, not a full Debug suite.

## Open limits

- The targeting volume accepts combined weapon extents through 255; larger sums are refused rather than wrapped.
- A native action on an imported stack does not verify a native-only item. Names/help must preserve row
  ordering at the native presentation destination (#636); the topmost compatibility queue cannot do this.
- Workshop, rename, loot, typed equipment appearance and the remaining item hazards are still open.
- The legacy card writer has no live caller. Native saves are the in-game path; the external combat player
  does not establish learning, save or card acceptance.