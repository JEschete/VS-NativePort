#pragma once
// Hand-maintained (tools/port/owned.csv).
// The equipment details the menus, the container binding and the tests share:
// the session's details, the item tables the menus show and the status view
// tables. EquipmentDetailsLive.cpp defines them.

#include "Items/ItemRecords.hpp"
#include "Menu/Framework/EquipmentDetails.hpp"

namespace VS::Menu::Framework {
// The session's equipment details: the shown item's stats, primary stats,
// range and risk, comparison panel, subtype and item, and the detail screen's
// stat page and selection. They replace the MAINMENU.PRG variables
// vs_mainMenu_equipmentStats, vs_mainMenu_strIntAgi, rangeRiskData,
// D_80102488/90/98, vs_mainMenu_equipmentSubtype,
// vs_mainMenu_currentStatusViewItem, vs_mainMenu_enabledStatPages,
// vs_mainMenu_itemStatPage and vs_mainMenu_selectedStatusViewElement, and
// last, like them, for the session.
[[nodiscard]] EquipmentDetailsState& SessionEquipmentDetails();
// decomp: vs_mainMenu_weapons .. vs_mainMenu_armor (MENU/MAINMENU.PRG
// src/MENU/MAINMENU.PRG/C48.c:47): the item tables the menus show, Ashley's
// inventory's or the open container's.
// The original pointed six variables at one owner's tables; this records the
// owner. MAINMENU.PRG shows the inventory when it starts and the container
// menu shows its container; nothing is shown before either.
class ShownItems {
 public:
  void Show(VS::Items::InventoryContents& inventory) noexcept {
    inventory_ = &inventory;
    container_ = nullptr;
  }
  void Show(VS::Items::ContainerData& container) noexcept {
    inventory_ = nullptr;
    container_ = &container;
  }
  [[nodiscard]] bool Shows(
      const VS::Items::InventoryContents& inventory) const noexcept {
    return inventory_ == &inventory;
  }
  [[nodiscard]] bool Shows(
      const VS::Items::ContainerData& container) const noexcept {
    return container_ == &container;
  }

 private:
  const VS::Items::InventoryContents* inventory_ = nullptr;
  const VS::Items::ContainerData* container_ = nullptr;
};
// The session's shown item tables; they last, like the original variables,
// for the session.
[[nodiscard]] ShownItems& SessionShownItems();
// decomp: vs_mainMenu_statusViewCursorPositions (MENU/MAINMENU.PRG
// src/MENU/MAINMENU.PRG/2D10.c:832): vs_getXY words.
// MAINMENU.PRG program state (Framework/Program.hpp), which its reload
// restores to the module image values; the game only reads it.
[[nodiscard]] StatusViewCursorPositions& StatusViewCursorTable();
// decomp: vs_mainMenu_statusViewNavigationMap (MENU/MAINMENU.PRG
// src/MENU/MAINMENU.PRG/2D10.c:825): the element up, down, left and right of
// each element.
// MAINMENU.PRG program state, like the cursor positions.
[[nodiscard]] StatusViewNavigation& StatusViewNavigationTable();
}  // namespace VS::Menu::Framework
