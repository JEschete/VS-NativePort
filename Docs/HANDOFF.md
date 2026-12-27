# Current Handoff

## Current work

`main` at `d1de1f5f0`: [#500](https://github.com/JEschete/VS-NativePort/issues/500)
is the active assignment. [MCMAN](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8120233817)
and the indexed programs use catalog roles. The item text change covers both
complete sources and the shared actions in inventory, loot and storage.

## Next step

Use the [text contract](pipeline/TEXT.md) and [menu roles](pipeline/MENU_TEXT.md).
Refresh older extractions without `--force`: `VS.Extract help-pages <datadir>`,
`battle-notices`, `menu-text`, `ending-results`, `authoring`, `save-screen` and
`items`. Carry [composed equipment lines](pipeline/ITEM_DEFINITIONS.md) through
list and information owners before removing the item heap and its load calls.

## Open limits

- Equipment descriptions, inspection readers and progressive
  event dialogue still need native ownership. A converted dependency does not
  retire a whole program. Stored weapon names and actor display names are
  distinct from table contents.
- [Event code inventory](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8118762080):
  preserve alternate-bank drawing, unbanked justification and reveal timing;
  do not infer translations from transparent cells.
- Keep [ordered field layers](https://github.com/JEschete/VS-NativePort/issues/667#issuecomment-8118465794)
  live through the display swap. Software inputs still belong to
  [EC-01](plan/EC_REGISTER.md#ec-01-gpu-packet-interpreter-and-page-image-renderer).
  The independent targeting-volume guard still refuses combined weapon extents above 255.
