#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>

namespace VS::Game::Save {
struct FileMenuLiveResources;
}

namespace VS::Menu::Framework {
struct Context;
}

namespace VS::Menu::Files {
struct State;

// Runs the container save submenu over the live menu framework, inventory and
// native save picker. The state is the framework's submenu byte; returns 1
// once the submenu has finished and reset it.
int UpdateLiveContainerSave(char& state);
int UpdateLiveContainerSave(
    char& state, State& file_state,
    VS::Game::Save::FileMenuLiveResources& file_menu_resources);
// The same over a screen's framework context: the rows, labels, background
// and menu control act on its State, and the save picker runs in a
// LiveCallOut.
int UpdateLiveContainerSave(
    Framework::Context& framework, std::uint8_t& step, State& file_state,
    VS::Game::Save::FileMenuLiveResources& file_menu_resources);

}  // namespace VS::Menu::Files
