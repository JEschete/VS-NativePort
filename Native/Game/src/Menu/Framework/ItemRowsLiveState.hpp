#pragma once
// Hand-maintained (tools/port/owned.csv).
// The item row texts in the shapes the copied menus, the battle flow and the
// diagnostics read: ITEMNAME.BIN and ITEMHELP.BIN as one loaded
// block, and the blade categories' hand texts. ItemRowsLive.cpp defines them
// and hands them to the typed item rows (ItemRows.hpp).

#include <array>
#include <cstdint>

#include "Legacy/Psx.hpp"
#include "Menu/Framework/ItemRows.hpp"

namespace VS::Menu::Framework {
// decomp: vs_mainMenu_itemHelp (MENU/MAINMENU.PRG
// src/MENU/MAINMENU.PRG/58EC.c:54): ITEMHELP.BIN in the loaded block, or stale
// after the block is freed.
extern std::uint16_t* itemHelp;
// decomp: vs_mainMenu_itemNames (MENU/MAINMENU.PRG
// src/MENU/MAINMENU.PRG/2D10.h:235): the loaded block (ITEMNAME.BIN first), or
// null when no block is loaded.
using ItemNameRows = char (*)[kItemNameRowBytes];
// MAINMENU.PRG program state (Framework/Program.hpp): its reload drops the
// pointer without freeing the block.
[[nodiscard]] ItemNameRows& ItemNames();
// decomp: vs_mainMenu_menu12Text (MENU/MAINMENU.PRG
// src/MENU/MAINMENU.PRG/58EC.c:48): MENU12.BIN in the loaded block.
// Setup is independent of the item text block.
// decomp: vs_mainMenu_weaponHands (MENU/MAINMENU.PRG
// src/MENU/MAINMENU.PRG/2D10.c:131): per blade category, 0 for one-handed and 1
// for two-handed.
inline constexpr int kWeaponHandCategories = 10;
using WeaponHandTable = std::array<std::uint8_t, kWeaponHandCategories>;
// MAINMENU.PRG program state, which its reload restores to the module image
// values.
[[nodiscard]] WeaponHandTable& BladeCategoryHands();
}  // namespace VS::Menu::Framework
