#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>

namespace VS::Menu {
// Size of a borrowed module payload accepted for teardown only.
inline constexpr std::size_t kSceneNotificationBytes = 112;

struct SceneNotificationState {
  std::span<std::uint8_t> buffer;
  std::uint8_t timer = 0;
  std::uint8_t timed = 0;
  bool native = false;
};

enum class SceneNotificationResult {
  kShown,
  kAlreadyActive,
  kInvalidText,
  kAllocationFailed,
  kFormattingFailed,
};

class SceneNotificationHost {
 public:
  virtual ~SceneNotificationHost() = default;
  [[nodiscard]] virtual std::expected<void, SceneNotificationResult> Prepare(
      std::int32_t kind, std::int32_t subject) = 0;
  [[nodiscard]] virtual bool OpenNotice() = 0;
  [[nodiscard]] virtual bool BoxDone() const = 0;
  virtual std::int32_t PollText() = 0;
  virtual void DismissBox() = 0;
  virtual void Release(std::span<std::uint8_t> buffer) = 0;
};

[[nodiscard]] SceneNotificationResult ShowSceneNotification(
    SceneNotificationState& state, SceneNotificationHost& host,
    std::int32_t kind, std::int32_t subject, std::int32_t timed);
[[nodiscard]] std::int32_t IsSceneNotificationPending(
    SceneNotificationState& state, SceneNotificationHost& host,
    std::int32_t tick_speed);
void ReleaseSceneNotification(SceneNotificationState& state,
                              SceneNotificationHost& host);
}  // namespace VS::Menu
