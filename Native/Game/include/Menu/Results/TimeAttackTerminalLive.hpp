#pragma once

#include <cstdint>

#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/Screen.hpp"
#include "Menu/Results/ResultsScreenLive.hpp"
#include "Menu/Results/TimeAttackTerminal.hpp"

namespace VS::Menu::Results {
// The time-attack screens and the MENUF presentation dispatch, run on the
// framework's owned results screen: its record and its image owners. The
// selector is the resident menu_f_submenu.
int LiveInitializeTimeAttackResultsFor(ResultsScreen& screen);
int LiveInitializeTimeAttackStartFor(ResultsScreen& screen);
int LiveUpdateTimeAttackResultsFor(ResultsScreen& screen);
int LiveUpdateTimeAttackStartFor(ResultsScreen& screen);
int LiveInitializeResultsScreenFor(ResultsScreen& screen);
int LiveUpdateResultsPresentationFor(ResultsScreen& screen);
// vs_menuF_exec's frame: 1 when the screen finished and zeroed `phase`.
int UpdateLiveOwnedResultsScreen(std::uint8_t& phase, ResultsScreen& screen);
// Runs one frame of the framework-owned results screen from its state byte,
// entering the screen on its first frame. The screen keeps its record after
// it returns; only a MENUF reload or a teardown destroys it. Returns the
// RunSubmenu result.
int RunLiveResultsScreen(Framework::Context& ctx,
                         Framework::OwnedScreen<ResultsScreen>& screen,
                         int state_index);

// Releases staged and bound artwork and stops owned countdown controls.
// Render owns the deferred framebuffer workspace until frame abandonment.
[[nodiscard]] bool CleanupLiveTimeAttackOwnedState(
    ResultsLiveResources& resources);

struct LiveTimeAttackLoadStatus {
  bool loading = false;
  bool owns_images = false;
  bool owns_artwork = false;
};
[[nodiscard]] LiveTimeAttackLoadStatus InspectLiveTimeAttackLoad(
    const ResultsLiveResources& resources, TimeAttackAsset asset);
[[nodiscard]] bool LiveTimeAttackOwnsCountdownControls(
    const ResultsLiveResources& resources);
}  // namespace VS::Menu::Results
