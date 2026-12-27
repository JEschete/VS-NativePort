# Current Handoff

## Current work

`main` at `caa80760f`: [#500](https://github.com/JEschete/VS-NativePort/issues/500)
is the active assignment. [Break Arts](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8118898997)
and [Battle Abilities](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8119135553)
use semantic labels, descriptions and owned action names. The last indexed
programs are Magic (including action inspection) and Map. Their changes
remove fixed action names, map name tables and the cached Paling bytes.
The feathered-row [W correction](https://github.com/JEschete/VS-NativePort/issues/669#issuecomment-8119069244)
is intentional.

## Next step

Use the [text contract](pipeline/TEXT.md) and [menu roles](pipeline/MENU_TEXT.md).
Refresh older extractions without `--force`: `VS.Extract help-pages <datadir>`,
`battle-notices`, `menu-text`, `ending-results` and `authoring`. Keep each
program's contribution separate and its reconstruction offline. Continue
with MCMAN. Map room names come from area definitions, not chooser labels;
the file summary still encodes those names and needs the same native labels.

## Open limits

- The shared ITEMHELP and ITEMNAME readers, MCMAN file screens and progressive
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
