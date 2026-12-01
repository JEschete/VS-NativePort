#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>

#include "Menu/Framework/Screen.hpp"
#include "Menu/Rename.hpp"

// Binds the weapon naming screen (Rename.hpp) to the menu framework, the
// frame's ordering tables, the pad, vs_main_inventory, the item names and the
// battle string context, in the shape the framework's submenu dispatch calls.
namespace VS::Menu::Rename {
// MENU8.PRG vs_menu8_execRename (21A0.c:820) through an owned screen.
int RunLiveScreen(Framework::OwnedScreen<Screen>& screen,
                  std::uint8_t& entry_step);
// MENU8.PRG _renderRenameMenu (21A0.c:133).
void DrawLiveFrame(State& state, int x_offset);
// MENU8.PRG _highlightSelection (21A0.c:318).
void DrawLiveSelectionBox(State& state, const Box& box);
}  // namespace VS::Menu::Rename
