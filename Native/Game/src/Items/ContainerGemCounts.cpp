#include "Items/ContainerGemCounts.hpp"

#include <algorithm>

namespace VS::Items {
// decomp: getWeaponsubItemCount (src/MENU/MENUD.PRG/234.c:1960; was
// _getWeaponsubItemCount)
std::int32_t CountContainerWeaponGems(ItemHandle item, ContainerWorld& source) {
  const auto* weapon = source.Inventory().Weapon(item);
  if (weapon == nullptr) source.Refuse("invalid container weapon handle");
  return static_cast<std::int32_t>(std::ranges::count_if(
      weapon->gems, [](const auto& gem) { return gem.has_value(); }));
}

// decomp: getShieldsubItemCount (src/MENU/MENUD.PRG/234.c:1972; was
// _getShieldsubItemCount)
std::int32_t CountContainerShieldGems(ItemHandle item, ContainerWorld& source) {
  const auto* shield = source.Inventory().Shield(item);
  if (shield == nullptr) source.Refuse("invalid container shield handle");
  return static_cast<std::int32_t>(std::ranges::count_if(
      shield->gems, [](const auto& gem) { return gem.has_value(); }));
}
}  // namespace VS::Items
