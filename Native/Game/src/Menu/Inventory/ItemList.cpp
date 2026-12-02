// The MAINMENU.PRG item list statics.
#include "Menu/Inventory/ItemList.hpp"

#include <array>
#include <cstdint>

#include "Items/InventoryLive.hpp"
#include "Menu/Framework/Program.hpp"

namespace VS::Menu::Inventory {
namespace {
constexpr CategoryOrderTable InitialCategoryOrders() noexcept {
  auto& order = Items::inventoryIndices;
  return {order.weapons.data(), order.blades.data(), order.grips.data(),
          order.shields.data(), order.armor.data(),  order.gems.data(),
          order.misc.data()};
}

struct ItemListState {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMainMenu};
  // decomp: vs_mainMenu_freezeTabArrows
  // (vs_mainMenu_freezeTabArrows@MENU/MAINMENU.PRG)
  std::uint8_t freeze_tab_arrows = 0;
  // decomp: vs_mainMenu_inventoryIndices
  // (vs_mainMenu_inventoryIndices@MENU/MAINMENU.PRG)
  CategoryOrderTable category_orders = InitialCategoryOrders();
};
}  // namespace

std::uint8_t& FreezeTabArrows() {
  return Framework::ProgramState<ItemListState>().freeze_tab_arrows;
}

CategoryOrderTable& CategoryOrders() {
  return Framework::ProgramState<ItemListState>().category_orders;
}
}  // namespace VS::Menu::Inventory
