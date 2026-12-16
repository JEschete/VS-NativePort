# Current Handoff

## Verified code revision

`da1653a45` on `main` completes
[#213](https://github.com/JEschete/VS-NativePort/issues/213) (closed): the
manual loads its help art from the converted help atlases, with topic-named
ids. The issue holds the capture comparison, edit demonstration, cold read,
test, quality and CI evidence.

## Current state

Choosing a manual topic calls `Content::LoadHelpArt`, which packs the topic's
`atlas.ui.help.<topic>.<depth>` atlases (`help-atlas-png` 3) into tile words
and CLUT colours by grid slot; `UploadHelpArt` copies them to the manual's
VRAM grids. No HF1 file is read and EC-04-T-HF1 is retired. Editing
`textures\ui\help\help-<topic>-indexed8.png` together with its
`.palettes.png` (row 0 must equal the PNG palette) changes the in-game
illustrations without repacking.

HF0 pages (text, sprite placement, CLUT binding, diagram lines, timing) still
come from the disc HF0 files. Their illustration records name tiles by grid
slot, so the atlas `source_index` and CLUT slot are the compatibility binding
until #212.

Manual captures: from the first save, `--press
1000:Start,1300:Circle,1600:Circle,1800:Up,1900:Circle,2100:Triangle`, six
Downs at 2200-2500, Circle at 2600 opens the topic list; Circle at 3000 opens
Basic Controls, or nine Downs from 2900 then Circle at 3250 opens Puzzle
Cubes. `T:Square,T+1:Square+Down` turns a page. Release builds disable the
game log; use Debug for `menu.manual` refusals.

Reference emulation uses RetroArch, not DuckStation.

## Next ordered work

Continue with [#212](https://github.com/JEschete/VS-NativePort/issues/212)
(typed HF0 page conversion and production help presentation, binding pages
to the help-atlas sprite and palette ids), following #217.

## Open limits

- The page-space renderer and the manual's VRAM grids remain EC-01
  compatibility debt.
- `quality.py --tidy` still reports committed findings missing from the
  baseline outside `HelpAtlas.cpp`
  ([#630](https://github.com/JEschete/VS-NativePort/issues/630)); CI runs
  without tidy.
- Debug shared-catalog startup cost remains; production capture evidence uses
  optimized builds alongside focused Debug validation.
