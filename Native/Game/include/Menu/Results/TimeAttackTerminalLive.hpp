#pragma once

#include <cstdint>

#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/Screen.hpp"
#include "Menu/Results/ResultsScreenLive.hpp"
#include "Menu/Results/TimeAttackTerminal.hpp"

namespace VS::Menu::Results {
// The time-attack screens and the MENUF presentation dispatch, run on the
// framework's owned results screen: its record and its load owners. The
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

// Cancels this screen's writes and releases matching request, buffer and
// texture-page owners. Retains unreleased owners on refusal. Also stops
// countdown controls it enabled; Render still owns deferred effect-packet
// retirement. Boot::ResetLiveSessionHeap abandons the stopped frame producer's
// bindings and frees those packets before replacing the heap. Call before any
// heap/queue/page/effect identity reuse.
[[nodiscard]] bool CleanupLiveTimeAttackOwnedState(
    ResultsLiveResources& resources);

struct LiveTimeAttackLoadStatus {
  bool request_bound = false;
  bool buffer_bound = false;
  bool owns_request = false;
  bool owns_buffer = false;
  bool owns_pages = false;
};
[[nodiscard]] LiveTimeAttackLoadStatus InspectLiveTimeAttackLoad(
    const ResultsLiveResources& resources, TimeAttackAsset asset);
[[nodiscard]] bool LiveTimeAttackOwnsCountdownControls(
    const ResultsLiveResources& resources);
}  // namespace VS::Menu::Results
