# Asset Pipeline: credits timeline (#62)

[Asset pipeline index](../ASSET_PIPELINE.md)

### 4.10 Native credits timeline (#62)

`VS.Extract credits-timeline <datadir>` imports ENDING.PRG's staff-roll script (G00787, 7040 bytes at `0x5BFC`) and
the illustrations' starting hold times (G00803, 32 bytes at `0x72FB4`). Bundle `credits-timeline-json`
version 2 (`catalog.ending.credits-timeline`) writes `catalogs\ending\credits-timeline.json`. Its schema is committed in
[schemas/catalogs/ending](../../Native/Content/schemas/catalogs/ending/) and must equal the generated one.

The document holds `hold_frames`, the starting hold time (1-65535 frames) of each
[illustration by artwork name](ENDING_ART.md), for example `armored-giant`,
and `events`, which the staff roll runs in order until an event yields the frame:

| Event | Fields | Effect |
|---|---|---|
| `wait` | `frames` (0-65535) | Pauses the timeline. A blank line is a wait. |
| `text` | `text`, optional `face` (`first` or `second`), `underline`, `kern` | Scrolls one centred credit line in from the bottom. |
| `illustrations` | none | Starts the illustration sequence. |
| `copyright`, `title-logo`, `fin-caption`, `ripple` | none | Starts that special element. |
| `fade-in`, `fade-out` | none | Fades the background; a second fade-out is refused. |
| `freeze-scroll` | none | Stops the scroll. |
| `hold` | `illustration`, `frames` (1-65535) | Sets that illustration's hold time for the rest of the roll. |
| `end` | none | Ends the roll; it must be the last event, and only there. |

Each character of `text` is one credits-font code: code N is U+00NN, from U+0020 to U+00FF for the first face and to
U+008F for the second, whose glyphs follow the first face's. `kern` lists, in increasing order, the positions of
characters drawn one pixel closer to the one before. A line encodes to at most 255 codes. The original holds one
U+007F, the ü of `M\u007fllenkamp`, which the font draws at that code.

The converted disc has 935 events: 610 waits, 300 lines (189 in the second face, 20 underlined headings, 13 kerned),
16 holds, one each of the eight specials and fades, and the end. Every starting hold time is 1600 frames.

`catalogs\ending\import\credits-timeline.json` keeps the source bytes offline only: the whole script, including the six
zero bytes after its end code, and the hold words. The importer refuses opcodes, specials, hold words and text the
timeline cannot author and a script without an end code, re-encodes the script exactly and leaves an authored timeline
alone while its source is unchanged.

`DataStore::StaffRollTimeline()` publishes the checked timeline. A raw ENDING.PRG without this conversion stops the store
from opening. `Ending::Credits::ExecuteScript` runs the typed events through `StaffRollHost::Timeline()`,
each text element names its event, and `RunStaffRoll` seeds the hold times from the timeline. Without a timeline the
roll is skipped with a warning and the clear still commits. The Ending globals G00787 and G00803 and their module data
entries are removed.

The original timeline plays the byte script's 27431 frames and 2912528 draws with the same draw digest (test
`Original credits timeline plays the byte script's frames and draws`). Added, removed or longer lines and other waits
and hold times reach the roll without code changes (test `Authored credits timeline reaches the staff roll without
code changes`).

### 4.10.1 Seeded credits-timeline cold read

Python `random.Random("62:credits-timeline:1").sample(range(len(events)), 5)` over the converted disc's events
selected these records.

| Event | Value | Meaning and edit intent |
|---|---|---|
| 7 | `hold`, `arched-window`, 800 | The eighth of sixteen holds at the start; the window scene stays 800 frames instead of 1600. |
| 28 | `wait`, 16 | The pause after Ashley Riot's line before `illustrations` starts the images; a longer wait starts them later. |
| 137 | `wait`, 104 | The gap before the `Programmer (Logic)` group; a section break is a long wait, not a blank line. |
| 701 | `wait`, 24 | The usual 24-frame step between lines; a line removed with its wait shortens the roll by 24 frames. |
| 925 | `wait`, 12 | The last pause before `copyright`; with the 240-frame wait after it, it sets when the copyright scrolls. |

Edits are validated through the schema, the timeline's checks and the staff roll's tests; there is no controller run of
an edited timeline yet.
