#pragma once

#include <cstdint>

#include "Menu/Results/GameClearLifecycle.hpp"
#include "Menu/Results/ResultsScreenLive.hpp"

namespace VS::Menu::Results {
// The game-clear screen runs on the framework's owned results screen: its
// record and its RANK.DIS load owner.
int LiveInitializeGameClearFor(ResultsScreen& screen);
int LiveUpdateGameClearFor(ResultsScreen& screen);

void LiveQueueResultsMusic();
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): original ABI order.
void LiveDrawBonusReelWith(int x, int y, int timer, int screen_state,
                           const BonusReelView& reel);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): original ABI order.
void LiveDrawBonusReelTexture(int x, int y, int texture_index);
void LiveApplyHealingScoreBonus();

// Call on interrupted screen exit and before cold heap/disc resets. Cancels
// only this screen's writes, releases its matching request and heap payload,
// and retires only its page loan. Failure retains ownership for retry.
[[nodiscard]] bool CleanupLiveGameClearOwnedState(
    ResultsLiveResources& resources);

struct LiveGameClearStatus {
  std::int32_t state_timer = 0;
  bool request_bound = false;
  bool buffer_bound = false;
  bool owns_request = false;
  bool owns_buffer = false;
  bool owns_pages = false;
};
[[nodiscard]] LiveGameClearStatus InspectLiveGameClear(
    const ResultsScreen& screen);
}  // namespace VS::Menu::Results
