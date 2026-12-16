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

#include "Content/PuzzleChallengeCatalog.hpp"
#include "Extract/WorkshopRecipeConversion.hpp"

namespace VS::Extract {

inline constexpr std::size_t kPuzzleChallengeSourceOffset = 0x10440;
inline constexpr std::size_t kPuzzleChallengeRecordBytes = 8;
inline constexpr std::size_t kPuzzleChallengeRecordCount = 64;
inline constexpr std::size_t kPuzzleChallengeSourceBytes =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped constant.
    kPuzzleChallengeRecordBytes * kPuzzleChallengeRecordCount;
inline constexpr std::string_view kPuzzleChallengeImportPath{
    "catalogs/world/import/puzzle-challenges.json",
};
inline constexpr std::string_view kPuzzleChallengeSchemaPath{
    "catalogs/world/puzzle-challenges.schema.json",
};

struct PuzzleChallengeSourceRecord {
  std::int16_t legacy_zone = 0;
  std::int16_t legacy_map_id = 0;
  std::int16_t par_seconds = 0;
  std::int16_t rank_cap = 0;
  bool placeholder = true;
  std::string zone;
  std::string room;
  std::string challenge;

  bool operator==(const PuzzleChallengeSourceRecord&) const = default;
};

struct PuzzleChallengeProvenance {
  std::string source_sha256;
  std::array<PuzzleChallengeSourceRecord, kPuzzleChallengeRecordCount> records;

  bool operator==(const PuzzleChallengeProvenance&) const = default;
};

struct DecodedPuzzleChallenges {
  PuzzleChallengeProvenance provenance;
  Content::PuzzleChallengeCatalog catalog;
};

[[nodiscard]] std::expected<DecodedPuzzleChallenges, std::string>
DecodePuzzleChallengeRecords(std::span<const std::byte> bytes,
                             std::string_view zones, std::string_view rooms);
[[nodiscard]] std::vector<std::byte> ReconstructPuzzleChallengeRecords(
    const PuzzleChallengeProvenance& provenance);
[[nodiscard]] std::string FormatPuzzleChallengeProvenance(
    const PuzzleChallengeProvenance& provenance);
[[nodiscard]] std::expected<PuzzleChallengeProvenance, std::string>
ParsePuzzleChallengeProvenance(std::span<const std::byte> bytes);

[[nodiscard]] std::expected<TableConversionReport, std::string>
ConvertDiscPuzzleChallenges(const std::filesystem::path& root, bool force);

}  // namespace VS::Extract
