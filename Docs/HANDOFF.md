# Current Handoff

## Current work

`main` at `9e7bfad46`: [#500](https://github.com/JEschete/VS-NativePort/issues/500)
is the active assignment. The shared catalog now drives [lock and targeting notices](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8111924695),
[manual pages](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8112285579),
[topic labels](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8112476994),
[battle commands](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8112910539),
[secondary titles](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8113224021),
[action notices](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8115245658)
and [target summaries and Status](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8115944327).
Keep the [expanded backdrop fix](https://github.com/JEschete/VS-NativePort/issues/666#issuecomment-8115842891).
The [Score menu](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8116058614),
[record lists](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8116529816)
and [rank labels](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8116989526)
are catalog-backed. The current reader migration is MENU12's Setup screen.

## Next step

Follow the [text contract](pipeline/TEXT.md). For existing extractions, run `VS.Extract
help-pages <datadir>`, `battle-notices`, `menu-text` and `ending-results` without `--force`. Use distinct
contributors for new owners; keep original section reconstruction offline. Continue from
Setup to the inventory and loot menus, then the other indexed families.
Retain the native [item](https://github.com/JEschete/VS-NativePort/issues/648)
and [manual](https://github.com/JEschete/VS-NativePort/issues/212) behavior.

## Open limits

- [Extended character audit](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8115492736):
  some event text with unresolved glyphs is referenced by room triggers. Verify actual
  bank, visibility and control behavior; do not infer translations from raw codes.
- ITEMNAME, ITEMHELP, MCMAN, other PRG sections and typed progressive event
  dialogue are not fully adopted. Catalog dependencies do not retire entire modules.
  Per-actor display-name views and player-entered weapon names are separate sources.
- [EC-01](plan/EC_REGISTER.md#ec-01-gpu-packet-interpreter-and-page-image-renderer)
  still tracks the mixed field renderer. Preserve ordered glyph placement, not a final
  topmost pass. The independent targeting-volume guard still refuses combined weapon
  extents above 255.
