#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>

#include "Menu/Framework/Screen.hpp"
#include "Menu/Rename.hpp"

// Binds the weapon naming screen (Rename.hpp) to a typed framework context,
// the frame's ordering tables, vs_main_inventory, item names and string text.
namespace VS::Menu::Rename {
void RequestLiveRename(Request request);
// MENU8.PRG vs_menu8_execRename (21A0.c:820) through an owned screen.
int RunLiveScreen(Framework::Context& ctx,
                  Framework::OwnedScreen<Screen>& screen, int state_index);
// MENU8.PRG _renderRenameMenu (21A0.c:133).
void DrawLiveFrame(State& state, int x_offset);
// MENU8.PRG _highlightSelection (21A0.c:318).
void DrawLiveSelectionBox(State& state, const Box& box);
}  // namespace VS::Menu::Rename
