// MENUE.PRG's manual statics and tables.
#include "Menu/Manual.hpp"

#include <cstdint>

#include "Legacy/Psx.hpp"

namespace VS::Menu::manual {
// decomp: menuTextTable (src/MENU/MENUE.PRG/494.c:142); contents: the module
// image (ModuleData.cpp).
std::uint16_t menuTextTable[kMenuTextTableWords];
// decomp: topMenu_state (src/MENU/MENUE.PRG/494.c:213)
std::int32_t topMenuState;
// decomp: menuSelectedRow (src/MENU/MENUE.PRG/494.c:214)
std::int32_t menuSelectedRow;
// decomp: showMenuState (src/MENU/MENUE.PRG/494.c:217)
std::int32_t showMenuState;
// decomp: scrollPosition (src/MENU/MENUE.PRG/494.c:218)
std::int32_t scrollPosition;
// decomp: totalLineCount (src/MENU/MENUE.PRG/494.c:219)
std::int32_t totalLineCount;
// decomp: pageArrowAnimState (src/MENU/MENUE.PRG/494.c:220)
std::int32_t pageArrowAnimState;
// decomp: helpPageLoadCounter (src/MENU/MENUE.PRG/494.c:221)
std::int32_t helpPageLoadCounter;
}  // namespace VS::Menu::manual
