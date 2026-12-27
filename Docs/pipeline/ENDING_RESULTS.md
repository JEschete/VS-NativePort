# Asset Pipeline: ending results tables (#62)

[Asset pipeline index](../ASSET_PIPELINE.md)

### 4.8 Native ending results tables (#62)

`VS.Extract ending-results <datadir>` imports the 916 bytes ENDING.PRG holds at `0x72FD4` (G00804-G00817) and the
Score screen's 384-byte rank text MENU9.PRG holds at `0x5D64` (G01463, #554). `extract` and `tables` run it too.
Bundle `ending-results-csv` (`catalog.ending.results`, version 2) writes four tables under `catalogs\ending\`. Their
schemas are committed in [schemas/catalogs/ending](../../Native/Content/schemas/catalogs/ending/), and each must equal
the generated one. Data extracted by version 1 has no `label` column; the store refuses it until
`VS.Extract ending-results <datadir> --force` imports it again.

| Table | Rows | Columns and rules |
|---|---|---|
| `results-regions.csv` | 69 `results-region.<slug>` | `image` (`image.results.labels`, `image.results.rank-titles-1` or `-2`, §6.4), `x`, `y`, `width`, `height`. A region must fit its page: x + width ≤ 256 and y + height ≤ 255, the rows the screen uploads. Nineteen IDs have fixed roles and are required: `digit-0` to `digit-9`, `thousands-separator`, `colon`, `score`, `points`, `map-completed`, `percent`, `riskbreaker-rank`, `mission-complete-1` and `-2`. Any other region is a word that rank titles can name. |
| `riskbreaker-ranks.csv` | 16 `riskbreaker-rank.<slug>` | `check_order` (unique), `minimum_titles` (0-16, counted over title bits 0-15 of the clear record), `minimum_score` (0-999999999), `background` (`image.results.rank-screen-00` to `-15`) and `label`, a `text.riskbreaker-rank.<slug>` ID or an explicit single-line native override. The first rank meeting both minimums wins. The last must require 0 titles and score 0. |
| `riskbreaker-rank-words.csv` | 27 (`rank`, `position`) | `region` names the word drawn at `position` (1-8) of the rank's title. Positions run from 1 without gaps, every rank needs at least one word, and the title is centred by its words' total width. |
| `results-colors.csv` | 15 `results-color.<role>` | `red`, `green`, `blue`. Every role is required. Each draw blends its left color into its right one across its regions; the mission-complete heading blends left to middle over its first region and middle to right over its second. |

Ranks, words and regions are open lists. A table with more ranks, longer titles or ranks sharing a background ranks
and draws through the same code (test `Authored results tables rank past sixteen ranks with longer titles and shared
screens`). A new background or atlas page also needs its image registered in `Content/ResultImages`.

`catalogs\ending\import\results.json` keeps the bytes the tables do not author, offline only:

- the sixteen countable-room words, which equal BATTLE.PRG's mask (G00038), so the screen counts the field
  locations catalog's countable rooms ([§4.9](FIELD_LOCATIONS.md#49-native-field-locations-and-countable-rooms-62));
- each region's texture page and CLUT halfwords, which must name an uploaded atlas page and the atlas palette;
- the label word counts and unused label bytes;
- the colors' command bytes;
- the twenty zero words after the score thresholds;
- each original rank label and the padding after it; the rank text's offsets rebuild from the labels' sizes.

The importer refuses a source those rules do not hold for, and rank text whose labels do not follow one another in
rank order from the end of the offset table, each E7-terminated game text. Rebuilding the import gives the original
bytes of both extents.

`DataStore::EndingResults()` publishes the checked catalog. A raw ENDING.PRG without this conversion stops the store
from opening. `Ending::ResultsTablesFrom` turns the catalog into the screen's regions, ranks and colors.
`LiveCommitClearProgress` refuses a clear when no catalog is open. The ENDING.PRG module data entries, the Ending
globals G00804-G00817 and MENU9's rank text (G01463) are removed.

The menu's Score screen and MENUF's game-clear results rank a clear through `Menu::Score::RiskbreakerRankIndex` over
the same catalog ranks (#554). Without an open catalog neither awards a rank: each keeps its previous rank, the Score
screen shows no rank label and MENUF refuses to draw a rank title. MENUF draws a title's words from its 69-entry
atlas, which `ResultsAtlasEntry` maps from `results-region.<slug>`; a rank naming any other region is refused. The Score
screen resolves `label` into owned tokens. Box zero holds its instant base-font layout through
the overview animation. For earlier extractions rerun `VS.Extract menu-text <datadir>` then
`VS.Extract ending-results <datadir>` without force. Only an original label matching its
original ID is replaced with a catalog reference. Custom inline overrides remain authoritative
and do not have to encode as original bytes ([#500](https://github.com/JEschete/VS-NativePort/issues/500)).

### 4.8.1 Seeded ending-results cold read

Python `random.Random("62:<table>:1").sample(rows, 5)` over each table of the converted disc selected these records.

| Record | Values | Meaning and edit intent |
|---|---|---|
| `results-region.digit-9` | `image.results.labels`; 126, 0; 14 × 20 | Fixed role: every score, completion and count draws its 9s here. Layouts advance by the width, so a wider digit widens every number. |
| `results-region.phantom` | `image.results.rank-titles-2`; 74, 156; 92 × 24 | A word no shipped rank names; an authored title can use it. |
| `results-region.knight` | `image.results.rank-titles-1`; 166, 108; 74 × 24 | Second word of `radiant-knight`. Resizing it re-centres that title. |
| `results-region.agent` | `image.results.rank-titles-2`; 184, 180; 62 × 24 | Second word of `normal-agent`, the rank every clear can reach. |
| `results-region.mystic` | `image.results.rank-titles-2`; 82, 84; 66 × 24 | First word of `mystic-wanderer`. |
| `riskbreaker-rank.grand-master-breaker` | 10; 16 titles; 100000000; `rank-screen-00` | Checked first: needs all sixteen ranked titles. Lowering `minimum_titles` opens it to clears without them. |
| `riskbreaker-rank.spectrebane` | 110; 0; 4000000; `rank-screen-10` | A score-only rank. A new rank between it and `paladin` (100) takes an unused order such as 105. |
| `riskbreaker-rank.normal-agent` | 160; 0; 0; `rank-screen-15` | Checked last; it must keep 0 titles and score 0. |
| `riskbreaker-rank.master-gladiator` | 70; 0; 16000000; `rank-screen-06` | Raising its score moves clears between 16 and the new minimum down to `blade-master` (80). |
| `riskbreaker-rank.berserker` | 130; 0; 2000000; `rank-screen-12` | Shares the `berserker` word with `raging-berserker` (40). |
| `daredevil`, 1, `daredevil` | rank, position, region | The one-word title of `riskbreaker-rank.daredevil`. |
| `radiant-knight`, 1, `radiant` | rank, position, region | First of two words; `knight` is position 2. |
| `gladiator`, 1, `gladiator` | rank, position, region | The same region is the second word of `master-gladiator`. |
| `dragon-slayer`, 1, `dragon` | rank, position, region | A third word is position 3 with any region. |
| `grand-paladin`, 2, `paladin` | rank, position, region | Shares `paladin` with the one-word `paladin` rank. |
| `results-color.map-completed-counting-right` | 100, 180, 220 | Right end of the counting map-completion blend. The counting and settled draws have separate pairs, so they can differ. |
| `results-color.rank-title-right` | 128, 128, 128 | Equal to `rank-title-left`, so rank titles have no gradient. |
| `results-color.mission-complete-right` | 128, 96, 64 | Equal to the left end; the middle (200, 180, 160) brightens the heading's centre. |
| `results-color.score-right` | 100, 180, 220 | Right end of the settled score. |
| `results-color.score-counting-right` | 100, 180, 220 | Right end of the score while it counts up. |

Rank and word rows are shown by their IDs without the `riskbreaker-rank.` and `results-region.` prefixes. Edits are
validated through the schemas, the catalog's checks and the results screen's tests; there is no controller run of an
edited table yet.
