#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace VS::Items {
enum class InventoryTable : std::uint8_t {
  kWeapon,
  kShield,
  kBlade,
  kGrip,
  kArmor,
  kGem,
  kMisc,
};
inline constexpr std::size_t kInventoryTableCount = 7;

[[nodiscard]] std::string_view InventoryTableName(InventoryTable table);

// Removed instances and handles issued by another inventory are refused.
struct ItemHandle {
  InventoryTable table = InventoryTable::kWeapon;
  std::uint16_t slot = 0;
  std::uint32_t generation = 0;
  std::uint64_t owner = 0;
  bool operator==(const ItemHandle&) const = default;
};
}  // namespace VS::Items
