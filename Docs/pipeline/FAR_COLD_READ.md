# Asset Pipeline: seeded FAR cold read (#210)

[Asset pipeline index](../ASSET_PIPELINE.md) · [FAR background layouts](BACKGROUNDS.md) · [Images](IMAGES.md)

### 6.4.1.1 Seeded FAR cold read

The cold read covers the four converted `backgrounds\<slug>.background.json` layouts and their 288 cells. Records
fall into two families:

- **Layout:** the whole document: its grid, cell size and image binding (4 records).
- **Cell:** one entry of `cells`: the image rectangle it samples and its corner colours (288 records).

For each family, Python `random.Random("210:far-<family>:1")` put the layouts in a seeded order, then picked records
in that order, five distinct records per family or every record when the family has fewer
(`far_cold_read_sample`, `tools\test\test_content_schemas.py`). The layout family has four records, so it covers
every layout. A cell is `cells/<i>`, row `i` div `columns`, column `i` mod `columns`.

Each table row gives the record, its values, what the game draws from them and one authoring edit.
[far-cold-read-edits.json](../../Native/Tests/data/backgrounds/far-cold-read-edits.json) holds each edit as JSON
pointers with the old and new values, and whether the edited layout still encodes to an original FAR. Texels are
inclusive endpoints in image pixels; colours are 1/128 units, 128 neutral.

#### Layout

| Record | Values | Meaning and edit intent |
|---|---|---|
| `background.castle-silhouette` | 8 × 4 cells of 32 units, `image.bg.castle-silhouette` (128 × 256) | A 256 × 128 castle skyline folded into a 128-wide image: columns 0-3 sample image lines 0-127 and columns 4-7 lines 128-255. Row 3 fades to black at its bottom corners. Draw it twice as large: `cell_size_units` 64. The texels stay, so each texel covers 2 units and the 1,024-unit wrap repeats the grid twice, not four times. The FAR refuses it: the FAR has no cell size. |
| `background.grey-clouds` | 8 × 12 cells, `image.bg.grey-clouds` (256 × 128) | Rows 0-4 are bands of cloud. Rows 5-8 repeat them mirrored left to right as a reflection, rows 5-6 also upside down. Rows 9-11 are disabled and show the black backdrop. Rebind the picture: `image_id` `image.bg.sun-on-horizon`. The same cells sample the sun sheet, whose 256 × 256 pixels hold every rectangle. The FAR is unchanged: it holds no image reference. |
| `background.dark-clouds` | 16 × 4 cells of 32 units, `image.bg.dark-clouds` (256 × 256) | A 512 × 128 cloud band folded like the castle: columns 0-7 sample lines 0-127, columns 8-15 lines 128-255. Refold the same 64 cells as 8 × 8: `columns` 8, `rows` 8. Row-major order puts each original row's left half above its right half, so the band becomes alternating stripes from the two halves of the sheet. The FAR encodes the new grid. |
| `background.sun-on-horizon` | 8 × 12 cells of 32 units, `image.bg.sun-on-horizon` (256 × 256) | The sun over a ridge. Rows 0-4 start their columns at texel 192, so the sheet's right quarter draws first; rows 5-11 start at 0. Row 3 is flipped vertically (lines 95 to 73), row 4 stretches lines 48-67 over 32 units, and row 11 fades to black. Draw it at half size: `cell_size_units` 16. The grid covers 128 × 192 units and repeats eight times across the wrap. The FAR refuses it. |

#### Cell

| Record | Values | Meaning and edit intent |
|---|---|---|
| `background.sun-on-horizon` `/cells/93` (row 11, column 5) | texels 159-191 × 227-255; top corners 128, bottom corners 0 | The bottom of the ridge, fading to black. Lift the bottom corners to 128: this tile no longer fades, so one lit tile shows in the dark row under the ridge. |
| `background.castle-silhouette` `/cells/24` (row 3, column 0) | texels 0-31 × 95-127; bottom corners 0 | Nearly black foreground under the castle, faded further. Disable it: `right` 0, `bottom` 95, so both endpoint pairs are equal (0, 95). The game skips it and the black backdrop shows; the picture looks the same, one primitive fewer per repeat. |
| `background.grey-clouds` `/cells/59` (row 7, column 3) | texels 160 to 128 × 97-112, all corners 128 | Part of the reflection, sampled right to left. Un-mirror it: `left` 128, `right` 160. That tile then shows the clouds the right way round, a visible break in the reflection. |
| `background.dark-clouds` `/cells/3` (row 0, column 3) | texels 95-127 × 0-31, all corners 128 | The fourth tile of the cloud band's top edge. Point it at another part of the sheet: 159-191 × 31-63, two tiles right and one down. That tile shows cloud from lower in the band. |
| `background.sun-on-horizon` `/cells/34` (row 4, column 2) | texels 0-32 × 48-67, all corners 128 | One tile of the stretched band. Sample down to line 79: `bottom` 79. That tile draws 32 lines, one per unit, 12 more than its neighbours. |

#### How the edits are checked

`FarColdReadTests` in `tools\test\test_content_schemas.py` repeats the seeded sampling and requires it to pick the
fixture's records. It applies each edit to the extracted layout and requires that the edit changes the record, the
result is valid against `background-layout.schema.json`, `cells` still holds `columns × rows` entries and every
rectangle lies inside the bound image's sidecar width and height. A converter change that moves the sampled records
fails it, and the records are read again.

The `[extract]` test "Seeded FAR cold-read edits load and draw as their documents say"
(`Native\Tests\src\FarColdReadTests.cpp`) converts the configured disc's four FAR and TIM files into scratch data.
For each record it requires that:

- the fresh conversion reads as the extracted layout, and the layout encodes to its disc FAR byte for byte;
- the room background draw (`DrawRoomBackgroundTiles`), at 16 scroll positions through the 1,024-unit wrap, draws
  each quad as the cell at its grid place, with the cell's size, texels and corner colours, and every enabled cell
  and no disabled one. This holds for the loaded original and the loaded edit;
- the edited layout differs, reads back through `WriteBackgroundLayout`, and encodes as recorded: refused, the disc
  FAR unchanged, or a different FAR that decodes back to the edit;
- a converter rerun keeps the edited bytes and reports all four layouts unchanged;
- the load (`LiveBackgroundHost::LoadBackgroundLayout`) binds the edited image. Rebinding the image draws the same
  quads over different pixels; any other edit draws different quads over the same pixels;
- undoing the edit restores the extracted bytes and the original draw.

#### Findings

- The castle and dark-cloud sheets fold a picture twice as wide as their image: the grid's right half samples the
  image's lower half. An author edits the picture through the cells, not by widening the PNG.
- Mirroring and flipping are reversed endpoints (grey-clouds rows 5-8, sun-on-horizon row 3), and a tile can stretch
  a shorter band (sun-on-horizon row 4). Disabled cells (grey-clouds rows 9-11) leave the black backdrop.
- A cell under a black fade draws nothing visible. Disabling it changes only the primitive count (record 6).
- The image binding is authoring data. Rebinding keeps the FAR byte for byte, and any image whose pixels hold every
  rectangle can be bound.
- The 16- and 64-unit cell sizes are native-only. They load and draw, and the offline FAR encoder refuses them; the
  production reader never encodes a FAR.
- No controller run has used these cold-read edits. The runtime parity of the unedited layouts is in the #210
  evidence; sun-on-horizon and grey-clouds were not reached on a reference route.
