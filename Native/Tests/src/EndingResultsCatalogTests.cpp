#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/DataStore.hpp"
#include "Content/EndingResultsCatalog.hpp"
#include "Content/ResultImages.hpp"
#include "Ending/ClearResultsCore.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/EndingResultsConversion.hpp"
#include "Extract/FieldLocationsConversion.hpp"
#include "TestSupport/EndingResultsRoot.hpp"
#include "TestSupport/FieldLocationsRoot.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace {
namespace content = VS::Content;
namespace extract = VS::Extract;
namespace ending = VS::Ending;

constexpr std::uint16_t kFirstAtlasPage = 0x1D;
constexpr std::uint16_t kAtlasClut = 0x7FF0;
constexpr std::size_t kAtlasPages = 3;
constexpr std::uint8_t kFirstWordRegion = 27;
constexpr std::uint32_t kPointsPerRung = 1000;
constexpr std::uint8_t kUnusedLabelByte = 0xEE;
constexpr std::uint8_t kRegionSide = 8;
constexpr std::size_t kRegionColumnStep = 3;
constexpr std::size_t kRegionColumns = 200;

std::string ReadText(const std::filesystem::path& file) {
  std::ifstream stream(file, std::ios::binary);
  REQUIRE(stream.good());
  return {std::istreambuf_iterator<char>(stream), {}};
}

// An original-shaped source: region n is 8x8 at (3n mod 200, n) on atlas page
// n mod 3; rank r needs 15 - r titles and (15 - r) * 1000 points and its label
// names regions 27 + r and 28 + r, leaving its last byte unused; tint n is
// (n, 2n, 3n) with pad n.
extract::EndingResultsSource Original() {
  extract::EndingResultsSource source;
  for (std::size_t word = 0; word < source.countable_room_words.size();
       ++word) {
    source.countable_room_words[word] = static_cast<std::uint32_t>(word + 1);
  }
  for (std::size_t index = 0; index < source.regions.size(); ++index) {
    source.regions[index] = {.u = static_cast<std::uint8_t>(
                                 (index * kRegionColumnStep) % kRegionColumns),
                             .v = static_cast<std::uint8_t>(index),
                             .width = kRegionSide,
                             .height = kRegionSide,
                             .texture_page = static_cast<std::uint16_t>(
                                 kFirstAtlasPage + (index % kAtlasPages)),
                             .clut = kAtlasClut};
  }
  for (std::size_t rank = 0; rank < source.rank_labels.size(); ++rank) {
    const auto rung =
        static_cast<std::uint16_t>(source.rank_labels.size() - 1 - rank);
    source.rank_labels[rank] = {
        2, static_cast<std::uint8_t>(kFirstWordRegion + rank),
        static_cast<std::uint8_t>(kFirstWordRegion + rank + 1),
        kUnusedLabelByte};
    source.title_thresholds[rank] = rung;
    source.score_thresholds[rank] = rung * kPointsPerRung;
  }
  for (std::size_t index = 0; index < source.tints.size(); ++index) {
    const auto value = static_cast<std::uint8_t>(index);
    source.tints[index] = {.red = value,
                           .green = static_cast<std::uint8_t>(value * 2),
                           .blue = static_cast<std::uint8_t>(value * 3),
                           .pad = value};
  }
  return source;
}

// The error DecodeEndingResults gives for `source`; empty when it imports.
std::string ImportRefusal(const extract::EndingResultsSource& source) {
  const auto imported = extract::DecodeEndingResults(
      extract::ReconstructEndingResultsSource(source));
  return imported ? std::string{} : imported.error();
}

// The catalog DecodeEndingResults imports from Original().
content::EndingResultsCatalog ImportedOriginal() {
  auto imported = extract::DecodeEndingResults(
      extract::ReconstructEndingResultsSource(Original()));
  REQUIRE(imported);
  if (!imported) return {};
  return std::move(imported->definitions);
}

struct CatalogTexts {
  std::string regions;
  std::string ranks;
  std::string words;
  std::string colors;

  explicit CatalogTexts(const content::EndingResultsCatalog& catalog)
      : regions(content::FormatResultsRegions(catalog)),
        ranks(content::FormatRiskbreakerRanks(catalog)),
        words(content::FormatRiskbreakerRankWords(catalog)),
        colors(content::FormatResultsColors(catalog)) {}
  [[nodiscard]] content::EndingResultsTexts Texts() const {
    return {
        .regions = regions, .ranks = ranks, .words = words, .colors = colors};
  }
  // The error the tables give; empty when they parse.
  [[nodiscard]] std::string Refusal() const {
    const auto parsed = content::ParseEndingResultsCatalog(Texts());
    return parsed ? std::string{} : parsed.error();
  }
};

std::string Replaced(std::string text, std::string_view from,
                     std::string_view to) {
  const auto at = text.find(from);
  REQUIRE(at != std::string::npos);
  text.replace(at, from.size(), to);
  return text;
}

// The error the sample tables give once `from` in `table` reads `to`.
std::string SampleRefusal(std::string CatalogTexts::* table,
                          std::string_view from, std::string_view to) {
  CatalogTexts edited(VS::test_support::SampleEndingResults());
  edited.*table = Replaced(edited.*table, from, to);
  return edited.Refusal();
}

void Source(VS::test_support::ScratchDataRoot& root, std::string_view prefix) {
  const auto records = extract::ReconstructEndingResultsSource(Original());
  std::string bytes(extract::kEndingResultsSourceOffset, '\0');
  for (const auto byte : records) bytes += static_cast<char>(byte);
  root.Write(std::string(prefix) + "/disc/ENDING/ENDING.PRG", bytes);
  root.Write(std::string(prefix) + "/files.tsv",
             "lba\tsize\tform\tpath\n24\t" + std::to_string(bytes.size()) +
                 "\traw\tENDING/ENDING.PRG\n");
}

// Writes the original source under `root`/source and converts it once.
std::filesystem::path ConvertedSource(VS::test_support::ScratchDataRoot& root) {
  Source(root, "source");
  auto data = root.Root() / "source";
  REQUIRE(extract::ConvertDiscEndingResults(data, false));
  return data;
}

std::filesystem::path ConfiguredData() { return {"Native\\data"}; }

// The results tables of the configured extracted ENDING.PRG; empty when the
// disc is not extracted.
std::vector<std::byte> ConfiguredSection() {
  const auto path = ConfiguredData() / "disc" / "ENDING" / "ENDING.PRG";
  if (!std::filesystem::is_regular_file(path)) return {};
  const auto bytes = extract::ReadFileBytes(path);
  if (!bytes || bytes->size() < extract::kEndingResultsSourceOffset +
                                    extract::kEndingResultsSourceBytes) {
    FAIL("configured ENDING.PRG is shorter than the results tables");
  }
  const auto section = std::span(*bytes).subspan(
      extract::kEndingResultsSourceOffset, extract::kEndingResultsSourceBytes);
  return {section.begin(), section.end()};
}

// The countable room words BATTLE.PRG holds for the field (G00038), which
// the field locations catalog imports.
std::vector<std::uint32_t> ConfiguredCountableRooms() {
  const auto bytes = extract::ReadFileBytes(ConfiguredData() / "disc" /
                                            "BATTLE" / "BATTLE.PRG");
  REQUIRE(bytes);
  REQUIRE(bytes->size() >= extract::kCountableRoomsSourceOffset +
                               extract::kCountableRoomsSourceBytes);
  std::vector<std::uint32_t> words(extract::kCountableRoomsSourceBytes /
                                   sizeof(std::uint32_t));
  std::memcpy(words.data(),
              bytes->data() + extract::kCountableRoomsSourceOffset,
              extract::kCountableRoomsSourceBytes);
  return words;
}

using RegionFields = std::array<int, 6>;
RegionFields FieldsOf(const VS::Render::TextureRegion& region) {
  return {
      region.u,   region.v, region.width, region.height, region.texture_page,
      region.clut};
}
RegionFields FieldsOf(const extract::EndingResultsSourceRegion& region) {
  return {
      region.u,   region.v, region.width, region.height, region.texture_page,
      region.clut};
}

// The screen tables of the sample catalog over rooms 0 and 1.
ending::ResultsTables SampleTables() {
  return ending::ResultsTablesFrom(VS::test_support::SampleEndingResults(),
                                   VS::test_support::CountableFromBits({0x3}));
}

// The configured ENDING.PRG's results import; skips when the disc is not
// extracted.
extract::ImportedEndingResults ConfiguredImport() {
  const auto section = ConfiguredSection();
  if (section.empty()) SKIP("configured extracted ENDING.PRG is unavailable");
  auto imported = extract::DecodeEndingResults(section);
  REQUIRE(imported);
  if (!imported) return {};
  return std::move(*imported);
}

// The fields of the original region the catalog names `id`.
RegionFields OriginalRegion(const extract::EndingResultsSource& original,
                            std::string_view id) {
  for (std::size_t index = 0; index < original.regions.size(); ++index) {
    if (extract::EndingResultsRegionIdentity(index) == id) {
      return FieldsOf(original.regions[index]);
    }
  }
  FAIL("no original region " << id);
  return RegionFields{};
}

// The screen draws rank `rank` with the original thresholds, screen and words.
void CheckDrawnRank(const ending::ResultsRank& drawn,
                    const extract::EndingResultsSource& original,
                    std::size_t rank) {
  INFO(rank);
  const auto& label = original.rank_labels[rank];
  CHECK(drawn.minimum_titles == original.title_thresholds[rank]);
  CHECK(drawn.minimum_score == original.score_thresholds[rank]);
  const auto* screen = content::ResultsRankScreen(rank);
  REQUIRE(screen != nullptr);
  CHECK(drawn.background == screen->id);
  REQUIRE(drawn.words.size() == label[0]);
  for (std::size_t word = 0; word < drawn.words.size(); ++word) {
    CHECK(FieldsOf(drawn.words[word]) ==
          FieldsOf(original.regions.at(label.at(word + 1))));
  }
}
}  // namespace

TEST_CASE(
    "Ending results source reloads offline and refuses unauthorable bytes",
    "[ending-results-catalog]") {
  const auto source = Original();
  const auto bytes = extract::ReconstructEndingResultsSource(source);
  REQUIRE(bytes.size() == extract::kEndingResultsSourceBytes);
  CHECK(extract::DecodeEndingResultsSource(bytes) == source);
  CHECK_FALSE(extract::DecodeEndingResultsSource(
      std::span(bytes).first(bytes.size() - 1)));
  // The provenance keeps what the tables drop: the countable rooms, texture
  // pages, CLUTs, label counts, unused label bytes and tint pads.
  const auto text =
      extract::FormatEndingResultsProvenance(source, std::string(64, 'a'));
  const auto restored =
      extract::ParseEndingResultsProvenance(std::as_bytes(std::span(text)));
  REQUIRE(restored);
  if (!restored) return;
  CHECK(*restored == source);
  CHECK(extract::ReconstructEndingResultsSource(*restored) == bytes);
  CHECK(ImportRefusal(source).empty());
}

TEST_CASE(
    "Ending results import refuses atlas regions, labels and thresholds the "
    "screen cannot use",
    "[ending-results-catalog]") {
  const auto source = Original();
  auto clut = source;
  clut.regions[5].clut = static_cast<std::uint16_t>(kAtlasClut + 1);
  CHECK(ImportRefusal(clut).contains(
      "are not an atlas page and the atlas palette"));
  auto page = source;
  page.regions[5].texture_page =
      static_cast<std::uint16_t>(kFirstAtlasPage + kAtlasPages);
  CHECK(ImportRefusal(page).contains(
      "are not an atlas page and the atlas palette"));
  auto empty = source;
  empty.rank_labels[3][0] = 0;
  CHECK(ImportRefusal(empty).contains("a label names 1 to 3"));
  auto past = source;
  past.rank_labels[3][1] =
      static_cast<std::uint8_t>(extract::kEndingResultsRegionCount);
  CHECK(ImportRefusal(past).contains("names region 69; there are 69"));
  auto titles = source;
  titles.title_thresholds[3] =
      static_cast<std::uint16_t>(content::kRankedTitleCount + 1);
  CHECK(ImportRefusal(titles).contains("title threshold 17 is outside 0..16"));
  auto wide = source;
  wide.regions[5].u = 250;
  CHECK(ImportRefusal(wide).contains("x + width is 258"));
  auto last = source;
  last.score_thresholds[extract::kEndingResultsRankCount - 1] = 1;
  CHECK(ImportRefusal(last).contains(
      "the last rank checked must need 0 titles and score 0"));
}

TEST_CASE(
    "Ending results import names each region, rank and color and its tables "
    "read back",
    "[ending-results-catalog][content-tables]") {
  const auto catalog = ImportedOriginal();
  REQUIRE(catalog.regions.size() == extract::kEndingResultsRegionCount);
  REQUIRE(catalog.ranks.size() == extract::kEndingResultsRankCount);
  CHECK(catalog.regions[28] ==
        content::ResultsRegion{.id = "results-region.master",
                               .page = 1,
                               .x = 84,
                               .y = 28,
                               .width = 8,
                               .height = 8});
  CHECK(catalog.Glyph(content::ResultsGlyph::kColon).id ==
        "results-region.colon");
  CHECK(catalog.Glyph(content::ResultsGlyph::kRiskbreakerRank).id ==
        "results-region.riskbreaker-rank");
  CHECK(catalog.ranks[0] ==
        content::RiskbreakerRank{.id = "riskbreaker-rank.grand-master-breaker",
                                 .check_order = 10,
                                 .minimum_titles = 15,
                                 .minimum_score = 15000,
                                 .background = 0,
                                 .words = {27, 28}});
  CHECK(catalog.ranks[15].id == "riskbreaker-rank.normal-agent");
  CHECK(catalog.ranks[15].check_order == 160);
  CHECK(catalog.Color(content::ResultsColorRole::kMissionCompleteMiddle) ==
        content::ResultsColor{1, 2, 3});
}

TEST_CASE("Ending results import formats tables that parse back to it",
          "[ending-results-catalog][content-tables]") {
  const auto catalog = ImportedOriginal();
  const CatalogTexts texts(catalog);
  CHECK(texts.regions.starts_with(
      "id,display_name,image,x,y,width,height\n"
      "results-region.digit-0,digit 0,image.results.labels,0,0,8,8\n"));
  CHECK(
      texts.regions.contains("\nresults-region.master,master,image.results."
                             "rank-titles-1,84,28,8,8\n"));
  CHECK(texts.ranks.starts_with(
      "id,display_name,check_order,minimum_titles,minimum_score,background\n"
      "riskbreaker-rank.grand-master-breaker,grand master breaker,10,15,15000,"
      "image.results.rank-screen-00\n"));
  CHECK(texts.words.starts_with(
      "rank,position,region\n"
      "riskbreaker-rank.grand-master-breaker,1,results-region.grand\n"
      "riskbreaker-rank.grand-master-breaker,2,results-region.master\n"));
  CHECK(
      texts.colors.contains("\nresults-color.mission-complete-middle,"
                            "mission complete middle,1,2,3\n"));
  const auto parsed = content::ParseEndingResultsCatalog(texts.Texts());
  REQUIRE(parsed);
  if (parsed) CHECK(*parsed == catalog);
}

TEST_CASE("Committed ending results schemas match the authoring contract",
          "[ending-results-catalog][content-tables]") {
  const std::array<std::pair<std::string_view, const content::TableSpec*>, 4>
      schemas{{{"results-regions", &content::ResultsRegionsSpec()},
               {"riskbreaker-ranks", &content::RiskbreakerRanksSpec()},
               {"riskbreaker-rank-words", &content::RiskbreakerRankWordsSpec()},
               {"results-colors", &content::ResultsColorsSpec()}}};
  for (const auto& [name, spec] : schemas) {
    INFO(name);
    auto schema = ReadText(
        std::filesystem::path("Native\\Content\\schemas\\catalogs\\ending") /
        (std::string(name) + ".schema.json"));
    std::erase(schema, '\r');
    CHECK(schema == content::FormatTableSchema(*spec));
  }
}

TEST_CASE("Ending results tables refuse what the screen cannot draw",
          "[ending-results-catalog]") {
  const auto sample = VS::test_support::SampleEndingResults();
  const CatalogTexts valid(sample);
  const auto parsed = content::ParseEndingResultsCatalog(valid.Texts());
  REQUIRE(parsed);
  if (parsed) CHECK(*parsed == sample);
  CHECK(SampleRefusal(&CatalogTexts::regions, "rank-titles-1,40,0,48,16",
                      "rank-titles-1,220,0,48,16")
            .contains("x + width is 268; a page is 256 columns wide"));
  CHECK(SampleRefusal(&CatalogTexts::regions, "rank-titles-2,0,16,36,16",
                      "rank-titles-2,0,240,36,16")
            .contains("y + height is 256; the screen uploads 255 rows"));
  CHECK(SampleRefusal(&CatalogTexts::regions, "\nresults-region.colon,",
                      "\nresults-region.colon-2,")
            .contains("missing required region results-region.colon"));
  CHECK(SampleRefusal(&CatalogTexts::ranks, "test agent,20,", "test agent,10,")
            .contains("10 repeats the check order of line 2"));
  // Checked first, the fallback leaves the four-title rank last.
  CHECK(SampleRefusal(&CatalogTexts::ranks, "test agent,20,", "test agent,5,")
            .contains("the last rank checked must need 0 titles and score 0"));
  CHECK_FALSE(
      SampleRefusal(&CatalogTexts::ranks, "rank-screen-15", "rank-screen-16")
          .empty());
}

TEST_CASE("Ending results tables refuse rank words that name no row",
          "[ending-results-catalog]") {
  CHECK(
      SampleRefusal(&CatalogTexts::words, "test-master,2,", "test-master,3,")
          .contains("riskbreaker-rank.test-master has no word at position 2"));
  CHECK(SampleRefusal(
            &CatalogTexts::words,
            "riskbreaker-rank.test-agent,1,results-region.test-agent\n", "")
            .contains("riskbreaker-rank.test-agent has no title word"));
  CHECK(SampleRefusal(&CatalogTexts::words, ",results-region.test-agent",
                      ",results-region.test-unknown")
            .contains("names no row of results-regions"));
  CHECK(SampleRefusal(&CatalogTexts::words, "riskbreaker-rank.test-agent,",
                      "riskbreaker-rank.test-unknown,")
            .contains("names no row of riskbreaker-ranks"));
  CHECK_FALSE(
      SampleRefusal(&CatalogTexts::words, "test-agent,1,", "test-agent,9,")
          .empty());
}

TEST_CASE(
    "Ending results tables refuse repeated or missing colors and no ranks",
    "[ending-results-catalog]") {
  const CatalogTexts valid(VS::test_support::SampleEndingResults());
  const auto duplicate =
      SampleRefusal(&CatalogTexts::colors, "results-color.score-right,",
                    "results-color.score-left,");
  INFO(duplicate);
  CHECK(duplicate.contains(
      "results-colors.csv:6: repeats the key (id=results-color.score-left) of "
      "line 5"));
  CHECK(SampleRefusal(&CatalogTexts::colors,
                      "\nresults-color.rank-title-right,",
                      "\nresults-color.rank-title-centre,")
            .contains("unknown or duplicate color role"));
  CatalogTexts no_ranks = valid;
  no_ranks.ranks = no_ranks.ranks.substr(0, no_ranks.ranks.find('\n') + 1);
  CHECK(no_ranks.Refusal().contains("there is no rank"));
  CatalogTexts short_colors = valid;
  short_colors.colors = short_colors.colors.substr(
      0, short_colors.colors.rfind("results-color."));
  CHECK(short_colors.Refusal().contains("missing required color role"));
}

TEST_CASE(
    "Ending results tables place each role's region on its uploaded atlas page",
    "[ending-results-catalog][ending]") {
  const auto rooms = VS::test_support::CountableFromBits({0x3});
  const auto tables = SampleTables();
  CHECK(tables.countable_rooms == rooms);
  // The sample's glyph n sits at x = 12n on the labels page.
  CHECK(FieldsOf(tables.glyphs.colon) ==
        RegionFields{132, 0, 10, 16, kFirstAtlasPage, kAtlasClut});
  CHECK(FieldsOf(tables.glyphs.digits[9]) ==
        RegionFields{108, 0, 10, 16, kFirstAtlasPage, kAtlasClut});
  CHECK(tables.glyphs.mission_complete[1].u == 216);
  REQUIRE(tables.ranks.size() == 2);
  CHECK(tables.ranks[1].background == "image.results.rank-screen-15");
  CHECK(FieldsOf(tables.ranks[1].words.at(0)) ==
        RegionFields{0, 16, 36, 16, kFirstAtlasPage + 2, kAtlasClut});
}

TEST_CASE(
    "Ending results tables give each rank its thresholds, screen and words",
    "[ending-results-catalog][ending]") {
  const auto tables = SampleTables();
  REQUIRE(tables.ranks.size() == 2);
  const auto& master = tables.ranks[0];
  CHECK((master.minimum_titles == 4 && master.minimum_score == 1000));
  CHECK(master.background == "image.results.rank-screen-00");
  REQUIRE(master.words.size() == 2);
  CHECK(FieldsOf(master.words[1]) ==
        RegionFields{40, 0, 48, 16, kFirstAtlasPage + 1, kAtlasClut});
}

TEST_CASE("Ending results tables tint each role with its color",
          "[ending-results-catalog][ending]") {
  const auto tables = SampleTables();
  // Role n's color is (10n, 100, 200); the mission-complete heading meets in
  // its middle color (issue #259).
  CHECK(tables.tints.congratulations[1].r == 10);
  CHECK(tables.tints.congratulations[2].r == 20);
  CHECK(tables.tints.counting_score[0].r == 50);
  CHECK(tables.tints.rank_label[1].r == 140);
  CHECK(tables.tints.rank_label[1].step == 0);
}

TEST_CASE(
    "Ending results converter preserves ownership edits and repairs missing "
    "schemas",
    "[ending-results-catalog]") {
  VS::test_support::ScratchDataRoot root("test-ending-results");
  const auto data = ConvertedSource(root);
  const auto csv = data / content::kRiskbreakerRanksPath;
  const auto text = ReadText(csv);
  const auto stamp = std::filesystem::last_write_time(csv);
  CHECK(text.starts_with("id,display_name,check_order"));
  std::filesystem::remove(data /
                          "catalogs/ending/riskbreaker-ranks.schema.json");
  REQUIRE(extract::ConvertDiscEndingResults(data, false));
  CHECK(ReadText(csv) == text);
  CHECK(std::filesystem::last_write_time(csv) == stamp);
  CHECK(std::filesystem::is_regular_file(
      data / "catalogs/ending/riskbreaker-ranks.schema.json"));
  const auto repeat = extract::ConvertDiscEndingResults(data, false);
  REQUIRE(repeat);
  if (repeat) CHECK(repeat->unchanged == 1);
}

TEST_CASE("Ending results converter output opens in the data store",
          "[ending-results-catalog]") {
  VS::test_support::ScratchDataRoot root("test-ending-results");
  const auto opened = content::DataStore::Open(ConvertedSource(root));
  REQUIRE(opened);
  const auto* store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  const auto* catalog = store->EndingResults();
  REQUIRE(catalog != nullptr);
  CHECK(catalog->ranks.size() == extract::kEndingResultsRankCount);
}

TEST_CASE("Ending results converter refuses tables it does not own",
          "[ending-results-catalog]") {
  VS::test_support::ScratchDataRoot root("test-ending-results");
  Source(root, "foreign");
  root.Write("foreign/catalogs/ending/results-colors.csv", "not owned");
  CHECK_FALSE(extract::ConvertDiscEndingResults(root.Root() / "foreign", true));
}

TEST_CASE(
    "Ending results converter refuses stale sources without replacing "
    "authored data",
    "[ending-results-catalog]") {
  VS::test_support::ScratchDataRoot root("test-ending-results");
  Source(root, "source");
  const auto data = root.Root() / "source";
  REQUIRE(extract::ConvertDiscEndingResults(data, false));
  const auto csv = data / content::kResultsRegionsPath;
  const auto original = ReadText(csv);
  auto source = ReadText(data / "disc/ENDING/ENDING.PRG");
  source.front() = 'x';
  root.Write("source/disc/ENDING/ENDING.PRG", source);
  CHECK_FALSE(extract::ConvertDiscEndingResults(data, false));
  CHECK(ReadText(csv) == original);
}

TEST_CASE(
    "Ending results configured disc and persisted provenance reload the "
    "original tables exactly",
    "[ending-results-catalog][content-tables][extract]") {
  const auto section = ConfiguredSection();
  if (section.empty()) SKIP("configured extracted ENDING.PRG is unavailable");
  const auto imported = extract::DecodeEndingResults(section);
  REQUIRE(imported);
  if (!imported) return;
  const auto& original = imported->original;
  CHECK(std::ranges::equal(extract::ReconstructEndingResultsSource(original),
                           section));
  const auto provenance = extract::ReadFileBytes(
      ConfiguredData() / extract::kEndingResultsImportPath);
  REQUIRE(provenance);
  if (!provenance) return;
  const auto restored = extract::ParseEndingResultsProvenance(*provenance);
  REQUIRE(restored);
  if (restored) CHECK(*restored == original);
  // ENDING.PRG's countable rooms are the field's (BATTLE.PRG, G00038).
  CHECK(std::ranges::equal(original.countable_room_words,
                           ConfiguredCountableRooms()));
}

TEST_CASE(
    "Ending results screen draws every configured original rank's thresholds "
    "and words",
    "[ending-results-catalog][content-tables][extract]") {
  const auto imported = ConfiguredImport();
  const auto tables = ending::ResultsTablesFrom(imported.definitions, {});
  REQUIRE(tables.ranks.size() == extract::kEndingResultsRankCount);
  for (std::size_t rank = 0; rank < tables.ranks.size(); ++rank) {
    CheckDrawnRank(tables.ranks[rank], imported.original, rank);
  }
}

TEST_CASE(
    "Ending results screen draws the configured original glyphs and tints",
    "[ending-results-catalog][content-tables][extract]") {
  const auto imported = ConfiguredImport();
  const auto& original = imported.original;
  const auto tables = ending::ResultsTablesFrom(imported.definitions, {});
  for (std::size_t digit = 0; digit < tables.glyphs.digits.size(); ++digit) {
    CHECK(FieldsOf(tables.glyphs.digits.at(digit)) ==
          FieldsOf(original.regions.at(digit)));
  }
  CHECK(FieldsOf(tables.glyphs.colon) ==
        OriginalRegion(original, "results-region.colon"));
  CHECK(FieldsOf(tables.glyphs.rank_heading) ==
        OriginalRegion(original, "results-region.riskbreaker-rank"));
  CHECK(FieldsOf(tables.glyphs.mission_complete[1]) ==
        OriginalRegion(original, "results-region.mission-complete-2"));
  const auto& middle = tables.tints.congratulations[1];
  CHECK((middle.r == original.tints[1].red &&
         middle.g == original.tints[1].green &&
         middle.b == original.tints[1].blue));
}

TEST_CASE("Ending results data store publishes the configured imported catalog",
          "[ending-results-catalog][content-tables][extract]") {
  const auto imported = ConfiguredImport();
  content::DataStore::ScopedOverride restore;
  if (!content::DataStore::OpenShared("Native\\data")) {
    SKIP("Extracted Native/data does not open");
  }
  const auto* store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  const auto* published = store->EndingResults();
  REQUIRE(published != nullptr);
  CHECK(*published == imported.definitions);
}
