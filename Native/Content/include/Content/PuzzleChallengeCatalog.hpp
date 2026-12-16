#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/CatalogDatabase.hpp"
#include "Content/ConversionManifest.hpp"

namespace VS::Content {

inline constexpr ConverterVersion kPuzzleChallengeConverter{
    .name = "dis-puzzle-challenges",
    .version = 1,
};
inline constexpr std::string_view kPuzzleChallengeSource = "SMALL/IQ.DIS";
inline constexpr std::string_view kPuzzleChallengeOutputId{
    "catalog.world.puzzle-challenges",
};
inline constexpr std::string_view kPuzzleChallengePath{
    "catalogs/world/puzzle-challenges.csv",
};

struct PuzzleChallenge {
  std::string id;
  std::string zone;
  std::string room;
  std::int16_t legacy_zone = 0;
  std::int16_t legacy_map_id = 0;
  std::int16_t par_seconds = 0;
  std::int16_t rank_cap = 0;

  bool operator==(const PuzzleChallenge&) const = default;
};

struct PuzzleChallengeCatalog {
  std::vector<PuzzleChallenge> challenges;

  [[nodiscard]] const PuzzleChallenge* Find(std::int16_t legacy_zone,
                                            std::int16_t legacy_map_id) const;
  bool operator==(const PuzzleChallengeCatalog&) const = default;
};

[[nodiscard]] const TableSpec& PuzzleChallengesSpec();
[[nodiscard]] std::vector<CatalogTableSource> PuzzleChallengeCatalogSources();
[[nodiscard]] std::string PuzzleChallengeIdentity(std::string_view zone,
                                                  std::string_view room);
[[nodiscard]] std::string FormatPuzzleChallenges(
    const PuzzleChallengeCatalog& catalog);

struct PuzzleChallengeTexts {
  std::string_view challenges;
  std::string_view zones;
  std::string_view rooms;
};

[[nodiscard]] std::expected<PuzzleChallengeCatalog, std::string>
ParsePuzzleChallengeCatalog(const PuzzleChallengeTexts& texts);
[[nodiscard]] std::expected<PuzzleChallengeCatalog, std::string>
LoadPuzzleChallengeCatalog(const CatalogDatabase& database);

}  // namespace VS::Content
