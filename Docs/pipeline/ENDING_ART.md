# Asset Pipeline: ending staff-roll art (#62, #498)

[Asset pipeline index](../ASSET_PIPELINE.md)

### 6.4.2 Ending staff-roll art (#62, #498)

The staff roll draws 23 images. All of them are converted to PNG at their true depth plus an `.image.json` sidecar
(§6.4) under `textures\ending\`, and the staff roll loads them by semantic ID. It no longer reads the disc or
copies TIMs out of the program's memory. `Content/EndingArt.hpp` is the registry. For each image it holds the ID, the
display name, the source and offset, the depth, and the VRAM rectangles of the original TIM header.

| ID (`image.ending.`) | Source | Depth, size | Image rect / CLUT rect | Role |
|---|---|---|---|---|
| `credits-font` | ENDING.PRG `0x785C` | 4-bit 256 × 224 | (960, 256) 64 × 224 / (960, 480) | Staff-roll letters, the small font and the title underline |
| `parchment-background` | ENDING.PRG `0x66B3C` | 4-bit 320 × 224 | (768, 0) 80 × 224 / (768, 255) | Background behind the text |
| `copyright` | ENDING.PRG `0x6F77C` | 4-bit 120 × 16 | (960, 48) 30 × 16 / (960, 64) | Copyright line |
| `japanese-end-caption` | ENDING.PRG `0x70F5C` | 4-bit 160 × 80 | (896, 0) 40 × 80 / (896, 80) | 終劇 caption. Bound but never drawn; `title-logo` replaces its palette binding. |
| `title-logo` | ENDING.PRG `0x6FB7C` | 4-bit 208 × 48, 2 palettes | (896, 96) 52 × 48 / (896, 80) 16 × 2 | Vagrant Story logo and its shadow |
| `fin-caption` | ENDING.PRG `0x7289C` | 4-bit 40 × 20 | (896, 160) 10 × 20 / (896, 82) | "Fin." caption |
| `phantom-pain-title` | ENDING.PRG `0x72A6C` | 4-bit 144 × 16 | (896, 180) 36 × 16 / (896, 83) | "The Phantom Pain" title on the ripple |
| `clawed-hand` through `armored-trio` | ENDING.PRG `0xE89C` + n × `0x11A20` | 8-bit 320 × 224 | slot n: (192n, 256) 160 × 224 / (0, 480+n) | First five illustrations |
| `armored-giant` through `family-portrait` | `ENDING\ILLUSTnn.BIN` | 8-bit 320 × 224 | slot (N−1) mod 5, as above | Later illustrations |

**Illustration identities.** The [registry](../../Native/Content/src/EndingArt.cpp)
names the visible subjects, without inferring character identities. The
[timeline](CREDITS_TIMELINE.md) uses the same stems for both starting times and
hold events. The order below is the original playback order, not a choice of
which slot to edit. Each group replaces the preceding group's slots.

| Import source | Names in order |
|---|---|
| Embedded | `clawed-hand`, `kneeling-figure`, `dragon-duel`, `checkered-skirt`, `armored-trio` |
| ILLUST06–10 | `armored-giant`, `arched-passage`, `arched-window`, `staring-face`, `family-outdoors` |
| ILLUST11–15 | `across-the-table`, `pointing-at-night`, `cloaked-figure`, `beside-the-sword`, `resting-with-dog` |
| ILLUST16 | `family-portrait` |

**Converters.** Both version 2 converters write each image's PNG and sidecar, and their provenance holds the source hash, offset
and TIM header.

- `ending-art-png` (`Extract/EndingArtConversion.hpp`) cuts ENDING.PRG's twelve TIMs at the registry offsets.
- `ending-illust-png` decodes each ILLUST file into one 72224-byte TIM. The sidecar note records how many input bytes
  the codec consumed and the zero padding after the end code.

A TIM whose ID, flags or rectangles differ from the registry is refused. So is an image that does not rebuild the
TIM's bytes exactly, and an ILLUST file the registry does not name. `DataStore::RequireConversions` refuses a store
that lacks one of the images or holds a stale one. ENDING.PRG stays a partial import: the ledger row lists the twelve
images. The glyph widths before them are the credits font table (§4.11), and the span ends in 4 zero padding bytes, so
nothing in it is read from the program.

**The ILLUST codec** (`Content::DecodeEndingIllustration`) has these opcodes:

- `0x00`-`0x7B`: copy the next opcode + 1 bytes.
- `0x7D n b`: write `b` n + 1 times.
- `0x7E n a b`: write the pair `a b` n + 1 times.
- `0x7F`: end of the image.
- `0x80`-`0xFF` with a low byte: copy ((op >> 4) & 7) + 3 bytes from `((op & 0xF) << 8 | low) + 1` bytes back.
  Each `0x7C` that follows repeats the same copy.

A run that leaves the input or passes the 72224-byte output is refused with its position. This is the decoder the
staff roll used to run at runtime, moved to the converter.

**Loading and timing.** `LiveCreditsHost::LoadStaffRollImages` loads every image through the manifest before the
roll. If one is missing or malformed, the roll is skipped with the reason and the clear is still committed.

- `UploadTexture(id, host)` validates depth, dimensions and palette count against the provenance rectangles.
  `EndingScene` binds image-local GPU textures by palette row, without reconstructing a page image
  ([#556](https://github.com/JEschete/VS-NativePort/issues/556)).
- The first twelve registry images are bound at start, in the original order.
- From illustration 5 on, illustration N + 1 replaces the binding of illustration N − 4 on the last fade-out
  frame of illustration N, the same roll frame as before.

Pixels arrive decoded, so the decode phase, the per-frame decode budget, the shared decode workspace and the
illustration disc reads are retired. The frames spent waiting for the pre-roll disc reads before "display on" are
gone. The CD read time is not emulated, as with the results images (§6.4).

**Authoring.** An edited PNG of the same size and depth reaches the renderer without code changes (test `An authored
staff-roll illustration reaches the staff roll's upload`). A new illustration, or one of another size, needs a
registry entry and an illustration binding.

### 6.4.2.1 Seeded ending-art cold read

Python `random.Random("62:ending-art:1").sample(ids, 5)` over the 23 sorted image IDs of the converted disc selected
these records.

| Record | Values | Meaning and edit intent |
|---|---|---|
| `pointing-at-night` | ILLUST12.BIN, 43472 of 43472 bytes; slot 1, (192, 256) / CLUT row 481 | Three figures, one pointing into the night. It replaces `arched-passage` in slot 1. |
| `resting-with-dog` | ILLUST15.BIN, 40295 of 40296 bytes; slot 4, (768, 256) / row 484 | A man resting with a large dog on a violet field. An edit keeps 8-bit 320 × 224 and one 256-color palette. |
| `armored-giant` | ILLUST06.BIN, 45191 of 45192 bytes; slot 0, (0, 256) / row 480 | A figure before an armored giant. It is the first disc illustration and replaces `clawed-hand`. |
| `family-outdoors` | ILLUST10.BIN, 60599 of 60600 bytes; slot 4 / row 484 | A family seated outdoors. It is the largest ILLUST file. |
| `armored-trio` | ENDING.PRG `0x5511C`; slot 4, (768, 256) / row 484 | Three armored figures. It is the last embedded illustration, and `family-outdoors` replaces it. |

The IDs are shown without the `image.ending.` prefix. On a numbered extraction,
run the [interface artwork upgrade](TITLE_ART.md#upgrading-interface-artwork) before changing a hold or replacing a PNG.
