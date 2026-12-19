#pragma once

#include "Items/ItemHandle.hpp"

namespace VS::Items {
[[nodiscard]] int CountLiveContainerWeaponGems(ItemHandle weapon);
[[nodiscard]] int CountLiveContainerShieldGems(ItemHandle shield);
}  // namespace VS::Items
