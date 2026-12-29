# Asset Pipeline: textures and images

[Asset pipeline index](../ASSET_PIPELINE.md)

### 6.4 Textures and images (TIM/GIM/FBT/FBC/BIN art → PNG + `.image.json`)

Modding first (D25): the PNG is what an image editor changes, so the PNG is authoritative for colour and transparency. The `<name>.image.json` sidecar holds only what PNG cannot carry. Conversion stays exact: PNG + sidecar reproduce the original 16-bit words, and the round trip (§7) proves it.

The strict TIM and native-image readers/types are in `VS.Content`; the TIM-to-image conversion, PNG/sidecar writers
and manifest writer are in `VS.Extract`. These writers are not part of the runtime Content library. The extractor
writes the native files once. The field-background runtime resolves the converted PNG/sidecar from the manifest and
uploads its pixels and palette; it does not parse the source TIM. Its FAR layout uses the typed JSON reader in
§6.4.1 ([BACKGROUNDS.md](BACKGROUNDS.md)).

Background material (#208): the original draws each FAR tile as an opaque Gouraud-shaded textured quad
(`setPolyGT4`, `2842C.c:497`) with CLUT (768, 238), in the farthest ordering slot over a black full-screen fill. Its
corner colours on the disc are neutral 128 (the texel unchanged) or black (an edge fade). There are no normals or
lights, and the only change to the texture while it is shown is the event script's palette transform.

TIMs inside other files: the shared strict decoder finds TIMs at 4-byte-aligned offsets in the first texture table
of `MAP\*.ZND` zones (texture pages and the CLUT rows the zone copies into the room palette, all 16-bit words), in
`SMALL\*.DIS` (4-bit with 16 palettes, and direct-colour 320 × 224 end screens) and in `ENDING\ENDING.PRG` (4- and
8-bit). Each container's converter adopts its TIMs: zones (§6.9, #517), the clear results' DIS files (below, #62),
the other DIS files (#211) and the ending program's staff-roll art (§6.4.2, #62, #498).
`MENU\*.BIN`, `SYSTEM.DAT` and `TITLE.PRG` hold no raw TIMs. `ENDING\ILLUST06-16.BIN` are compressed TIMs that
`ending-illust-png` decodes (§6.4.2).

**Menu images ([#498](https://github.com/JEschete/VS-NativePort/issues/498)):**
For numbered title or ending artwork, [upgrade the image IDs](TITLE_ART.md#upgrading-interface-artwork).
`VS.Extract menu-images <datadir>`, `images` and full extraction publish these `image.ui.*`
assets under `textures\ui`. Keep each sidecar's STP information and material settings.

- `menu-background-png` version 1: `menu-background.png` (192x240, from `MENU\MENUBG.BIN`)
  and `area-map-background.png` (320x240, from `MENU\MAPBG.BIN`). Both are indexed 8-bit
  with one 256-color palette and additive blending. Only the first uses zero/literal word
  runs on import. Its two 64-pixel margins use palette index zero.
- `game-over-png` version 1: `game-over-choices.png` (96x128, indexed 4-bit, from
  `MENU\GAMEOVER.BIN`). Its four 96x32 panels are Continue, Title and their two highlights.
  Edit `game-over-choices.palettes.png` as four 16-color rows: Continue, Title, shared
  highlight and the glow endpoint. The first two rows are independent even when identical.
  Highlights use average blending. `MENU\MENU7.PRG` supplies the original palettes at
  byte offset `0x8130` and is a hashed import dependency.

Both backgrounds retain their native image and palette through fades and screen changes.
Game Over binds the four rows once and animates the two choice palettes on its
own texture instance ([#636](https://github.com/JEschete/VS-NativePort/issues/636)).
Imports keep valid edits. Back up all three images
before using `menu-images <datadir> --force` to replace damaged or stale data.

**Battle interface and loading strip (#498):** `VS.Extract system-images <datadir>`
imports `BATTLE\SYSTEM.DAT` and the Now Loading section of `SLUS_010.40`
(`system-images-png` version 1). `images` and full extraction include the same batch.
Back up edits before forcing reimport. A missing or malformed image stops the load.

- `image.ui.loading` is `textures\ui\loading.png`, a 126x20 direct image displayed
  against black in both buffers. Its size header stays in the original executable.
- `image.system.*` files live in `textures\system`. Edit `hud` (256x224) and `menu`
  (256x240) independently of the title UI. The HUD includes the compact glyphs.
  Their colors come from `primary-font.palettes.png` row 14 (zero-based), including
  in Combat Lab. The menu previews `secondary-font` row 12. The two interface fonts
  are 256x220 and `debug-font` is 256x154, each with sixteen 16-color palettes.
  [HUD and label draws](https://github.com/JEschete/VS-NativePort/issues/636)
  retain the selected sheet and font palette through replacement; the interface
  and fonts no longer require shared page uploads.
- `left-grid` and `right-grid` are separate 128x128 placements. `effects` (256x256)
  holds the resident effect atlas. All these planes and the fonts are indexed
  4-bit. Palette previews are not additional live palette owners.
- `interface-palette` (128x1) and `effect-palette` (256x1) are direct color words.
  The interface loader historically reads 128 entries even though only 16 precede
  the next section. Import retains the overlapping 112 words; editing the grid
  does not rewrite them. The effect palette supplies the first resident row.

See [compact font metrics](FORMAT_MAP.md#compact-hud-font) for advances and kerning.

**GIM atlases and compositions (#209):** `VS.Extract images` converts each
`GIM\*.GIM` into indexed 4-bit and 8-bit atlas PNGs, their `.image.json`
sidecars and palette rows, plus a `vs.gim-composition` version 2 JSON document.
`gim-composition` version 3 imports semantic identities from
`Content/SplashImages.hpp`, such as `asset.gim.manor-fire` and
`image.gim.credits-music-and-sound.indexed4`. Source filenames remain in
provenance and explicit compatibility mappings; event JSON writes the semantic
IDs and still accepts the old source IDs when reading existing authored events.
Visually similar caption and logo variants retain distinct identities.
Upgrading version 2 output preserves authored layouts, names and image data
while rebinding the composition and both atlases together. An invalid native
resource or changed import source is an error unless `images --force`
explicitly requests reimport; unchanged runs validate and retain native edits.
The composition records stable asset and image IDs, source hash and
byte length, source layer indices, palette modes, offsets and tile words, and
each layer's native palette binding and atlas-cell placement. `source_word` and
source layout fields are provenance; native occupancy, grid size, palette row
and atlas coordinates are editable without repacking the GIM. Native grids are
bounded at 1,024 cells per layer, versus the source format's 250-cell tile
table; three layers correspond to the event system's three image-tween tracks.
Atlas panels run left-to-right by texture page. Cells are 64 by 15 texels,
screen cells are row-major, and array order determines layer order. A null
`atlas` makes a screen cell empty. Named `palette_mode` values select a
layer-local 4-bit palette, the shared 8-bit palette, or the image-owned 8-bit
palette. `palette_row` selects the image palette; `backdrop_color_word` must
agree with that row's first colour. The two atlas depths are views of the same
packed texels, so pixel edits must keep those views consistent; palette edits
are independent. `gim-composition.schema.json` defines the document shape.
The manifest registers one composition and two atlas image outputs per
source; the 8-bit palette image is present only when the source owns a separate
palette.

The story renderer binds the converted sheets and palette rows directly.
The event's source page number does not place the artwork. Wipes keep signed
scanline edges; crossfades weight each five-bit input separately and preserve
marked pixels between overlapping layers. The two script load steps remain.
An invalid composition publishes no partial layers but still releases script
waits. Reset drops the set without revoking queued draws. The original packet
comparison runs only in tests ([#209](https://github.com/JEschete/VS-NativePort/issues/209),
[#636](https://github.com/JEschete/VS-NativePort/issues/636)).

For package image IDs and the coordinated upgrade see [effect identities](EFFECTS.md).

**Effect FBC palettes (#215):** `VS.Extract images` reads each raw FBC as rows of 256 little-endian 16-bit colour
words and writes an editable direct-colour PNG (one row per CLUT row, in source order) plus the standard
`.image.json` (and `.stp.png` mask when STP is mixed) under `textures/effect/palettes/`. The manifest records the
source path and hash. A file must hold whole rows and at most the 5 rows of the effect CLUT area (VRAM rows
240-244); anything else is a conversion error. Rows that an effect's CLUT count names past the end of a short file
are not written. At runtime the effect loader loads the palette its package's `texture_binding` names by image id
(`LoadLiveEffectPalette`), uploads the PNG's rows and zero-fills the rest of the slot (decision 8). It never
reads the FBC and has no disc fallback. The CLUT is refused and reported, while the effect's texture pages still
load, when its palette is missing, does not match its manifest entry or is not a 256-entry direct-colour image
(`ResourceRefusal::kPaletteMissing`), when it is empty or ends in a partial row (`kPaletteRows`), or when it has more
rows than its slot reaches by row 244 (`kPaletteSlot`). `DataStore::RequireConversions` refuses to start when any FBC
lacks a palette or its source hash is stale. An edit to the PNG is what the next load uploads.

**Effect palette variants and palette animation are not palette data.** Each texture descriptor in an effect's `.P`
texture tables (block type 1, 0x18-byte descriptors) carries a CLUT word that selects one effect CLUT row (column
768). Bit 15 of the CLUT word makes the draw semi-transparent, and the page word supplies the blend rule. A
texture-animation frame selects a list of descriptors, so frames that swap CLUT rows over the same texture region
animate the palette on the frame program's timing; no frame mixes rows over one region. No code rewrites the effect
CLUT area during playback (the decomp's only writer is the effect loader, `6E4CC.c`). So converted palette rows stay
one PNG per FBC; variants and animation are sprite and sprite-program data in the effect definition (§6.11).

Binding a package's sprites checks each indexed sprite against the palette rows its effect loaded
(`CheckPaletteReferences`). A 4-bit (16-entry) or 8-bit (256-entry) sprite must sample columns 768-1023 of
one of rows 240-244. The row must be filled by its effect's CLUT, which covers its slot through row 244, or be row
240, which holds the battle's system palette (SYSTEM.DAT's fixed image, uploaded by INITBTL.PRG to (768, 240) at
`18.c:311`). Direct-colour sprites sample no palette and are skipped. A failing sprite refuses the package before
anything is bound: `BindLiveEffectPackage` logs the sprite index, its CLUT word, the reason, the loaded rows and the
action effect, and binds nothing (#216). E000.P (`effect.resident`) is also BATTLE.PRG's resident empty package and
binds against the system palette alone. E252-E399 name E000.P's package offset and load no CLUT; the runtime plays
them without loading a package (`FinishPurgeOverlay`), so their sprites are never bound over another effect's
palette.

**Effect FBT texture pages (#214):** an FBT is one whole VRAM texture page, 64 × 256 words (32,768 bytes).
`VS.Extract images` (`Extract/EffectTextureConversion.hpp`) binds each page to the one effect that loads it through
EFFPURGE.BIN's tables (each effect's FBT count, slots and file extents; extents count sectors from `E000.P`). The
page goes to texture page 24 + its slot (slots 0-7). Its depth comes from the descriptors in that effect's `.P`
texture block that sample its page. A 4-bit page becomes a 256 × 256 indexed PNG, an 8-bit page a 128 × 256 one, and
the indices are the page's bytes unchanged. A page no descriptor samples converts at 8 bits with a `note`. A page
bound to no effect or to two, sampled at two depths or as direct colour, sampled past its page's edge, or sampled
through a CLUT row its effect's FBC does not hold is a conversion error.

- The PNG's palette is a preview only: the effect FBC's most sampled row and first entry, the lowest on a tie. The
  sidecar names it in `provenance.preview_palette` (palette image id, row and entry); the runtime draws with the
  converted FBC, so colours are edited in the palette image. `provenance.texture_page` records the effect, slot,
  page and VRAM rectangle.
- Dependencies are the package (role `sampler`), the FBC (`preview palette`) and EFFPURGE.BIN (`binding`); a change
  to any of them reconverts the page. Pages with the same bytes at the same depth are converted once: the first by
  path holds the files and the others are manifest aliases (§8), so an edit to the shared PNG changes every effect
  that loads it.
- `LoadLiveEffectTexture` resolves each `texture_binding` image id and alias, retaining decoded indices
  without reading FBT or EFFPURGE.BIN. Missing, stale or invalid images, including those not indexed
  64 × 256 words (`kTextureSize`), are reported as `ResourceRefusal::kTextureMissing`.
  `DataStore::RequireConversions` refuses startup for missing conversions or changed pages or dependencies.
  Loading preserves the 32 KB high-heap allocation per page and one poll per load, not CD timing.

**DIS images (#211, #62):** converter `dis-png` (`Extract/DisConversion.hpp`) writes all TIMs from the 22 configured
`SMALL\*.DIS` sources under `textures\dis`, with the IDs and display names of `Content/ResultImages.hpp`. The 19
clear-results images retain their `image.results.*` IDs: `image.results.labels`, `image.results.rank-titles-1` and
`-2` (END.DIS's three 4-bit 256 × 256 atlas pages, 16 palette rows each) and `image.results.rank-screen-00` to `-15`
(each rank's 16-bit 320 × 224 background). The other nine are named by their screen and content:
`image.time-attack.start-labels` and `.countdown` (ATTACK), `image.time-attack.result-labels` (TIME),
`image.cube-puzzle.labels`, `.rank-titles` (IQ) and `.quit-taunt` (ESC), and `image.game-clear.labels`,
`.rank-titles-1` and `-2` (RANK); files are stored as `<screen>-<name>`. A file must
hold exactly the TIMs the registry names, back to back with nothing after them, and its images must rebuild every
source byte. IQ.DIS's two images precede a 512-byte, 64-record payload; image conversion keeps that payload intact,
and the records are also imported into the typed challenge catalog with source provenance. The cube-puzzle start and
quit screens (IQ, ESC), the game-clear screen (RANK) and the time-attack results and start screens (TIME, ATTACK) load
their images by ID through `ResultsScreenLive.hpp`, which first checks that the conversion is current, and never read
the DIS files; each load completes in its frame. The cube-puzzle start looks up par/rank data by the current zone and
map, so artwork and thresholds are edited separately in the PNGs and the CSV. Any other layout, a 24-bit TIM, a file listed in
packed form or a `SMALL\*.DIS` file the registry does not name is a conversion error, and
`DataStore::RequireConversions` refuses to start when a file lacks one of its images or its hash is stale.

The clear-results screen loads each `image.results.*` by ID through the manifest (`ResultsHost::LoadResultsImage`) and
never reads the DIS files. Its GPU textures use the first 255 rows of each atlas sheet with the labels sheet's
normal and flash palettes. The first two normal colours are cleared. The rank background is a separate direct-colour
texture. Every load completes in its frame, so the original's CD read time is not emulated. The regions, ranks and
colors the screen draws with are the tables of
[§4.8](ENDING_RESULTS.md#48-native-ending-results-tables-62).

Image rules for every converter:

- **Pixels:** 4bpp and 8bpp images are **indexed PNGs at their true bit depth**. Indices are never re-quantized or remapped. 16bpp images are RGBA PNGs (24bpp, if any, RGB).
- **Colour:** 5-bit channels are expanded by bit replication (`c<<3 | c>>2`). Import takes the nearest 5-bit value (`(c*31 + 127) / 255`), which inverts replication exactly and rounds edited colours sensibly.
- **Transparency:** alpha **0** means the word `0x0000`, the colour the hardware never draws. Every other word is alpha **255**. Import maps alpha 0 to `0x0000` whatever its colour, and rejects partial alpha with the file and pixel or palette index. Opaque pure black is always `0x8000`, because `0x0000` would be transparent. (An image shown directly, such as a full-screen picture, displays `0x0000` as black; the material says which applies.)
- **STP (semi-transparency bit):** stored in the sidecar per palette entry, or per texel for 16bpp: `"none"`, `"all"`, a list of palette indices, or a 1-bit mask image `<name>.stp.png`. STP colours display opaque in editors; whether STP blends, and how, is the material's rule, not the texel's.
- **Palettes:** the indexed PNG's own palette is the image's default palette. An image with several palettes (CLUT variants, palette animation, effect colour swaps, blade materials) also has `<name>.palettes.png`: one palette per row, row 0 = the default, with the same colour and transparency rules and STP per row in the sidecar. The converter checks that the PNG's palette equals row 0 and reports a mismatch instead of picking one. An image whose palette lives elsewhere (ETM, zone textures) gets a preview palette from its default binding; the sidecar names the palette's source, and import ignores the preview.
- **Sidecar** (schema `vs.image`, version 1; `Content/ImageFiles.hpp`): `schema`, `schema_version`, the stable image `id`, `depth` (4, 8 or 16), `width` and `height`; for indexed images `palette` = `{entries, count, stp}` with one STP value per palette row; for 16bpp images `stp` = `"none"`, `"all"` or `"mask"` (then `<name>.stp.png`); `material` = `{zero_word, semi_transparency}` only when the consumer is known; `unreferenced` only when true; and `provenance` = source path, SHA-256 and byte offset, the TIM's id, flags and VRAM rectangles, an effect page's `texture_page` (`effect`, `slot`, `page`, `vram`) and `preview_palette` (`image`, `row`, `entry`), any `dependencies` (source, hash and role, such as the layout that fixes a background's depth) and a `note`. Unknown members are errors, so a misspelt field is reported rather than ignored. Unused palette entries keep their words.
- **Placement:** images that the original placed in a shared VRAM page are written as **separate** files. Their placement in VRAM is runtime layout, not content (plan §0.1). Any UV remapping is done by the converter and checked in the round-trip.
- **Help atlases** (`vs.help-atlas`, version 1): each `.atlas.json` names the paired HF1 source-depth atlas and HF0 context, maps source tile indices to stable tile/sprite IDs and explicit UV rectangles in integer texels, and maps each palette row to its HF1 CLUT range. IDs name the manual topic by its menu title (`atlas.ui.help.basic-controls.indexed8`, `tile.ui.help.puzzle-cubes.indexed8.source-042`). Divide U coordinates by atlas width and V coordinates by atlas height for normalized UVs. Exact palette words remain in `.palettes.png` under the `vs.image` color/STP rules above; the help page JSON (`ui\help\<topic>.json`, #212) names each illustration's sprite and palette by ID and owns its placement. Manual draws directly from the indexed images and palette rows returned by `Content::LoadHelpAtlases` without repacking tiles or allocating texture pages (#213, #636).
