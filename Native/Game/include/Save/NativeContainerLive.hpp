#pragma once
// Hand-maintained (tools/port/owned.csv).

namespace VS::Game::Save {
struct FileMenuLiveResources;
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

}  // namespace VS::Menu::Files
