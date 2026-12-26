# Current Handoff

## Current work

`main` from `bdfaf8cb7`: [#648](https://github.com/JEschete/VS-NativePort/issues/648) is in progress.
Items and workshop results share definitions. Assembled weapon selection no longer needs a numeric
blade name. [Authored item use, equipment, save and combat](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8100506729)
work through normal controller inputs. Original card packaging must refuse native-only identities before
changing the output image.

## Next step

Use the [authored chest reproduction](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8100202038)
to bring native text into the live loot list and information box. Preserve the foreground cursor and icon
layers, then follow the same bindings through inventory, container, workshop, status and rename. Keep
the stock comparisons and use focused checks, not a full Debug suite.

## Open limits

- The targeting volume accepts combined weapon extents through 255; larger sums are refused rather than wrapped.
- The native GPU text primitive is not yet the live menu destination (#636). The authored tonic row
  and help are missing. Do not substitute the topmost compatibility queue for ordered row text.
- The legacy card writer has no live menu caller. Native saves are the in-game path. Keep card
  refusal verification separate from successful save and reload.
- Both-configuration replay parity remains a package-boundary gate.