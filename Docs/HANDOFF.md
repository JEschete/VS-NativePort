# Current Handoff

## Current work

`main` at `d3fd6ddc0`: [#500](https://github.com/JEschete/VS-NativePort/issues/500)
is the active assignment. The shared text catalog drives
[battle and targeting](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8115944327),
[manual pages](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8112285579),
[topics](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8112476994),
[commands](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8112910539),
[action notices](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8115245658),
[Score](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8116989526),
[Setup](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8117430091),
[inventory, loot, Options and Rename](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8118233970)
and [storage](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8118546899).
The MENU1 migration follows the [weapon category correction](https://github.com/JEschete/VS-NativePort/issues/668#issuecomment-8118595199).

## Next step

Use the [text contract](pipeline/TEXT.md) and [menu roles](pipeline/MENU_TEXT.md).
Upgrade existing extractions without `--force`: `VS.Extract help-pages <datadir>`,
`battle-notices`, `menu-text`, then `ending-results`. Keep program-specific
contributors independent and original section reconstruction offline. Continue
from Break Arts to the MENU2 assignment and unlock readers, Magic and Map.

## Open limits

- The shared ITEMHELP and ITEMNAME readers, MCMAN screen assets, remaining
  indexed programs and progressive event dialogue are not fully adopted.
  Catalog dependencies do not retire whole programs. Stored weapon names and
  actor display names are distinct from table contents.
- [Extended code audit](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8115492736):
  room triggers reach event documents with unresolved codes. Check actual
  visibility, bank and control behavior rather than guessing translations.
- Preserve [ordered native field layers](https://github.com/JEschete/VS-NativePort/issues/667#issuecomment-8118465794)
  through the display swap. The software inputs still belong to
  [EC-01](plan/EC_REGISTER.md#ec-01-gpu-packet-interpreter-and-page-image-renderer).
  The independent targeting-volume guard still refuses combined weapon extents above 255.
