# Asset Pipeline: seeded ETM region cold read (#207)

[Asset pipeline index](../ASSET_PIPELINE.md) · [Character models](CHARACTER_MODELS.md) · [Actor texture animation](ACTOR_ANIMATION.md) · [Animation set cold read](ANIMATION_SETS_COLD_READ.md)

The cold read covers the 80 `OBJ\*.ETM` sheets. Each sheet is converted to one 8-bit region per model it draws
(`textures\actors\<sheet>\<model>.png` plus `.image.json`, `etm-png` 2), 210 regions in all. A set entry's actor
model reads its region through `texture_region` in `animation-sets\<set>.json`, from line `origin_y`. Records fall into
two families:

- **Region:** the pixels a face draws. Kinds are a whole region image (210) and a cell, one frame of a channel's
  default sheet as the binding actor's layout places it in the region (3,570).
- **Binding:** which region an actor reads, and from which line. The kind is a `texture_region` (210); 156 actor
  models have none and draw no facial frames.

A channel's default sheet is the overlay the game's fallback picks (`kFallbackSheetOverlays`): channel 0, the mouth,
fills overlay 5; channel 1, the eyes, fills overlay 7. Frame *n* sits at the channel's cell origin, column
*n* mod `columns`, row *n* div `columns`, each cell the overlay's size (`TextureFramePixels`). The sheets stack: the
eyes start at line 0 and the mouth below them, so a sheet's cells end at the region's bottom or where the other
sheet starts (`etm_default_cells`).

For each family, Python `random.Random("207:etm-<family>:1")` put the kinds in a seeded order. It then picked one
record of each kind in that order, five distinct records per family (`etm_cold_read_sample`,
`tools\test\test_content_schemas.py`).

Each table row gives the record, its values, what the game does with them and one authoring edit.
[etm-cold-read-edits.json](../../Native/Tests/data/models/etm-cold-read-edits.json) holds each edit: the pixel
operations with the region's SHA-256 before and after, or the binding's old and new value. Cells are
`[x, y, width, height]` in region texels. Model names are the models' glTF `display_name`.

#### Region

| Record | Values | Meaning and edit intent |
|---|---|---|
| "Actor model OBJ/82.SHP", `image.actor-texture.scene-manor-occupation.dinas-walk-demo-actor` (`OBJ/E003.ETM` from byte 24,580, 64 lines) `/channels/0/frames/3`, read by `animation-set.scene-manor-occupation` entry 4 | cell [0, 29, 40, 15]: a half-open mouth, with a lit tooth right of centre | Mouth frame 3 of 9 (3 columns from line 14). Mirror the cell so the tooth shows left of centre. |
| Ashley Riot, `image.actor-texture.chamber-of-reason-2.ashley-riot` (`OBJ/E030.ETM` from byte 4) | 126 × 64: 8 eye frames (4 columns of 30 × 9 from line 0) and 9 mouth frames (3 columns of 42 × 14 from line 18) | Give Ashley a fourth mouth row: make the region 74 lines and copy mouth row 0 to line 60, frames 9-11. Before the edit, frame 9 lies past the region. The ETM is refused, because Ashley's lines run into the next region, chamber-of-reason-sydney-texture-actor, from byte 0x2004. |
| "Actor model OBJ/07.SHP", `image.actor-texture.scene-picnic-vision.family-farewell-garden-actor` (`OBJ/E01F.ETM` from byte 8,196) `/channels/0/frames/2`, read by `animation-set.scene-picnic-vision` entry 1 | cell [80, 24, 40, 12]: the mouth half-open | Mouth frame 2 of 9 (3 columns from line 24). Copy frame 0's closed mouth into it, so the frame keeps the mouth shut. |
| Ashley Riot, `image.actor-texture.return-to-the-land.ashley-riot` (`OBJ/E021.ETM` from byte 4) | the same 126 × 64 pixels as every Ashley region (45 sheets) | The same fourth mouth row as record 2. Ashley is the only region in this sheet, so the edited region rebuilds a 74-line ETM. |
| "Actor model OBJ/7C.SHP", `image.actor-texture.chamber-of-reason-2.chamber-of-reason-texture-owner` (`OBJ/E030.ETM` from byte 16,388) `/channels/0/frames/1`, read by entry 4 | cell [38, 16, 38, 16]: a bearded mouth with two orange pixels, indices 122 and 123, at (57, 23) and (57, 24) | Mouth frame 1 of 9 (3 columns from line 16). Recolour 122 to 49 and 123 to 47 inside the cell to remove the stray pixels. The region also uses index 175, past its 160-entry palette. |

#### Binding

| Record | Values | Meaning and edit intent |
|---|---|---|
| `animation-set.scene-picnic-aftermath` `/entries/4/actor_models/0/texture_region` | "Actor model OBJ/78.SHP" (`garden-memory-picnic-actor`) reads `garden-memory-picnic-actor` from line 0 | Its sheet also holds Ashley's region, and the two faces share a layout. Give it Ashley's face: `model` `model.character.ashley-riot`. Mouth frame 0 then draws Ashley's mouth. |
| `animation-set.rue-crimnade` `/entries/3/actor_models/0/texture_region` | Ashley Riot reads `ashley-riot` from line 0 | Start 18 lines lower: `origin_y` 18. Eye frame 0 then reads the top of the mouth sheet. |
| `animation-set.scene-family-farewell-entry` `/entries/5/actor_models/0/texture_region` | "Actor model OBJ/05.SHP" (`family-farewell-picnic-actor`) reads `family-farewell-picnic-actor` | Read the region of "Actor model OBJ/07.SHP", whose cells start at the same lines: `model` `model.character.family-farewell-garden-actor`. Its mouth cells are 12 lines high, not 14, so mouth frame 0 draws two lines of the next row. |
| `animation-set.those-who-fear-the-light` `/entries/0/actor_models/0/texture_region` | Sydney reads `sydney` from line 0 | Sydney's eye frames are 4 columns of 28 × 8. Start one row lower: `origin_y` 8. Eye frames 0-3 then draw frames 4-7. |
| `animation-set.room-of-cheap-red-wine` `/entries/0/actor_models/0/texture_region` | Ashley Riot reads `ashley-riot` | Read Mandel's region: `model` `model.character.mandel`. The cells stay Ashley's (eyes 30 × 9, mouth from line 18), so eye frame 0 draws part of Mandel's 30 × 10 eye frame. |

#### How the edits are checked

The `[extract]` test "Each seeded ETM cold-read edit rebuilds and draws" (`Native\Tests\src\EtmColdReadTests.cpp`)
reads each record from the extracted data. For a region record it requires that:

- the region hashes as recorded before the edit, and the edited pixels hash as recorded after it;
- the original and edited regions pass `ValidateImage` and read back unchanged through `EncodeImageFiles` and
  `DecodeImageFiles`;
- the sheet's original regions rebuild its ETM byte for byte. With the edit, the sheet is refused with the recorded
  error, or it rebuilds and holds the edited pixels at the region's offset;
- the frame draws the recorded cell, through the binding actor's layout and the set's resolved textures
  (`ResolveAnimationSetTextures`, `ChannelCellSheet`, `TextureFramePixels`). It draws the edited pixels, and they
  differ from the original's.

For a binding record it requires that:

- each value before the edit is the recorded one, the edited set differs from the original and undoing the edit
  restores it;
- the edited set still writes the disc ESQ byte for byte: a binding is authoring data, not part of the ESQ;
- the frame draws different pixels after the edit.

`EtmColdReadTests` in `tools\test\test_content_schemas.py` repeats the seeded sampling and requires the sample to pick
the fixture's records. It applies each pixel edit to the extracted region and requires the recorded hashes, and it
validates each edited set against its schema. A converter change that moves the sampled records fails it, and the
records are read again.

The live test "Native facial frames read regions wider and taller than an ETM sheet"
(`Native\Tests\src\ModelGeometryTests.cpp`) draws a facial frame from line 280 of a 320 × 300 region through the
queued texture copy the game presents.

#### Findings

- Channel 1 is the eyes and channel 0 the mouth. All 210 regions are 8-bit. Indices past the 160-entry palette (the
  175 of record 5) take their colours from the run-time CLUT, which the converted palette does not hold; previews draw
  them transparent.
- An ETM holds no region headers: its regions run back to back. A region may grow only if it is the last in its sheet
  (record 4), up to the 256 lines an ETM can hold. A taller region elsewhere (record 2) is native-only data: it draws,
  but the ETM refuses it, naming the region it would overrun. Extra frames go below the last row of cells.
- Every binding in the data reads from line 0. `origin_y` is an authoring choice that selects rows of the region
  (records 7 and 9).
- A region is laid out for whoever reads it. A binding to another model's region keeps the reader's cells, so the
  faces line up only when the layouts match (records 6 and 8 against record 10).
- Ashley's region is identical in all 45 sheets that hold it. An edit to one changes only that sheet.
- No controller run has used these cold-read edits. A production edit of one actor's region was verified in the
  #207 evidence; the owner covers runtime behaviour by playtesting.
