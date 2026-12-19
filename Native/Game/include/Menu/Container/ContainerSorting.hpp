#pragma once

#include <cstdint>
#include <span>
#include <string_view>

#include "Items/ContainerIndexing.hpp"
#include "Menu/Framework/SortingKeys.hpp"

namespace VS::Menu::container {
using SortingWorld = Framework::ItemSortingWorld;

void SortWeapons(SortingWorld& world, std::int32_t stat);
void SortShields(SortingWorld& world, std::int32_t stat);
void SortMisc(SortingWorld& world, std::int32_t stat);
[[nodiscard]] bool HasEquipmentProjection(std::int32_t category);
// Unsupported categories are a no-op, including an absent source. The
// source and output are distinct typed objects; raw byte overlaps are not
// this API's ownership contract.
void CopyEquipmentStats(Items::EquipmentPart& target, Items::ItemHandle source,
                        SortingWorld& world);
void SortEquipment(SortingWorld& world, std::int32_t category,
                   std::int32_t stat);
}  // namespace VS::Menu::container
