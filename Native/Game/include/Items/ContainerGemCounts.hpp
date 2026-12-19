#pragma once

#include <cstdint>

#include "Items/ContainerIndexing.hpp"

namespace VS::Items {
[[nodiscard]] std::int32_t CountContainerWeaponGems(ItemHandle weapon,
                                                    ContainerWorld& source);
[[nodiscard]] std::int32_t CountContainerShieldGems(ItemHandle shield,
                                                    ContainerWorld& source);
}  // namespace VS::Items
