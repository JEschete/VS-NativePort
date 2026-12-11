#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/CatalogDatabase.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ResultImages.hpp"

// The clear results screen's tables (ENDING.PRG, #62): where each label, digit
// and rank-title word sits on the results atlas pages (Content/ResultImages),
// the Riskbreaker ranks with the minimums that award them, the words of their
// titles and the line the Score screen labels them with (MENU9.PRG, #554), and
// the colors the screen blends over its regions. The countable rooms
// ENDING.PRG also held are the field's countable room mask.
namespace VS::Content {

inline constexpr ConverterVersion kEndingResultsConverter{
    kEndingResultsCatalogConverters.front(),
};
inline constexpr std::string_view kEndingResultsSource = "ENDING/ENDING.PRG";
inline constexpr std::string_view kEndingResultsOutputId{
    "catalog.ending.results",
};
inline constexpr std::string_view kResultsRegionsPath{
    "catalogs/ending/results-regions.csv",
};
inline constexpr std::string_view kRiskbreakerRanksPath{
    "catalogs/ending/riskbreaker-ranks.csv",
};
inline constexpr std::string_view kRiskbreakerRankWordsPath{
    "catalogs/ending/riskbreaker-rank-words.csv",
};
inline constexpr std::string_view kResultsColorsPath{
    "catalogs/ending/results-colors.csv",
};
// A page's columns, and the rows of it the screen uploads.
inline constexpr std::size_t kResultsPageWidth = 256;
inline constexpr std::size_t kResultsPageRows = 255;
// The sixteen ranked titles are bits 0-15 of the clear record's titles.
inline constexpr std::uint8_t kRankedTitleCount = 16;
inline constexpr std::uint32_t kMaximumClearScore = 999999999;
inline constexpr std::size_t kMaximumRankTitleWords = 8;

// The regions the screen draws in fixed roles. Rank titles draw any regions
// riskbreaker-rank-words names.
enum class ResultsGlyph : std::uint8_t {
  kDigit0,
  kDigit1,
  kDigit2,
  kDigit3,
  kDigit4,
  kDigit5,
  kDigit6,
  kDigit7,
  kDigit8,
  kDigit9,
  kThousandsSeparator,
  kColon,
  kScore,
  kPoints,
  kMapCompleted,
  kPercent,
  kRiskbreakerRank,
  kMissionComplete1,
  kMissionComplete2,
};
inline constexpr std::size_t kResultsGlyphCount = 19;
inline constexpr std::size_t kResultsDigitCount = 10;

// Each draw blends its left color into its right one across its regions; the
// mission-complete heading blends left to middle over its first region and
// middle to right over its second.
enum class ResultsColorRole : std::uint8_t {
  kMissionCompleteLeft,
  kMissionCompleteMiddle,
  kMissionCompleteRight,
  kScoreLeft,
  kScoreRight,
  kScoreCountingLeft,
  kScoreCountingRight,
  kMapCompletedLeft,
  kMapCompletedRight,
  kMapCompletedCountingLeft,
  kMapCompletedCountingRight,
  kRankHeadingLeft,
  kRankHeadingRight,
  kRankTitleLeft,
  kRankTitleRight,
};
inline constexpr std::size_t kResultsColorCount = 15;

// The atlas pages, as ResultsAtlasPages() names them, and the rank screens,
// as ResultsRankScreen() names them, in index order.
[[nodiscard]] std::span<const EnumValue> ResultsAtlasPageNames();
[[nodiscard]] std::span<const EnumValue> ResultsRankScreenNames();
[[nodiscard]] std::string ResultsGlyphIdentity(ResultsGlyph glyph);
[[nodiscard]] std::string ResultsColorIdentity(ResultsColorRole role);

// The original results atlas's regions, in ENDING.PRG's region table order,
// which MENUF.PRG's results atlas shares for its first entries. VS.Extract
// imports them under these ids ("results-region.<name>").
inline constexpr std::size_t kOriginalResultsRegionCount = 69;
[[nodiscard]] std::string OriginalResultsRegionIdentity(std::size_t region);
// The original region `region_id` names, or nothing for any other id.
[[nodiscard]] std::optional<std::size_t> OriginalResultsRegionIndex(
    std::string_view region_id) noexcept;

struct ResultsRegion {
  std::string id;
  std::uint8_t page = 0;  // a ResultsAtlasPages() index
  std::uint8_t x = 0;
  std::uint8_t y = 0;
  std::uint8_t width = 0;
  std::uint8_t height = 0;
  bool operator==(const ResultsRegion&) const = default;
};

struct RiskbreakerRank {
  std::string id;
  std::uint32_t check_order = 0;
  std::uint8_t minimum_titles = 0;
  std::uint32_t minimum_score = 0;
  std::uint8_t background = 0;  // a ResultsRankScreen() index
  // The Score screen's rank line, as game-text markup (Docs/pipeline/TEXT.md).
  std::string label;
  // The title's words in reading order, as indexes into the regions.
  std::vector<std::size_t> words;
  bool operator==(const RiskbreakerRank&) const = default;
};

struct ResultsColor {
  std::uint8_t red = 0;
  std::uint8_t green = 0;
  std::uint8_t blue = 0;
  bool operator==(const ResultsColor&) const = default;
};

struct EndingResultsCatalog {
  std::vector<ResultsRegion> regions;
  // In check order: the first rank whose minimums a clear meets is awarded,
  // and the last needs neither titles nor score.
  std::vector<RiskbreakerRank> ranks;
  // Each glyph role's region index.
  std::array<std::size_t, kResultsGlyphCount> glyphs{};
  std::array<ResultsColor, kResultsColorCount> colors{};

  [[nodiscard]] const ResultsRegion& Glyph(ResultsGlyph glyph) const;
  [[nodiscard]] const ResultsColor& Color(ResultsColorRole role) const;
  bool operator==(const EndingResultsCatalog&) const = default;
};

[[nodiscard]] const TableSpec& ResultsRegionsSpec();
[[nodiscard]] const TableSpec& RiskbreakerRanksSpec();
[[nodiscard]] const TableSpec& RiskbreakerRankWordsSpec();
[[nodiscard]] const TableSpec& ResultsColorsSpec();
[[nodiscard]] std::vector<CatalogTableSource> EndingResultsCatalogSources();
[[nodiscard]] std::string FormatResultsRegions(
    const EndingResultsCatalog& catalog);
[[nodiscard]] std::string FormatRiskbreakerRanks(
    const EndingResultsCatalog& catalog);
[[nodiscard]] std::string FormatRiskbreakerRankWords(
    const EndingResultsCatalog& catalog);
[[nodiscard]] std::string FormatResultsColors(
    const EndingResultsCatalog& catalog);

struct EndingResultsTexts {
  std::string_view regions;
  std::string_view ranks;
  std::string_view words;
  std::string_view colors;
};
[[nodiscard]] std::expected<EndingResultsCatalog, std::string>
ParseEndingResultsCatalog(const EndingResultsTexts& texts);
[[nodiscard]] std::expected<EndingResultsCatalog, std::string>
LoadEndingResultsCatalog(const CatalogDatabase& database);

// `rank`'s label as the E7-terminated game text the Score screen draws. The
// catalog refuses a label that does not encode, so a loaded rank always does.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
EncodeRiskbreakerRankLabel(const RiskbreakerRank& rank);

}  // namespace VS::Content
