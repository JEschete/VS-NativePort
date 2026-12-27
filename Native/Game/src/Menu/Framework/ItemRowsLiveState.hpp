#pragma once
// Hand-maintained (tools/port/owned.csv).
#include <array>
#include <cstdint>

namespace VS::Menu::Framework {
// decomp: vs_mainMenu_itemHelp (MENU/MAINMENU.PRG
// src/MENU/MAINMENU.PRG/58EC.c:54): ITEMHELP.BIN in the loaded block, or stale
// after the block is freed.
// decomp: vs_mainMenu_itemNames (MENU/MAINMENU.PRG
// src/MENU/MAINMENU.PRG/2D10.h:235): the loaded block (ITEMNAME.BIN first), or
// null when no block is loaded.
// Item catalogs are now held by the MAINMENU program state.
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
