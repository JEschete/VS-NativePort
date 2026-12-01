#pragma once
// Hand-maintained (tools/port/owned.csv).

#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/Screen.hpp"
#include "Menu/Options.hpp"

// Binds the options screen (Options.hpp) to the menu framework,
// vs_main_settings, the state flags, the sound output and the vibration, in
// the shape the framework's submenu dispatch calls.
namespace VS::Menu::Options {
// MENU8.PRG vs_menu8_exec (88.c:551) through one framework-owned screen.
int RunLiveScreen(Framework::Context& ctx,
                  Framework::OwnedScreen<Screen>& screen, int state_index);
}  // namespace VS::Menu::Options
