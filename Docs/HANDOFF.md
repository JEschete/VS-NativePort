# Current Handoff

## Current work

`main` at `2680ca94e`: [#500](https://github.com/JEschete/VS-NativePort/issues/500)
is the active assignment. The [last indexed programs](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8119749165)
were Magic and Map. The MCMAN change moves card messages and location labels
into the shared catalog, including edits in the old standalone document.
File panels and room summaries own native tokens. Keep the
[file-picker footer](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8120039940)
independent of card text layout.

## Next step

Use the [text contract](pipeline/TEXT.md) and [menu roles](pipeline/MENU_TEXT.md).
Refresh older extractions without `--force`: `VS.Extract help-pages <datadir>`,
`battle-notices`, `menu-text`, `ending-results`, `authoring` and `save-screen`.
Continue with the remaining ITEMNAME and ITEMHELP slots. Preserve the
existing item contributors and add separate owners for the extra roles.
Check full slot reconstruction and suffix preservation independently of
runtime formatting.

## Open limits

- The shared ITEMHELP and ITEMNAME readers and progressive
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
