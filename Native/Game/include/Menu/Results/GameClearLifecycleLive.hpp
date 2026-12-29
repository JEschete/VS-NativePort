#pragma once

#include <cstdint>

#include "Menu/Results/GameClearLifecycle.hpp"
#include "Menu/Results/ResultsScreenLive.hpp"

namespace VS::Menu::Results {
// The game-clear screen runs on the framework's owned results screen: its
// record and its RANK.DIS image owner.
int LiveInitializeGameClearFor(ResultsScreen& screen);
int LiveUpdateGameClearFor(ResultsScreen& screen);

void LiveQueueResultsMusic();
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): original ABI order.
void LiveDrawBonusReelWith(int x, int y, int timer, int screen_state,
                           const BonusReelView& reel);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): original ABI order.
void LiveDrawBonusReelTexture(int x, int y, int texture_index);
void LiveApplyHealingScoreBonus();

// Release staged and bound images on interruption or reset.
[[nodiscard]] bool CleanupLiveGameClearOwnedState(
    ResultsLiveResources& resources);

struct LiveGameClearStatus {
  std::int32_t state_timer = 0;
  bool loading = false;
  bool owns_images = false;
  bool owns_artwork = false;
};
[[nodiscard]] LiveGameClearStatus InspectLiveGameClear(
    const ResultsScreen& screen);
}  // namespace VS::Menu::Results
