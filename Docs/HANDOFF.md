# Current Handoff

## Current work

`main` from `f9484b007`: [#648](https://github.com/JEschete/VS-NativePort/issues/648) is in progress.
[Native equipment, consumables and combat](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8100506729)
and [post-combat save, reload and original card refusal](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8100661342)
are verified. [Archetype equipment and previews](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8102812305)
resolve semantic identities without an original header projection. Save preflight and numbered
script requests [resolve the same registered model](https://github.com/JEschete/VS-NativePort/issues/661#issuecomment-8105143713).

The main menu, area map, Game Over, [battle UI and loading strip](https://github.com/JEschete/VS-NativePort/issues/498#issuecomment-8102737085)
use native artwork. [Save-screen v2](https://github.com/JEschete/VS-NativePort/issues/498#issuecomment-8103386113)
stores indexed thumbnails and independent checkpoint icons. Upgrade with `VS.Extract save-screen <datadir>`
without `--force`. The game and Combat Lab bind [compact glyphs](https://github.com/JEschete/VS-NativePort/issues/498#issuecomment-8103691826)
and [variable advances](pipeline/TEXT.md#menu-and-dialogue-advances-498) for the session. Run
`VS.Extract compact-font <datadir>` and `VS.Extract variable-font <datadir>` after `system-images`.
[Title and Data](https://github.com/JEschete/VS-NativePort/issues/498#issuecomment-8104421681)
have independent file-list advances (`VS.Extract file-fonts <datadir>`).
[Battle notices](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8104910233)
have independent editable pages. Live notifications still read the
[bounded original subjects](https://github.com/JEschete/VS-NativePort/issues/660#issuecomment-8104601631).

[Loot protection and organization](https://github.com/JEschete/VS-NativePort/issues/662#issuecomment-8105613927)
use definition kind. [Loose loot labels](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8106152780)
scroll in place. [Inventory and shortcuts](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8106572745)
and [active and staged container lists](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8106894728)
retain standalone name and help bindings across row copies. [Blank weapon names](https://github.com/JEschete/VS-NativePort/issues/663#issuecomment-8107096522)
resolve the blade label. The editor returns to [Setup](https://github.com/JEschete/VS-NativePort/issues/664)
without closing the parent menu. [Attached parts and workshop results](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8108289335)
use item definition labels. The [workshop picker](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8108618794)
retains blade, grip and gem names and help. [Inventory, storage, Equip, loot and Status](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8109146080)
carry the item label and description through inspection. Preview clones retain
the source instance's own material even when both hands share geometry.

## Next step

Integrate ordered native text with #636. Keep the item glyphs between row
backgrounds and the cursor/icons, including during slides and feathered scrolling.
Keep the [authored chest route](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8100506729)
and the post-combat save independent of stock controls. Use focused checks, not a full Debug suite.

## Open limits

- The targeting volume accepts combined weapon extents through 255; larger sums are refused rather than wrapped.
- The native GPU text primitive is not yet the live menu destination (#636). Native loot layouts
  still use the ordered glyph backend. Do not substitute the topmost queue for ordered row text.
- Registered pointer-only outputs are separated from the typed lists. Shared
  equipment lines still use the original templates; their conversion belongs to #500.
- UI image conversion does not retire the renderer. The map still captures the prior display and
  the menu still uploads through compatibility APIs. Preserve the [gameplay clock update](https://github.com/JEschete/VS-NativePort/issues/658).
- [Three original module reads](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8102973788)
  are battle strings. Account for their typed aliases before retiring the tables. The framebuffer
  transition ramp G00153 is separate from the advances.
- The legacy card writer has no live menu caller. Native saves are the in-game path. Keep card
  refusal verification separate from successful save and reload.
- Both-configuration replay parity remains a package-boundary gate.