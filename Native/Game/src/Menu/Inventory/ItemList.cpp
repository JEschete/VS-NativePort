// The MAINMENU.PRG item list statics.
#include "Menu/Inventory/ItemList.hpp"

#include <array>
#include <cstdint>
#include <stdexcept>
#include <vector>

#include "Core/Diagnostics.hpp"
#include "Items/Inventory.hpp"
#include "Items/InventoryLive.hpp"
#include "Menu/Framework/Program.hpp"

namespace VS::Menu::Inventory {
namespace {
struct ItemListState {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMainMenu};
  // decomp: vs_mainMenu_freezeTabArrows
  // (vs_mainMenu_freezeTabArrows@MENU/MAINMENU.PRG)
  std::uint8_t freeze_tab_arrows = 0;
};
}  // namespace

std::uint8_t& FreezeTabArrows() {
  return Framework::ProgramState<ItemListState>().freeze_tab_arrows;
}

// decomp: vs_mainMenu_inventoryIndices
// (vs_mainMenu_inventoryIndices@MENU/MAINMENU.PRG)
std::vector<std::uint16_t> CategoryOrder(Items::ItemCategory category) {
  return Items::Inventory::DisplayOrder(Items::LiveInventory(), category);
}

void SetCategoryOrder(Items::ItemCategory category,
                      std::span<const std::uint16_t> order) {
  const auto stored = Items::Inventory::SetDisplayOrder(Items::LiveInventory(),
                                                        category, order);
  if (!stored) {
    Core::Errorf("menu.inventory", "set item order: %s",
                 stored.error().c_str());
    throw std::logic_error(stored.error());
  }
}
}  // namespace VS::Menu::Inventory
