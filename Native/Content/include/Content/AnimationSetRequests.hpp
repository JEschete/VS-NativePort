#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "Content/CatalogTable.hpp"
#include "Content/ConversionManifest.hpp"

// Which shared animation set and effect texture each request number loads
// (ASSET_PIPELINE.md §6.2.1, #206): catalogs/actors/animation-set-requests.csv.
// Battle scripts still request a shared bank by number (the request's
// model_id); this table maps that legacy number to stable output IDs, so the
// native loader never translates BATTLE.PRG's sector tables. VS.Extract
// imports the rows from those tables once and keeps authored edits.
namespace VS::Content {

class DataStore;

inline constexpr ConverterVersion kAnimationSetRequestsConverter{
    .name = "animation-set-requests-csv",
    .version = 1,
};
// The set and sheet file tables are in BATTLE.PRG.
inline constexpr std::string_view kAnimationSetRequestsSource{
    "BATTLE/BATTLE.PRG",
};
inline constexpr std::string_view kAnimationSetRequestsOutputId{
    "catalog.actors.animation-set-requests",
};
inline constexpr std::string_view kAnimationSetRequestsPath{
    "catalogs/actors/animation-set-requests.csv",
};
inline constexpr std::string_view kAnimationSetRequestsSchemaPath{
    "catalogs/actors/animation-set-requests.schema.json",
};

struct AnimationSetRequest {
  // The number a request names, a compatibility mapping, not an identity.
  std::uint16_t legacy_request = 0;
  std::string animation_set;   // animation-set.entrance-to-darkness
  std::string effect_texture;  // actor-texture.entrance-to-darkness, or empty

  bool operator==(const AnimationSetRequest&) const = default;
};

struct AnimationSetRequests {
  // By legacy_request.
  std::vector<AnimationSetRequest> requests;

  [[nodiscard]] const AnimationSetRequest* Find(
      std::int32_t legacy_request) const;
  bool operator==(const AnimationSetRequests&) const = default;
};

[[nodiscard]] const TableSpec& AnimationSetRequestsSpec();
[[nodiscard]] std::string FormatAnimationSetRequests(
    const AnimationSetRequests& table);
// The rows of `text`, checked for their syntax and ranges only.
[[nodiscard]] std::expected<AnimationSetRequests, std::string>
ParseAnimationSetRequests(std::string_view text);

// The registered table of `store`: its output must be current
// (RequireConversion), and every row must name a registered esq-json set and
// an etm-png texture or none. Errors name the row and the command that
// writes the table.
[[nodiscard]]
std::expected<std::shared_ptr<const AnimationSetRequests>, std::string>
LoadAnimationSetRequests(const DataStore& store);

}  // namespace VS::Content
