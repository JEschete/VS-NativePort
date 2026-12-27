#include "Content/EndingResultsCatalog.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ScoreText.hpp"
#include "Platform/Paths.hpp"

namespace VS::Content {
namespace {
constexpr std::array<EnumValue, kResultsAtlasPageCount> kPages{{
    {0, "image.results.labels"},
    {1, "image.results.rank-titles-1"},
    {2, "image.results.rank-titles-2"},
}};
constexpr std::array<EnumValue, kResultsRankScreenCount> kRankScreens{{
    {0, "image.results.rank-screen-00"},
    {1, "image.results.rank-screen-01"},
    {2, "image.results.rank-screen-02"},
    {3, "image.results.rank-screen-03"},
    {4, "image.results.rank-screen-04"},
    {5, "image.results.rank-screen-05"},
    {6, "image.results.rank-screen-06"},
    {7, "image.results.rank-screen-07"},
    {8, "image.results.rank-screen-08"},
    {9, "image.results.rank-screen-09"},
    {10, "image.results.rank-screen-10"},
    {11, "image.results.rank-screen-11"},
    {12, "image.results.rank-screen-12"},
    {13, "image.results.rank-screen-13"},
    {14, "image.results.rank-screen-14"},
    {15, "image.results.rank-screen-15"},
}};
constexpr std::array<std::string_view, kResultsGlyphCount> kGlyphNames{
    "digit-0",
    "digit-1",
    "digit-2",
    "digit-3",
    "digit-4",
    "digit-5",
    "digit-6",
    "digit-7",
    "digit-8",
    "digit-9",
    "thousands-separator",
    "colon",
    "score",
    "points",
    "map-completed",
    "percent",
    "riskbreaker-rank",
    "mission-complete-1",
    "mission-complete-2",
};
constexpr std::array<std::string_view, kResultsColorCount> kColorNames{
    "mission-complete-left",
    "mission-complete-middle",
    "mission-complete-right",
    "score-left",
    "score-right",
    "score-counting-left",
    "score-counting-right",
    "map-completed-left",
    "map-completed-right",
    "map-completed-counting-left",
    "map-completed-counting-right",
    "rank-heading-left",
    "rank-heading-right",
    "rank-title-left",
    "rank-title-right",
};
using RegionNames = std::array<std::string_view, kOriginalResultsRegionCount>;
constexpr RegionNames kOriginalRegionNames{
    "digit-0",
    "digit-1",
    "digit-2",
    "digit-3",
    "digit-4",
    "digit-5",
    "digit-6",
    "digit-7",
    "digit-8",
    "digit-9",
    "thousands-separator",
    "bonus",
    "riskbreaker-rank",
    "strength",
    "agility",
    "intelligence",
    "hp",
    "mp",
    "score",
    "percent",
    "points",
    "map-completed",
    "mission-complete-1",
    "mission-complete-2",
    "plus",
    "minus",
    "colon",
    "grand",
    "master",
    "breaker",
    "paladin",
    "gladiator",
    "raging",
    "berserker",
    "radiant",
    "courageous",
    "adventurer",
    "knight",
    "berserker-2",
    "archer",
    "treasure",
    "hunter",
    "daredevil",
    "wrestler",
    "blade",
    "fencer",
    "swordsman",
    "axeman",
    "of",
    "speed",
    "beast",
    "punisher",
    "power",
    "spearman",
    "seeker",
    "mystic",
    "wanderer",
    "destroyer",
    "gladiator-2",
    "spectrebane",
    "normal",
    "phantom",
    "fighter",
    "demon",
    "eater",
    "agent",
    "dragon",
    "slayer",
    "cartographer",
};
constexpr std::string_view kRegionPrefix = "results-region.";
constexpr std::string_view kColorPrefix = "results-color.";
constexpr auto kPageColumns = static_cast<std::int64_t>(kResultsPageWidth);
constexpr auto kPageRows = static_cast<std::int64_t>(kResultsPageRows);
constexpr auto kTitleWords = static_cast<std::int64_t>(kMaximumRankTitleWords);

constexpr ColumnSpec kId = {
    .name = "id",
    .type = ColumnType::kId,
    .references = {},
    .description = "Semantic identity.",
};
constexpr ColumnSpec Integer(std::string_view name, std::int64_t minimum,
                             std::int64_t maximum,
                             std::string_view description) {
  return {.name = name,
          .minimum = minimum,
          .maximum = maximum,
          .references = {},
          .description = description};
}
constexpr ColumnSpec Reference(std::string_view name, std::string_view table,
                               std::string_view description) {
  return {.name = name,
          .type = ColumnType::kReference,
          .references = table,
          .description = description};
}

enum RegionColumn : std::uint8_t {
  kRegionIdColumn,
  kPageColumn,
  kXColumn,
  kYColumn,
  kWidthColumn,
  kHeightColumn,
};
constexpr std::array kRegionColumns{
    kId,
    EnumColumn("image", kPages,
               "The results atlas page the region is cut from: 256 by 255 "
               "4-bit pixels drawn with the labels page's palette."),
    Integer("x", 0, kPageColumns - 1, "The region's left column."),
    Integer("y", 0, kPageRows - 1, "The region's top row."),
    Integer("width", 1, kPageColumns - 1,
            "Columns; x + width is at most 256. Layouts advance by it."),
    Integer("height", 1, kPageRows,
            "Rows; y + height is at most 255, the rows the screen uploads."),
};

enum RankColumn : std::uint8_t {
  kRankIdColumn,
  kCheckOrderColumn,
  kMinimumTitlesColumn,
  kMinimumScoreColumn,
  kBackgroundColumn,
  kLabelColumn,
};
constexpr std::array kRankColumns{
    kId,
    Integer("check_order", 0, UINT32_MAX,
            "Ranks are checked from the lowest check_order; a clear is "
            "awarded the first whose minimums it meets. Unique; the last rank "
            "needs 0 titles and score 0 so every clear has a rank."),
    Integer("minimum_titles", 0, kRankedTitleCount,
            "How many of the sixteen ranked titles (title bits 0-15 of the "
            "clear record) the clear must hold."),
    Integer("minimum_score", 0, kMaximumClearScore,
            "The clear's final score must be at least this."),
    EnumColumn("background", kRankScreens,
               "The results image drawn behind the screen for this rank. A "
               "new background needs its image registered in "
               "Content/ResultImages."),
    ColumnSpec{
        .name = "label",
        .type = ColumnType::kText,
        .references = {},
        .description =
            "A text.* catalog ID or a custom single-line native label. "
            "Use {level} for the level glyph.",
    },
};

enum WordColumn : std::uint8_t {
  kWordRankColumn,
  kPositionColumn,
  kWordRegionColumn,
};
constexpr std::array kWordColumns{
    Reference("rank", "riskbreaker-ranks",
              "The rank whose title the word is part of."),
    Integer("position", 1, kTitleWords,
            "The word's place in the title from 1; a rank's positions run "
            "from 1 without gaps. The title is centred by its words' total "
            "width."),
    Reference("region", "results-regions", "The region drawn for the word."),
};

enum ColorColumn : std::uint8_t {
  kColorIdColumn,
  kRedColumn,
  kGreenColumn,
  kBlueColumn,
};
constexpr std::array kColorColumns{
    kId,
    Integer("red", 0, UINT8_MAX, "Red at full brightness."),
    Integer("green", 0, UINT8_MAX, "Green at full brightness."),
    Integer("blue", 0, UINT8_MAX, "Blue at full brightness."),
};

constexpr std::array<std::string_view, 1> kIdKey{"id"};
constexpr std::array<std::string_view, 2> kWordKey{"rank", "position"};
constexpr TableSpec kRegionsSpec = {
    .name = "results-regions",
    .description =
        "Where each label, digit and rank-title word of the clear "
        "results screen sits on the results atlas pages.",
    .columns = kRegionColumns,
    .key = kIdKey,
};
constexpr TableSpec kRanksSpec = {
    .name = "riskbreaker-ranks",
    .description =
        "The Riskbreaker ranks a clear can be awarded, in check "
        "order, and each one's results background and Score screen label.",
    .columns = kRankColumns,
    .key = kIdKey,
};
constexpr TableSpec kWordsSpec = {
    .name = "riskbreaker-rank-words",
    .description =
        "The regions each rank's title is drawn from, in reading "
        "order.",
    .columns = kWordColumns,
    .key = kWordKey,
};
constexpr TableSpec kColorsSpec = {
    .name = "results-colors",
    .description =
        "The colors the clear results screen blends over its "
        "regions; every role is required.",
    .columns = kColorColumns,
    .key = kIdKey,
};

std::string Label(std::string_view id) {
  std::string label(id.substr(id.find('.') + 1));
  std::ranges::replace(label, '-', ' ');
  return label;
}

std::expected<std::vector<ResultsRegion>, std::string> RegionsFrom(
    std::span<const TableRow> rows) {
  std::vector<ResultsRegion> regions;
  for (const auto& row : rows) {
    const auto value = [&row](std::size_t column) {
      return static_cast<std::uint8_t>(row.values[column]);
    };
    const ResultsRegion region{.id = row.cells[kRegionIdColumn],
                               .page = value(kPageColumn),
                               .x = value(kXColumn),
                               .y = value(kYColumn),
                               .width = value(kWidthColumn),
                               .height = value(kHeightColumn)};
    if (std::size_t{region.x} + region.width > kResultsPageWidth) {
      return std::unexpected(
          CellError(row.source, row.line, "width",
                    std::format("x + width is {}; a page is {} columns wide",
                                region.x + region.width, kResultsPageWidth)));
    }
    if (std::size_t{region.y} + region.height > kResultsPageRows) {
      return std::unexpected(
          CellError(row.source, row.line, "height",
                    std::format("y + height is {}; the screen uploads {} rows",
                                region.y + region.height, kResultsPageRows)));
    }
    regions.push_back(region);
  }
  return regions;
}

std::expected<std::vector<RiskbreakerRank>, std::string> RanksFrom(
    std::span<const TableRow> rows) {
  std::vector<std::pair<const TableRow*, RiskbreakerRank>> ranks;
  std::map<std::uint32_t, std::size_t> orders;
  for (const auto& row : rows) {
    const auto order =
        static_cast<std::uint32_t>(row.values[kCheckOrderColumn]);
    if (const auto [found, added] = orders.emplace(order, row.line); !added) {
      return std::unexpected(
          CellError(row.source, row.line, "check_order",
                    std::format("{} repeats the check order of line {}", order,
                                found->second)));
    }
    ranks.emplace_back(
        &row, RiskbreakerRank{.id = row.cells[kRankIdColumn],
                              .check_order = order,
                              .minimum_titles = static_cast<std::uint8_t>(
                                  row.values[kMinimumTitlesColumn]),
                              .minimum_score = static_cast<std::uint32_t>(
                                  row.values[kMinimumScoreColumn]),
                              .background = static_cast<std::uint8_t>(
                                  row.values[kBackgroundColumn]),
                              .label = row.cells[kLabelColumn],
                              .words = {}});
    const auto& rank = ranks.back().second;
    if (!rank.label.starts_with("text.")) {
      if (const auto label = ResolveScoreRank(rank, nullptr); !label) {
        return std::unexpected(
            CellError(row.source, row.line, "label", label.error()));
      }
    }
  }
  if (ranks.empty()) {
    return std::unexpected(
        CellError(kRiskbreakerRanksPath, 1, "id", "there is no rank"));
  }
  std::ranges::sort(ranks, {},
                    [](const auto& entry) { return entry.second.check_order; });
  const auto& [last_row, last] = ranks.back();
  if (last.minimum_titles != 0 || last.minimum_score != 0) {
    return std::unexpected(
        CellError(last_row->source, last_row->line, "minimum_score",
                  "the last rank checked must need 0 titles and score 0 so "
                  "every clear has a rank"));
  }
  std::vector<RiskbreakerRank> sorted;
  sorted.reserve(ranks.size());
  for (auto& entry : ranks) sorted.push_back(std::move(entry.second));
  return sorted;
}

template <typename Item>
std::map<std::string, std::size_t, std::less<>> IndexOf(
    const std::vector<Item>& items) {
  std::map<std::string, std::size_t, std::less<>> index;
  for (std::size_t item = 0; item < items.size(); ++item) {
    index.emplace(items[item].id, item);
  }
  return index;
}

std::expected<void, std::string> AddWords(
    std::span<const TableRow> rows, std::vector<RiskbreakerRank>& ranks,
    const std::vector<ResultsRegion>& regions) {
  const auto rank_index = IndexOf(ranks);
  const auto region_index = IndexOf(regions);
  std::vector<std::map<std::int64_t, std::size_t>> words(ranks.size());
  for (const auto& row : rows) {
    const auto rank = rank_index.find(row.cells[kWordRankColumn]);
    if (rank == rank_index.end()) {
      return std::unexpected(CellError(row.source, row.line, "rank",
                                       "names no row of riskbreaker-ranks"));
    }
    const auto region = region_index.find(row.cells[kWordRegionColumn]);
    if (region == region_index.end()) {
      return std::unexpected(CellError(row.source, row.line, "region",
                                       "names no row of results-regions"));
    }
    words[rank->second].emplace(row.values[kPositionColumn], region->second);
  }
  for (std::size_t rank = 0; rank < ranks.size(); ++rank) {
    std::int64_t expected = 1;
    for (const auto& [position, region] : words[rank]) {
      if (position != expected) {
        return std::unexpected(
            CellError(kRiskbreakerRankWordsPath, 1, "position",
                      std::format("{} has no word at position {}",
                                  ranks[rank].id, expected)));
      }
      ranks[rank].words.push_back(region);
      ++expected;
    }
    if (ranks[rank].words.empty()) {
      return std::unexpected(
          CellError(kRiskbreakerRankWordsPath, 1, "rank",
                    std::format("{} has no title word", ranks[rank].id)));
    }
  }
  return {};
}

std::expected<std::array<ResultsColor, kResultsColorCount>, std::string>
ColorsFrom(std::span<const TableRow> rows) {
  std::array<ResultsColor, kResultsColorCount> colors{};
  std::set<std::size_t> seen;
  for (const auto& row : rows) {
    std::size_t role = 0;
    while (role < kColorNames.size() &&
           ResultsColorIdentity(static_cast<ResultsColorRole>(role)) !=
               row.cells[kColorIdColumn]) {
      ++role;
    }
    if (role == kColorNames.size() || !seen.insert(role).second) {
      return std::unexpected(CellError(row.source, row.line, "id",
                                       "unknown or duplicate color role"));
    }
    colors[role] = {static_cast<std::uint8_t>(row.values[kRedColumn]),
                    static_cast<std::uint8_t>(row.values[kGreenColumn]),
                    static_cast<std::uint8_t>(row.values[kBlueColumn])};
  }
  if (seen.size() != kColorNames.size()) {
    return std::unexpected(
        CellError(kResultsColorsPath, 1, "id", "missing required color role"));
  }
  return colors;
}

struct CatalogRows {
  std::span<const TableRow> regions;
  std::span<const TableRow> ranks;
  std::span<const TableRow> words;
  std::span<const TableRow> colors;
};

std::expected<EndingResultsCatalog, std::string> FromRows(
    const CatalogRows& rows) {
  EndingResultsCatalog catalog;
  auto regions = RegionsFrom(rows.regions);
  if (!regions) return std::unexpected(regions.error());
  catalog.regions = std::move(*regions);
  const auto region_index = IndexOf(catalog.regions);
  for (std::size_t glyph = 0; glyph < kResultsGlyphCount; ++glyph) {
    const auto id = ResultsGlyphIdentity(static_cast<ResultsGlyph>(glyph));
    const auto found = region_index.find(id);
    if (found == region_index.end()) {
      return std::unexpected(
          CellError(kResultsRegionsPath, 1, "id",
                    std::format("missing required region {}", id)));
    }
    catalog.glyphs[glyph] = found->second;
  }
  auto ranks = RanksFrom(rows.ranks);
  if (!ranks) return std::unexpected(ranks.error());
  catalog.ranks = std::move(*ranks);
  if (auto added = AddWords(rows.words, catalog.ranks, catalog.regions);
      !added) {
    return std::unexpected(added.error());
  }
  auto colors = ColorsFrom(rows.colors);
  if (!colors) return std::unexpected(colors.error());
  catalog.colors = *colors;
  return catalog;
}
}  // namespace

std::span<const EnumValue> ResultsAtlasPageNames() { return kPages; }
std::span<const EnumValue> ResultsRankScreenNames() { return kRankScreens; }
std::string ResultsGlyphIdentity(ResultsGlyph glyph) {
  return std::string(kRegionPrefix) +
         std::string(kGlyphNames.at(static_cast<std::size_t>(glyph)));
}
std::string ResultsColorIdentity(ResultsColorRole role) {
  return std::string(kColorPrefix) +
         std::string(kColorNames.at(static_cast<std::size_t>(role)));
}
std::string OriginalResultsRegionIdentity(std::size_t region) {
  return std::string(kRegionPrefix) +
         std::string(kOriginalRegionNames.at(region));
}
std::optional<std::size_t> OriginalResultsRegionIndex(
    std::string_view region_id) noexcept {
  if (!region_id.starts_with(kRegionPrefix)) {
    return std::nullopt;
  }
  region_id.remove_prefix(kRegionPrefix.size());
  const auto name = std::ranges::find(kOriginalRegionNames, region_id);
  if (name == kOriginalRegionNames.end()) {
    return std::nullopt;
  }
  return static_cast<std::size_t>(
      std::distance(kOriginalRegionNames.begin(), name));
}
const ResultsRegion& EndingResultsCatalog::Glyph(ResultsGlyph glyph) const {
  return regions.at(glyphs.at(static_cast<std::size_t>(glyph)));
}
const ResultsColor& EndingResultsCatalog::Color(ResultsColorRole role) const {
  return colors.at(static_cast<std::size_t>(role));
}
const TableSpec& ResultsRegionsSpec() { return kRegionsSpec; }
const TableSpec& RiskbreakerRanksSpec() { return kRanksSpec; }
const TableSpec& RiskbreakerRankWordsSpec() { return kWordsSpec; }
const TableSpec& ResultsColorsSpec() { return kColorsSpec; }
std::vector<CatalogTableSource> EndingResultsCatalogSources() {
  return {{kRegionsSpec, Platform::Utf8Path(kResultsRegionsPath)},
          {kRanksSpec, Platform::Utf8Path(kRiskbreakerRanksPath)},
          {kWordsSpec, Platform::Utf8Path(kRiskbreakerRankWordsPath)},
          {kColorsSpec, Platform::Utf8Path(kResultsColorsPath)}};
}
std::string FormatResultsRegions(const EndingResultsCatalog& catalog) {
  std::vector<std::vector<std::string>> rows{
      {"id", "display_name", "image", "x", "y", "width", "height"}};
  for (const auto& region : catalog.regions) {
    rows.push_back(
        {region.id, Label(region.id), std::string(kPages.at(region.page).name),
         std::to_string(region.x), std::to_string(region.y),
         std::to_string(region.width), std::to_string(region.height)});
  }
  return FormatCsv(rows);
}
std::string FormatRiskbreakerRanks(const EndingResultsCatalog& catalog) {
  std::vector<std::vector<std::string>> rows{
      {"id", "display_name", "check_order", "minimum_titles", "minimum_score",
       "background", "label"}};
  for (const auto& rank : catalog.ranks) {
    rows.push_back({rank.id, Label(rank.id), std::to_string(rank.check_order),
                    std::to_string(rank.minimum_titles),
                    std::to_string(rank.minimum_score),
                    std::string(kRankScreens.at(rank.background).name),
                    rank.label});
  }
  return FormatCsv(rows);
}
std::string FormatRiskbreakerRankWords(const EndingResultsCatalog& catalog) {
  std::vector<std::vector<std::string>> rows{{"rank", "position", "region"}};
  for (const auto& rank : catalog.ranks) {
    for (std::size_t word = 0; word < rank.words.size(); ++word) {
      rows.push_back({rank.id, std::to_string(word + 1),
                      catalog.regions.at(rank.words[word]).id});
    }
  }
  return FormatCsv(rows);
}
std::string FormatResultsColors(const EndingResultsCatalog& catalog) {
  std::vector<std::vector<std::string>> rows{
      {"id", "display_name", "red", "green", "blue"}};
  for (std::size_t role = 0; role < catalog.colors.size(); ++role) {
    const auto id = ResultsColorIdentity(static_cast<ResultsColorRole>(role));
    const auto& color = catalog.colors[role];
    rows.push_back({id, Label(id), std::to_string(color.red),
                    std::to_string(color.green), std::to_string(color.blue)});
  }
  return FormatCsv(rows);
}
std::expected<EndingResultsCatalog, std::string> ParseEndingResultsCatalog(
    const EndingResultsTexts& texts) {
  auto regions = ReadTable(kRegionsSpec, texts.regions, kResultsRegionsPath);
  if (!regions) return std::unexpected(regions.error());
  auto ranks = ReadTable(kRanksSpec, texts.ranks, kRiskbreakerRanksPath);
  if (!ranks) return std::unexpected(ranks.error());
  auto words = ReadTable(kWordsSpec, texts.words, kRiskbreakerRankWordsPath);
  if (!words) return std::unexpected(words.error());
  auto colors = ReadTable(kColorsSpec, texts.colors, kResultsColorsPath);
  if (!colors) return std::unexpected(colors.error());
  return FromRows({*regions, *ranks, *words, *colors});
}
std::expected<EndingResultsCatalog, std::string> LoadEndingResultsCatalog(
    const CatalogDatabase& database) {
  auto regions = database.Read(kRegionsSpec);
  if (!regions) return std::unexpected(regions.error());
  auto ranks = database.Read(kRanksSpec);
  if (!ranks) return std::unexpected(ranks.error());
  auto words = database.Read(kWordsSpec);
  if (!words) return std::unexpected(words.error());
  auto colors = database.Read(kColorsSpec);
  if (!colors) return std::unexpected(colors.error());
  return FromRows({*regions, *ranks, *words, *colors});
}
std::expected<NativeText, std::string> ResolveScoreRank(
    const RiskbreakerRank& rank, const NativeTextCatalog* catalog) {
  std::string_view value = rank.label;
  NativeText result;
  if (value.starts_with("text.")) {
    if (!catalog) {
      return std::unexpected(rank.id + ": missing rank text catalog");
    }
    const auto tokens = catalog->Find(value);
    if (!tokens) return std::unexpected(tokens.error());
    result.assign(tokens->begin(), tokens->end());
  } else {
    // Pre-catalog CSV overrides can include the original view policy.
    if (value.starts_with(kRankTextPrefix)) {
      value.remove_prefix(kRankTextPrefix.size());
    }
    auto parsed = ParseNativeText(value, rank.id);
    if (!parsed) return std::unexpected(parsed.error());
    result = std::move(*parsed);
  }
  if (result.empty() || std::ranges::any_of(result, [](const TextToken& token) {
        return token.kind == TextTokenKind::kArgument ||
               token.kind == TextTokenKind::kNewline;
      })) {
    return std::unexpected(rank.id + ": expected a single-line rank label");
  }
  return result;
}
}  // namespace VS::Content
