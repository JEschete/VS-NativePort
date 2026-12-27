#include "Menu/SceneNotifications.hpp"

#include "Core/Math/ScalarMath.hpp"

namespace VS::Menu {
namespace {
constexpr std::uint8_t kInitialTimer = 120;
constexpr std::uint8_t kTimerStopThreshold = 4;

void StartTimer(SceneNotificationState& state, std::int32_t timed) {
  state.timed = static_cast<std::uint8_t>(timed);
  if (state.timed != 0) state.timer = kInitialTimer;
}
}  // namespace

// decomp: F01379 displaySceneMessage
// (src/BATTLE/BATTLE.PRG/5BF94.c:3337; was vs_battle_displaySceneMessage,
// 800CB2B8-800CB45C).
SceneNotificationResult ShowSceneNotification(SceneNotificationState& state,
                                              SceneNotificationHost& host,
                                              std::int32_t kind,
                                              std::int32_t subject,
                                              std::int32_t timed) {
  if (state.native || !state.buffer.empty()) {
    return SceneNotificationResult::kAlreadyActive;
  }
  const auto prepared = host.Prepare(kind, subject);
  if (!prepared) return prepared.error();
  state.native = state.buffer.empty();
  StartTimer(state, timed);
  if (!host.OpenNotice()) {
    ReleaseSceneNotification(state, host);
    return SceneNotificationResult::kFormattingFailed;
  }
  return SceneNotificationResult::kShown;
}

// decomp: F01380 func_800CB45C (src/BATTLE/BATTLE.PRG/5BF94.c:3368).
std::int32_t IsSceneNotificationPending(SceneNotificationState& state,
                                        SceneNotificationHost& host,
                                        std::int32_t tick_speed) {
  if (!state.native && state.buffer.empty()) return 0;
  if (!host.BoxDone()) return 1;
  if (state.timed != 0) {
    state.timer = state.timer < kTimerStopThreshold
                      ? 0
                      : static_cast<std::uint8_t>(
                            static_cast<std::uint32_t>(state.timer) -
                            static_cast<std::uint32_t>(tick_speed));
    if (state.timer == 0) return 0;
  }
  return Core::Math::WrappingSubtract(0, host.PollText());
}

// decomp: F01381 func_800CB50C (src/BATTLE/BATTLE.PRG/5BF94.c:3395).
void ReleaseSceneNotification(SceneNotificationState& state,
                              SceneNotificationHost& host) {
  if (!state.native && state.buffer.empty()) return;
  host.DismissBox();
  if (!state.buffer.empty()) host.Release(state.buffer);
  state.native = false;
  state.buffer = {};
}
}  // namespace VS::Menu
