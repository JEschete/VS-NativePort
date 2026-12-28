# Asset Pipeline: title images

[Asset pipeline index](../ASSET_PIPELINE.md)

Title images follow the image rules of §6.4 ([IMAGES.md](IMAGES.md)).

#### Upgrading interface artwork

On a root with numbered title pages and ending illustrations run
`VS.Extract ui-authoring <datadir>`. This upgrades just the existing owners.
`images` and `authoring` include the same migration; fresh extraction writes
the new identities directly. The upgrade checks ownership and source hashes,
moves each PNG and its companions, and updates the [credits](CREDITS_TIMELINE.md)
hold keys and events, title file-list font and palette preview references
together. Custom labels, glyph advances, timings and offline import records stay
with their owners. The previous names are compatibility inputs only.
Restore missing files and resolve conflicts before retrying. An unforced
reimport does not replace edited siblings to recover a missing plane
([#676](https://github.com/JEschete/VS-NativePort/issues/676)).

### 6.4.3 Title images (#62, #498)

`VS.Extract images <datadir>` runs the `title-png` converter (version 2) on
`TITLE/TITLE.PRG`. It writes eleven images under `textures\title\`, each a PNG at its true depth with an
`.image.json` sidecar. Only the importer and comparison tests decode the original background run.
The title loads each image by id from the open `DataStore` (`Title/TitleArt.hpp`).
`MenuScene` owns the background and strip pixels, blends the copyright before sampling the overlapping
backdrop, and recolours the indexed labels and outlines on palette changes. It releases the target before
the shared file picker opens ([#556](https://github.com/JEschete/VS-NativePort/issues/556)). The eight module-image globals
(G02019-G02024, G02089, G02143), their `ModuleData.cpp` spans and the `Title/Credits` and `Title/TitleScreen`
headers are retired.

| Id (`image.title.`) | Source (TITLE.PRG) | Image | Original placement |
|---|---|---|---|
| `publisher` | G02143, palette at 0xA70C, pixels at 0xA72C | 4-bit 256x48, 1 palette | palette (320,64) 16x1; pixels (320,0) 64x48 |
| `developer` | G02019, pixels at 0xBF2C, then 2 palettes | 4-bit 128x13 | (0,240) 32x14, pixels then both palettes |
| `background` | G02020, encoded run at 0xE2D4, halfwords 0-278527 | direct 544x512 | (480,0) 544x512 |
| `menu-strip` | G02020, same run, halfwords 278528-313343 | direct 544x64 | (0,448) 544x64 |
| `copyright` | G02021 at 0x449A8 | direct 180x24 | blended over the captured background |
| `save-menu-primary-font` | G02022 at 0x46B68, 16 palettes after the pixels | 4-bit 256x220 | (832,0) 64x224 |
| `save-menu-secondary-font` | G02022 at 0x4DB68, 16 palettes after the pixels | 4-bit 256x220 | (896,0) 64x224 |
| `debug-font` | G02023 at 0x54B68, 16 palettes after the pixels | 4-bit 256x154 | (960,66) 64x158 |
| `save-menu-icons` | G02024 at 0x59A68 | 4-bit 256x224, pixels only | (768,0) 64x224 |
| `save-menu-labels` | G02024 at 0x60A68 | 4-bit 256x256, pixels only | (448,256) 64x256 |
| `save-menu-background` | G02089, palette at 0x68A68, pixels at 0x68C68 | 8-bit 192x240, 1 palette | palette (768,227) 256x1; pixels (672,256) 96x240 |

The sidecar's provenance keeps the source, its SHA-256, the byte offset and the VRAM placement. The two pixel-only UI
pages name `save-menu-secondary-font` palette row 12 as their preview palette. The shared file picker uses only their
pixels. Comparison fixtures preserve the original pixel and palette order.

**Decisions:**

- **One encoded run, two images.** The run decodes to 313344 halfwords: the 544x512 title background and the 544x64
  menu strip. An image is at most 512 rows (§6.4), so the run becomes two images. The decoder refuses a run that
  does not fill its 544x576 image exactly. The title used to decode the run into a heap workspace in the same frame
  as its uploads; it now binds the converted pixels in that frame, so the workspace is retired and visible timing
  is unchanged.
- **Debug font rows.** The module-image span ended at the UI pages, 4 rows short of the 158-row upload, and the old
  upload sent 154 rows with a warning. The converted image holds the 154 pixel rows and the 16 palettes after them,
  which fill the rest of the rectangle, so all 158 rows upload.
- **Save font.** The primary page is the atlas for the [title file list](SAVE_SCREEN_ASSETS.md).
  `image.ui.save-font` and `font.ui.save` are the separate, editable [prompt font](TEXT.md)
  from the English bank of G02022. Its smaller pixel area and eight palette rows
  are not interchangeable with either full page. The [upgrade](#upgrading-interface-artwork)
  preserves independent edits. The icon and label pages are named for the visible
  artwork at the two upload locations, not for a numbered hardware page.
- **Blank pages.** The retail bytes of `save-menu-secondary-font` and `debug-font` pixels are all zero; their images are
  blank and their palettes carry the data.
- **Developer tail.** The ledger's G02019 span is 9128 bytes; the logo uses its first 896 (832 pixel bytes and
  the first palette row). The image keeps 832 pixel bytes and both palettes; the remaining bytes are not read.

**Refusals:** a missing image, a damaged PNG or sidecar, and an image of another size, depth or palette count refuse
with the image id and the reason. The title logs the refusal without falling back to module
bytes. An authored replacement of the same size reaches the title without code changes.

The tests (`[title-art]`, `[title-menu]`) cover the decoder, the round trip of every image, the parts the title
uploads, the refusals, an authored replacement, and halfword-identical uploads against the extracted TITLE.PRG.
Evidence is on #62 (`VR-TITLE-ART-CONVERSION`).

#### 6.4.3.1 Seeded title-art cold read

Python `random.Random("62:title-art:1").sample` over the eleven sorted title image stems selected these five
records. Each was read against TITLE.PRG: the PNG indices equal the source pixels, and the PNG palette equals the
source palette row expanded from 5 to 8 bits per channel.

| Image | Values | Edit intent |
|---|---|---|
| `developer` | 4-bit 128x13 at offset 48940 (0xBF2C); 2 palettes, first row `0x8000, 0x0842, 0x0C63, 0x18A5`; 16 distinct indices | Recolor the logo in its palette rows; both rows upload under the pixels. |
| `save-menu-background` | 8-bit 192x240, palette at 0x68A68 starting `0x8000, 0xFFFD, 0xFFFC, 0xFFFB`; 155 distinct indices | Repaint within its 256-color palette; size and depth are fixed by the upload. |
| `save-menu-labels` | 4-bit 256x256 pixels at 0x60A68, no palette of its own; preview `save-menu-secondary-font` row 12 | Edit the indices only; its colors come from the font page's palettes. |
| `save-menu-secondary-font` | 4-bit 256x220 at 0x4DB68, all-zero pixels; 16 palettes, row 12 starting `0x0000, 0x8C63, 0x90A7, 0x910D` | Its palettes color the UI pages; drawing pixels here adds glyphs to an unused page. |
| `copyright` | direct 180x24 at 0x449A8; 1624 zero halfwords, none with the STP bit | Edit as 16-bit color; the title blends it channel by channel over the captured background. |
