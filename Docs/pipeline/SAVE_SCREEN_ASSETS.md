# Asset Pipeline: save-screen assets (#62)

[Asset pipeline index](../ASSET_PIPELINE.md)

### 5.1.1 Save-screen assets without card-shaped resources (#62)

`VS.Extract save-screen <datadir>` converts the three files the title Continue screen and the in-game Data menu
loaded into a memory-card resource block; `extract` runs it too. Converter `save-screen` version 2 writes:

| Id | Files | Source and contents |
|---|---|---|
| `image.ui.save-screen` | `textures\ui\save-screen.png` + `.image.json` | `MENU\SPMCIMG.BIN`, 448 × 256 **indexed 8-bit** pixels. The PNG previews row 0 from `image.ui.save-location-palettes`; edit that palette owner to change live colors. |
| `image.ui.save-location-palettes` | `textures\ui\save-location-palettes.png` + `.image.json` | `MENU\MCDATA.BIN` 0x000-0x3FF: the two 256-color location-artwork palettes, one per row. Row 0 draws artwork 0-31, row 1 the others. |
| `image.ui.save-file-icons` | `textures\ui\save-file-icons.png` + `.image.json` | `MENU\MCDATA.BIN` 0x400-0x85F: the seven 16 × 16 4-bit memory-card file icons, stacked, icon *i* with palette *i*. Only the PS1 card adapter writes them. |
| `image.ui.courtyard-card-icon` and `image.ui.dtok-card-icon` | `textures\ui\{courtyard,dtok}-card-icon.png` + `.image.json` | The optional `MENU\OPMCIMG1.BIN` and `OPMCIMG2.BIN` checkpoint files each contain one 16 × 16 indexed 4-bit icon. Only the 16 palette words at `0x60` and the bitmap at `0x80` are artwork. |
| `text.ui.save-screen` | `text\save-screen.en.json` | `MENU\MCMAN.BIN` entries 0-40: the screen messages as game-text markup (GameTextCodec), schema `vs.game-strings`, key `strings`, IDs `text.save.screen.<name>` (Content/SaveScreenAssets.hpp `kSaveScreenMessages`). |

**Editing the atlas ([#498](https://github.com/JEschete/VS-NativePort/issues/498)).**
The first 64 pixels of each row hold the slot placeholders, each 64 × 32 pixels: new, in use,
unreadable, temporary and empty, from top to bottom. They use location palette 1. The next
three 128-pixel banks hold the 48 location thumbnails. Each bank has eight rows in its left
column, then eight in its right column. `NativeFilePresentation.cpp` and `Files.cpp` both
sample 8-bit indices. The 224-word width at upload is not the authored width. The file-menu
frame samples the adjacent background; its cursor and caution glyphs use the interface atlas.

Run `VS.Extract save-screen <datadir>` **without force** on a version 1 tree. The upgrade
decodes the authored 16-bit image, including its STP mask, and splits each word into its low
and high index bytes. It keeps custom labels, messages, icons and palettes. Only the obsolete
atlas mask is removed after publication. Back up edits before using `--force`.

The two checkpoint icons initially match the first file icon. They have separate source
registrations and are marked `unreferenced`: the intro restores a save, not a displayed
card icon. Editing them does not modify the save payload, the seven-icon sheet or gameplay.

`text\save-screen.import.json` (schema `vs.save-screen-import`) keeps, offline only, every source byte no output
authors: each source's size and SHA-256, MCDATA's seven reserved 0x80-byte records at 0x860, and each of MCMAN's 137
entries with its halfword offset, bytes, decoded markup and consumed length. The location names (entries 41-136)
are card-summary data the native screens do not show, so they exist only here.

The converter rebuilds MCDATA.BIN from the two images and the reserved bytes, and MCMAN.BIN from the import, and
refuses a source that does not rebuild exactly: an SPMCIMG.BIN that is not 114,688 bytes, an MCDATA.BIN that is not
3,040 bytes, an MCMAN.BIN without a 137-entry ascending halfword index or of odd size, and a message whose markup does
not re-encode to its bytes. An output whose source and converter version are unchanged is kept as it is, with any
authored edits; a changed source over existing outputs needs `--force`.

At run time `Save::MemoryCard::LiveSaveScreenAssets()` holds `Content::SaveScreenAssets`, loaded by ID from the open
data store when a save screen opens and freed when it closes. The screen image is uploaded from the PNG. The
messages are encoded into an indexed table (halfword *i* is entry *i*'s offset, then the strings, at most 0x800
halfwords), so code names a message by its entry (StringTables.hpp `mcman_bin::index`) and an authored message of
any length needs no code change. `VS::Title::saveMenuText` and `VS::Menu::Files::textTable` are views of that table.
A data store holding the three sources without this conversion does not open.

The native screens take slot summaries from the native save store's typed `Save::FileInfo`. The PS1 card adapter
(EC-09, `Save/MemoryCard/GameFilesLive`) owns its workspace: three save images, five 0x80-byte card summary
records, its directory and the last transfer's error offset. The screens open it when their assets load and close
it when they are freed; the title Continue presentation does not call it. The globals `memoryCardUiResource`,
`saveFileSummaries`, `cardDirectoryEntryBuffer`, `cardDirectoryEntries`, `cardEventDescriptors`,
`saveTransferErrorOffset` and `uiResources` are removed, with `Title/SaveCard` and `CardResources.hpp`.

#### File-list glyph advances

After `VS.Extract images <datadir>`, run `VS.Extract file-fonts <datadir>` without force.
Full extraction includes both. The title and Data programs have separate 377-word tables.
Their original advances match, but editing one file never changes the other:

| Owner | File | Pixel source |
| --- | --- | --- |
| `font.ui.title-files` | `text\fonts\title-files.font.json` | `image.title.save-menu-font-0` |
| `font.ui.data-files` | `text\fonts\data-files.font.json` | `image.system.primary-font` |

Both use the [variable font schema](../../Native/Content/schemas/variable-font.schema.json).
Edit `glyphs` by character or named symbol. Advances are in pixels, not atlas coordinates.
The absent `continuation.early.alternate` cell is represented by zero and is never drawn.
The screen loads its metrics with its artwork and releases them together. These definitions
do not change native prompt text (`font.ui.save`) or battle and dialogue (`font.ui.variable`).

### 5.1.2 Seeded save-screen cold read

Python `random.Random("62:save-screen:1").sample(range(41), 5)` selected these messages of `text\save-screen.en.json`
converted from the disc.

| Id | Markup | Meaning and edit intent |
|---|---|---|
| `text.save.screen.slot-2` (entry 5) | `MEMORY CARD slot 2` | Slot heading for the second card port; rename freely, the slot list lays it out by width. |
| `text.save.screen.load-description` (entry 3) | `Load saved game data.` | Help line under the Load command; one line, any length that fits the help box. |
| `text.save.screen.save-disabled` (entry 40) | `Cannot save during battle.` | Refusal shown while saving is disabled; keep it a single statement. |
| `text.save.screen.overwrite-prompt` (entry 33) | `Overwrite the file?` | Question before the Yes/No choice that replaces an occupied slot. |
| `text.save.screen.empty-card` (entry 9) | `No save data found.{confirm}` | Notice for a card without files; `{confirm}` waits for a button and must stay. |

Edits are validated through the converter's rebuild, the text-table build and the save-screen tests; there is no
controller run of an edited message yet.
