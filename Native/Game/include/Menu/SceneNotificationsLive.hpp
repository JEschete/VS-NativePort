#pragma once

#include <cstdint>

namespace VS::Menu {
// Lock messages own catalog layouts; action notices still own heap text.
void ShowLiveSceneNotification(std::int32_t kind, std::int32_t subject,
                               std::int32_t timed);
std::int32_t IsLiveSceneNotificationPending();
void ReleaseLiveSceneNotification();
// Drain before aliases or heap identity are discarded. Invalid ownership
// is diagnosed and leaves the owner intact so the boundary can refuse.
[[nodiscard]] bool CleanupLiveSceneNotificationOwnedState();
[[nodiscard]] std::uint64_t RefusedLiveSceneNotificationCount();
}  // namespace VS::Menu
