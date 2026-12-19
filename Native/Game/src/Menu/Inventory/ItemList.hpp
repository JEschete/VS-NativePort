#pragma once
// The MAINMENU.PRG item list state (src/MENU/MAINMENU.PRG): MAINMENU.PRG
// program state, which its reload restarts (Framework/Program.hpp).
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "Items/ItemRecords.hpp"

namespace VS::Menu::Inventory {
// One display order per listed item category, weapons through misc items.
inline constexpr std::size_t kListedCategories = Items::kItemCategoryCount - 1;

// decomp: vs_mainMenu_freezeTabArrows
// (vs_mainMenu_freezeTabArrows@MENU/MAINMENU.PRG): nonzero while the item
// screens hold the tab navigation arrows still.
[[nodiscard]] std::uint8_t& FreezeTabArrows();
// decomp: vs_mainMenu_inventoryIndices
// (vs_mainMenu_inventoryIndices@MENU/MAINMENU.PRG): the display order each
// listed category reads.
[[nodiscard]] std::vector<std::uint16_t> CategoryOrder(
    Items::ItemCategory category);
void SetCategoryOrder(Items::ItemCategory category,
                      std::span<const std::uint16_t> order);
}  // namespace VS::Menu::Inventory
