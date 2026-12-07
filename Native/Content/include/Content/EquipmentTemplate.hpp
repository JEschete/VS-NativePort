#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <functional>
#include <string>
#include <string_view>

#include "Content/GameplayDomains.hpp"

namespace VS::Content {

struct EquipmentAttributes {
  std::int32_t strength = 0;
  std::int32_t intelligence = 0;
  std::int32_t agility = 0;
  bool operator==(const EquipmentAttributes&) const = default;
};

struct EquipmentDurability {
  // DP uses hundredths of a displayed point; PP uses whole points.
  std::uint32_t dp = 0;
  std::uint32_t max_dp = 0;
  std::uint32_t pp = 0;
  std::uint32_t max_pp = 0;
  bool operator==(const EquipmentDurability&) const = default;
};

using EquipmentTypeRatings = std::array<std::int32_t, kDamageTypes.size()>;
using EquipmentClassRatings = std::array<std::int32_t, kEnemyClasses.size()>;
using EquipmentAffinities = std::array<std::int32_t, kPartAffinities.size()>;

// Validate the model and the selected material/palette through their producer.
using EquipmentAppearanceResolver =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped callback.
    std::function<std::expected<void, std::string>(std::string_view model,
                                                   std::string_view material)>;

}  // namespace VS::Content
