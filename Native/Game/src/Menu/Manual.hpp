#pragma once
// MENUE.PRG's manual statics and tables (src/MENU/MENUE.PRG/494.c). The
// manual screen, topic, page and illustration bindings (Manual*Live.cpp)
// share them as the original's functions did; ModuleData.cpp fills the menu
// text table from the module image.
#include <cstddef>
#include <cstdint>

#include "Legacy/Psx.hpp"
#include "Menu/ManualScreen.hpp"
#include "Menu/ManualTopics.hpp"

namespace VS::Menu::manual {
// menuTextTable's halfwords: the offsets, then the topic strings.
inline constexpr std::size_t kMenuTextTableWords = 516;

// decomp: menuTextTable (src/MENU/MENUE.PRG/494.c:142)
extern std::uint16_t menuTextTable[kMenuTextTableWords];
// decomp: topMenu_state (src/MENU/MENUE.PRG/494.c:213)
extern std::int32_t topMenuState;
// decomp: menuSelectedRow (src/MENU/MENUE.PRG/494.c:214)
extern std::int32_t menuSelectedRow;
// decomp: showMenuState (src/MENU/MENUE.PRG/494.c:217)
extern std::int32_t showMenuState;
// decomp: scrollPosition (src/MENU/MENUE.PRG/494.c:218)
extern std::int32_t scrollPosition;
// decomp: totalLineCount (src/MENU/MENUE.PRG/494.c:219)
extern std::int32_t totalLineCount;
// decomp: pageArrowAnimState (src/MENU/MENUE.PRG/494.c:220)
extern std::int32_t pageArrowAnimState;
// decomp: helpPageLoadCounter (src/MENU/MENUE.PRG/494.c:221)
extern std::int32_t helpPageLoadCounter;
}  // namespace VS::Menu::manual
