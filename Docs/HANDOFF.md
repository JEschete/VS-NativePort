# Current Handoff

## Current work

`main` at `c76ccea0b`: [#500](https://github.com/JEschete/VS-NativePort/issues/500)
is active. [Item catalogs](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8120582259)
and [composed lines](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8120955871)
are in use. MAINMENU binds the current item catalog. The two-frame menu
entrance belongs to presentation, not a simulated read or repeated poll.

## Next step

Use the [text contract](pipeline/TEXT.md) and [menu roles](pipeline/MENU_TEXT.md).
Refresh older extractions without `--force`: `VS.Extract help-pages <datadir>`,
`battle-notices`, `menu-text`, `ending-results`, `authoring`, `save-screen` and
`items`. Continue with shared EVT references and typed progressive dialogue.
Preserve older inline edits and do not publish a partial catalog.

## Open limits

- Event dialogue is not yet retired. A converted dependency does not retire
  a whole program. Stored weapon names and actor display names are distinct
  from table contents.
- [Event code inventory](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8118762080):
  preserve alternate-bank drawing, unbanked justification and reveal timing.
  The width reader can count glyph-valued operands of skipped controls.
  Do not infer translations from transparent cells.
- Keep [ordered field layers](https://github.com/JEschete/VS-NativePort/issues/667#issuecomment-8118465794)
  live through the display swap. Software inputs still belong to
  [EC-01](plan/EC_REGISTER.md#ec-01-gpu-packet-interpreter-and-page-image-renderer).
  The independent targeting-volume guard still refuses combined weapon extents above 255.
