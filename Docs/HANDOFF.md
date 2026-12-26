# Current Handoff

## Current work

`main` from `17f8fa743`: [#648](https://github.com/JEschete/VS-NativePort/issues/648) is in progress.
[Native equipment, consumables and combat](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8100506729)
and [post-combat save, reload and original card refusal](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8100661342)
are verified. [#498](https://github.com/JEschete/VS-NativePort/issues/498) supplies editable art for
the native UI. The [main menu](https://github.com/JEschete/VS-NativePort/issues/498#issuecomment-8101332866),
[area map and Game Over](https://github.com/JEschete/VS-NativePort/issues/498#issuecomment-8102566657)
use native images. Battle UI, Combat Lab and the Now Loading strip use the system image catalog.
The gameplay overlay owns the screen transition and preserves [the clock update](https://github.com/JEschete/VS-NativePort/issues/658).

## Next step

Separate [live archetype equipment](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8102539601)
from original header bytes. Verify the [save artwork](https://github.com/JEschete/VS-NativePort/issues/498#issuecomment-8102333066)
upgrade through Continue and Data. Use the
[authored chest reproduction](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8100202038)
to verify item names and help in the live loot list. Follow the same bindings through inventory,
container, workshop, status and rename. Use focused checks, not a full Debug suite.

## Open limits

- The targeting volume accepts combined weapon extents through 255; larger sums are refused rather than wrapped.
- The native GPU text primitive is not yet the live menu destination (#636). The authored tonic row
  and help are missing. Do not substitute the topmost compatibility queue for ordered row text.
- UI image conversion does not retire the renderer. The map still captures the prior display and
  the menu still uploads through compatibility APIs. Intro save snapshots are not standalone images.
- [Three original module reads](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8102025195)
  are battle string tables. Compact and variable font metrics still have module owners.
- The legacy card writer has no live menu caller. Native saves are the in-game path. Keep card
  refusal verification separate from successful save and reload.
- Both-configuration replay parity remains a package-boundary gate.