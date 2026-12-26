# Current Handoff

## Current work

`main` from `a04802f52`: [#648](https://github.com/JEschete/VS-NativePort/issues/648) is waiting on
live UI presentation. [Native equipment, consumables and combat](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8100506729)
and [post-combat save, reload and original card refusal](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8100661342)
are verified. [#498](https://github.com/JEschete/VS-NativePort/issues/498) supplies editable art for
the native UI. The [main menu](https://github.com/JEschete/VS-NativePort/issues/498#issuecomment-8101332866),
area map and Game Over choices now load their artwork independently of menu program reads.

## Next step

Finish the [system image and font sources](https://github.com/JEschete/VS-NativePort/issues/498#issuecomment-8100887436),
including the Combat Lab font consumer. Then use the
[authored chest reproduction](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8100202038)
to verify item names and help in the live loot list. Follow the same bindings through inventory,
container, workshop, status and rename. Use focused checks, not a full Debug suite.

## Open limits

- The targeting volume accepts combined weapon extents through 255; larger sums are refused rather than wrapped.
- The native GPU text primitive is not yet the live menu destination (#636). The authored tonic row
  and help are missing. Do not substitute the topmost compatibility queue for ordered row text.
- UI image conversion does not retire the renderer. The map still captures the prior display and
  the menu still uploads through compatibility APIs. Intro save snapshots are not standalone images.
- The legacy card writer has no live menu caller. Native saves are the in-game path. Keep card
  refusal verification separate from successful save and reload.
- Both-configuration replay parity remains a package-boundary gate.