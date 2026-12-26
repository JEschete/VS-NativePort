# Current Handoff

## Current work

`main` from `131d1fc58`: [#648](https://github.com/JEschete/VS-NativePort/issues/648) is in progress.
[Native equipment, consumables and combat](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8100506729)
and [post-combat save, reload and original card refusal](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8100661342)
are verified. [Archetype equipment and previews](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8102812305)
now resolve semantic identities without an original header projection.

The main menu, area map, Game Over, [battle UI and loading strip](https://github.com/JEschete/VS-NativePort/issues/498#issuecomment-8102737085)
use native artwork. [Save-screen v2](pipeline/SAVE_SCREEN_ASSETS.md) stores thumbnail indices, not
direct color words. Upgrade existing data with `VS.Extract save-screen <datadir>` without `--force`.
Intro checkpoint icons are independent outputs; their save payloads are not images.

## Next step

Move [compact font metrics and kerning](https://github.com/JEschete/VS-NativePort/issues/498#issuecomment-8102973806)
off the overlapping module copies. Verify both the game and Combat Lab consumers. Keep variable
font advances separate from adjacent pixel expansion data. Use the
[authored chest reproduction](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8100202038)
to verify item names and help in the live loot list. Follow the same bindings through inventory,
container, workshop, status and rename. Use focused checks, not a full Debug suite.

## Open limits

- The targeting volume accepts combined weapon extents through 255; larger sums are refused rather than wrapped.
- The native GPU text primitive is not yet the live menu destination (#636). The authored tonic row
  and help are missing. Do not substitute the topmost compatibility queue for ordered row text.
- UI image conversion does not retire the renderer. The map still captures the prior display and
  the menu still uploads through compatibility APIs. Preserve the [gameplay clock update](https://github.com/JEschete/VS-NativePort/issues/658).
- [Three original module reads](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8102973788)
  are battle strings. Account for their typed aliases before retiring the tables.
- The legacy card writer has no live menu caller. Native saves are the in-game path. Keep card
  refusal verification separate from successful save and reload.
- Both-configuration replay parity remains a package-boundary gate.