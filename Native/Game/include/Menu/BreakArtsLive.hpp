#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>

#include "Menu/BreakArts.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/Screen.hpp"

namespace VS::Menu::break_arts {
// decomp: _strings (_strings@src/MENU/MENU1.PRG/30.c): MENU1.PRG's string
// table, halfword offsets then the encoded strings; ModuleData.cpp loads it
// from the module image.
extern std::uint16_t strings[kMenuStringHalfwords];

// Runs one frame of the framework-owned Break Arts screen from its state
// byte: kInit enters a fresh screen, kArtsInitWithTitle resumes a screen
// suspended for its art, and any other byte must name the running screen's
// step (a mismatch closes the menu). Returns the RunSubmenu result.
int RunScreen(Framework::Context& ctx, Framework::OwnedScreen<Screen>& screen,
              int state_index);
}  // namespace VS::Menu::break_arts
