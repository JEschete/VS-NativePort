#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "Items/InventoryModel.hpp"
#include "Menu/Framework/SortingKeys.hpp"

namespace VS::Menu::Inventory {
using SortingWorld = Framework::ItemSortingWorld;

void SortWeapons(SortingWorld& world, std::int32_t stat);
void SortShields(SortingWorld& world, std::int32_t stat);
void SortMisc(SortingWorld& world, std::int32_t stat);
[[nodiscard]] bool HasEquipmentProjection(std::int32_t category);
// Actual callers supply a separate stack output. Unsupported categories
// leave it untouched and do not read inventory or validate the index.
void CopyEquipmentStats(Items::EquipmentPart& target, std::int32_t category,
                        std::int32_t index, SortingWorld& world);
void SortEquipment(SortingWorld& world, std::int32_t category,
                   std::int32_t stat);
}  // namespace VS::Menu::Inventory
