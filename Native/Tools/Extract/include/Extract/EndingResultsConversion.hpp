#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/EndingResultsCatalog.hpp"
#include "Extract/WorkshopRecipeConversion.hpp"

// Imports ENDING.PRG's clear results tables (G00804-G00817) and MENU9.PRG's
// Score screen rank labels (G01463) into the catalogs/ending tables. Both
// original extents stay offline in the import provenance and rebuild byte for
// byte; the game reads only the catalog.
namespace VS::Extract {
inline constexpr std::size_t kEndingResultsSourceOffset = 0x72FD4;
inline constexpr std::size_t kEndingResultsSourceBytes = 916;
inline constexpr std::size_t kEndingResultsRoomWords = 16;
inline constexpr std::size_t kEndingResultsRegionCount{
    Content::kOriginalResultsRegionCount,
};
inline constexpr std::size_t kEndingResultsRankCount = 16;
inline constexpr std::size_t kEndingResultsLabelBytes = 4;
inline constexpr std::size_t kEndingResultsScoreWords = 36;
// MENU9.PRG's rank text: one label offset per rank, in halfwords, then the
// labels in rank order, each E7-terminated and padded to a halfword.
inline constexpr std::string_view kEndingResultsRankTextSource{
    "MENU/MENU9.PRG",
};
inline constexpr std::size_t kEndingResultsRankTextOffset = 0x5D64;
inline constexpr std::size_t kEndingResultsRankTextBytes = 384;
inline constexpr std::string_view kEndingResultsImportPath{
    "catalogs/ending/import/results.json",
};

// Offline source records only; the runtime never sees this layout.
struct EndingResultsSourceRegion {
  std::uint8_t u = 0;
  std::uint8_t v = 0;
  std::uint8_t width = 0;
  std::uint8_t height = 0;
  std::uint16_t texture_page = 0;
  std::uint16_t clut = 0;
  bool operator==(const EndingResultsSourceRegion&) const = default;
};
struct EndingResultsSourceTint {
  std::uint8_t red = 0;
  std::uint8_t green = 0;
  std::uint8_t blue = 0;
  std::uint8_t pad = 0;
  bool operator==(const EndingResultsSourceTint&) const = default;
};
// A rank label: its region count, then up to three region indexes.
using EndingResultsSourceLabel =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped type alias.
    std::array<std::uint8_t, kEndingResultsLabelBytes>;
// A Score screen rank label: its game text, and the bytes between its E7 and
// the next label (the halfword padding).
struct EndingResultsSourceRankText {
  std::string markup;
  std::vector<std::uint8_t> padding;
  bool operator==(const EndingResultsSourceRankText&) const = default;
};
struct EndingResultsSource {
  std::array<std::uint32_t, kEndingResultsRoomWords> countable_room_words{};
  std::array<EndingResultsSourceRegion, kEndingResultsRegionCount> regions{};
  std::array<EndingResultsSourceLabel, kEndingResultsRankCount> rank_labels{};
  std::array<EndingResultsSourceTint, Content::kResultsColorCount> tints{};
  std::array<std::uint16_t, kEndingResultsRankCount> title_thresholds{};
  std::array<std::uint32_t, kEndingResultsScoreWords> score_thresholds{};
  // MENU9.PRG's rank text, by rank.
  std::array<EndingResultsSourceRankText, kEndingResultsRankCount> rank_text{};
  bool operator==(const EndingResultsSource&) const = default;
};
struct ImportedEndingResults {
  EndingResultsSource original;
  Content::EndingResultsCatalog definitions;
};

// The semantic names of the original regions and ranks, by legacy index.
[[nodiscard]] std::string EndingResultsRegionIdentity(std::size_t region);
[[nodiscard]] std::string EndingResultsRankIdentity(std::size_t rank);
// `results` is ENDING.PRG's 916-byte extent and `rank_text` MENU9.PRG's
// 384-byte one; refuses rank text whose labels are not laid out one after
// another in rank order or do not decode as game text.
[[nodiscard]] std::expected<EndingResultsSource, std::string>
DecodeEndingResultsSource(std::span<const std::byte> results,
                          std::span<const std::byte> rank_text);
// The ENDING.PRG extent.
[[nodiscard]] std::vector<std::byte> ReconstructEndingResultsSource(
    const EndingResultsSource& source);
// The MENU9.PRG extent; refuses a label that does not encode or start on a
// halfword, and labels that do not fill the extent.
[[nodiscard]] std::expected<std::vector<std::byte>, std::string>
ReconstructEndingResultsRankText(const EndingResultsSource& source);
[[nodiscard]] std::expected<ImportedEndingResults, std::string>
DecodeEndingResults(std::span<const std::byte> results,
                    std::span<const std::byte> rank_text);
struct EndingResultsHashes {
  std::string_view results;
  std::string_view rank_text;
};
[[nodiscard]] std::string FormatEndingResultsProvenance(
    const EndingResultsSource& source, const EndingResultsHashes& hashes);
[[nodiscard]] std::expected<EndingResultsSource, std::string>
ParseEndingResultsProvenance(std::span<const std::byte> bytes);
[[nodiscard]] std::expected<TableConversionReport, std::string>
ConvertDiscEndingResults(const std::filesystem::path& root, bool force);
}  // namespace VS::Extract
