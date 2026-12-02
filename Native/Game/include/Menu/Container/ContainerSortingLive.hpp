#pragma once
#include "Items/ItemRecords.hpp"

namespace VS::Menu::Framework {
struct Context;
}  // namespace VS::Menu::Framework

namespace VS::Menu::container {
void SortLiveWeapons(int stat);
void SortLiveShields(int stat);
void SortLiveMisc(int stat);
void CopyLiveEquipmentStats(VS::Items::EquipmentPart* target, int category,
                            int index);
void SortLiveEquipment(int category, int stat);
// The sort for a category's list on a screen's framework context.
void SortOwnedCategory(Framework::Context& framework,
                       Items::ItemCategory category, int stat);
}  // namespace VS::Menu::container
