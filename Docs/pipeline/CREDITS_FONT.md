# Asset Pipeline: credits font metrics (#62)

[Asset pipeline index](../ASSET_PIPELINE.md)

### 4.11 Native credits font metrics (#62)

`VS.Extract credits-font <datadir>` imports the 224 glyph widths ENDING.PRG holds at `0x777C`, the first bytes of
G00788. `extract` and `tables` run it too. Bundle `credits-font-csv` (`catalog.ending.credits-font`) writes
`catalogs\ending\credits-font.csv`. Its schema is committed in
[schemas/catalogs/ending](../../Native/Content/schemas/catalogs/ending/credits-font.schema.json) and must equal the
generated one.

| Column | Rule |
|---|---|
| `id` | `credits-glyph.<bank>.<name>`: the Unicode name of the ASCII code (`capital-a`, `digit-0`, `space`), or `code-7f` to `code-8f` for the codes past ASCII. |
| `display_name` | Informational: the character, `space`, or `special 7F` to `special 8F` for the non-ASCII cells. |
| `bank` | `first` or `second`. Script code 1 selects the first bank and code 2 the second; a line starts in the first. |
| `code` | 32-143, the character code the script writes. Every code of both banks needs exactly one row. |
| `advance` | 0-255, the sprite's width in texels. The pen then moves `advance - 1`, so glyphs overlap by one; 0 draws nothing and steps back a pixel. The cell's left texel plus the advance must be at most 256. |

The renderer computes the cell, so the table holds no cell positions: code `c` of bank `b` draws cell
`b * 112 + c - 32` of the credits font sheet, at texel `((cell % 16) * 16, (cell / 16) * 16)`, 16 rows high. The
first bank is sheet rows 0-6 and the second rows 7-13. In the shipped script the first bank sets the underlined job
titles and the second the names. Two non-ASCII cells are used: first-bank `code-7f` draws the ü of "Müllenkamp", and
second-bank `commercial-at` draws the © of "Copyright @2000".

`catalogs\ending\import\credits-font.json` keeps the 224 source bytes offline, per bank. The importer refuses a width
the table cannot hold, and rebuilding the import gives the original bytes.

`DataStore::CreditsFontMetrics()` publishes the checked table. A raw ENDING.PRG without this conversion stops the store
from opening. The staff roll measures, centres and draws every line from the table (`StaffRollHost::Font()`);
`LiveRunStaffRoll` logs an error and skips the roll, still committing the clear, when no table is open. A cell past the
table is refused: second-bank codes 0x90-0xAF measure nothing and draw a zero-width sprite. The original read those
widths from the embedded TIM bytes after the table; the shipped script uses none of them. Drawing keeps the original
8-bit cell arithmetic, so second-bank codes from 0xB0 wrap to the first cells.

The sheet image and the embedded TIMs after the widths are not part of this conversion; they are the converted ending
images of ?6.4.2. G00788 is retired: the program's copy of the span is no longer read.

### 4.11.1 Seeded credits-font cold read

Python `random.Random("62:credits-font:1").sample(rows, 5)` over the converted disc's table selected these records.

| Record | Bank, code, advance | Cell and texel | Meaning and edit intent |
|---|---|---|---|
| `credits-glyph.first.semicolon` | first, 59, 7 | 27; (176, 16) | No shipped line uses it; an authored title can. |
| `credits-glyph.second.small-t` | second, 116, 10 | 196; (64, 192) | In 78 names, such as "Ashley Riot". Narrowing it re-centres each of them. |
| `credits-glyph.second.capital-w` | second, 87, 14 | 167; (112, 160) | One of the widest name glyphs, in four lines such as "Jonathan Williams". |
| `credits-glyph.second.right-square-bracket` | second, 93, 9 | 173; (208, 160) | Unused by the shipped script. |
| `credits-glyph.first.hyphen-minus` | first, 45, 6 | 13; (208, 0) | The hyphen of the "Co-producer" title. |

Edits are validated through the schema, the table's checks and the staff roll's tests (an authored width moves the
centred line); there is no controller run of an edited table yet.
