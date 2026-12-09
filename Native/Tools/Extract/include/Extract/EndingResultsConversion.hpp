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

// Imports ENDING.PRG's clear results tables (G00804-G00817) into the
// catalogs/ending tables. The original extent stays offline in the import
// provenance and rebuilds byte for byte; the game reads only the catalog.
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
struct EndingResultsSource {
  std::array<std::uint32_t, kEndingResultsRoomWords> countable_room_words{};
  std::array<EndingResultsSourceRegion, kEndingResultsRegionCount> regions{};
  std::array<EndingResultsSourceLabel, kEndingResultsRankCount> rank_labels{};
  std::array<EndingResultsSourceTint, Content::kResultsColorCount> tints{};
  std::array<std::uint16_t, kEndingResultsRankCount> title_thresholds{};
  std::array<std::uint32_t, kEndingResultsScoreWords> score_thresholds{};
  bool operator==(const EndingResultsSource&) const = default;
};
struct ImportedEndingResults {
  EndingResultsSource original;
  Content::EndingResultsCatalog definitions;
};

// The semantic names of the original regions and ranks, by legacy index.
[[nodiscard]] std::string EndingResultsRegionIdentity(std::size_t region);
[[nodiscard]] std::string EndingResultsRankIdentity(std::size_t rank);
[[nodiscard]] std::expected<EndingResultsSource, std::string>
DecodeEndingResultsSource(std::span<const std::byte> bytes);
[[nodiscard]] std::vector<std::byte> ReconstructEndingResultsSource(
    const EndingResultsSource& source);
[[nodiscard]] std::expected<ImportedEndingResults, std::string>
DecodeEndingResults(std::span<const std::byte> bytes);
[[nodiscard]] std::string FormatEndingResultsProvenance(
    const EndingResultsSource& source, std::string_view source_sha256);
[[nodiscard]] std::expected<EndingResultsSource, std::string>
ParseEndingResultsProvenance(std::span<const std::byte> bytes);
[[nodiscard]] std::expected<TableConversionReport, std::string>
ConvertDiscEndingResults(const std::filesystem::path& root, bool force);
}  // namespace VS::Extract
