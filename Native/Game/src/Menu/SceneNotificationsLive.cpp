#include "Menu/SceneNotificationsLive.hpp"

#include <bit>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <utility>

#include "Battle/TextBoxes.hpp"
#include "Content/BattleNotices.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Menu/SceneNotifications.hpp"
#include "Menu/TextBox.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "State/Timers.hpp"

namespace VS::Menu {
namespace {
constexpr int kNotificationBox = 7;
constexpr std::int32_t kActionMessage = 11;
constexpr std::int32_t kSpellMastered = 12;
std::uint64_t refusedNotifications = 0;

void Refuse(const char* reason) {
  ++refusedNotifications;
  if (std::has_single_bit(refusedNotifications)) {
    VS::Core::Warnf("menu",
                    "Scene notification refused: %s (count=%" PRIu64 ")",
                    reason, refusedNotifications);
  }
}

void Publish(const SceneNotificationState& state) {
  sceneNotificationBuffer = reinterpret_cast<int*>(state.buffer.data());
  sceneNotificationTimer = state.timer;
  sceneNotificationTimed = state.timed;
}

bool Load(SceneNotificationState& state) {
  state.native = LiveSceneNotice() != nullptr;
  state.timer = sceneNotificationTimer;
  state.timed = sceneNotificationTimed;
  if (sceneNotificationBuffer == nullptr) return true;
  const auto capacity =
      Core::Memory::LivePayloadCapacity(sceneNotificationBuffer);
  if (!capacity || *capacity < kSceneNotificationBytes) {
    Refuse("the active buffer is not a complete game-heap allocation");
    return false;
  }
  state.buffer = {reinterpret_cast<std::uint8_t*>(sceneNotificationBuffer),
                  kSceneNotificationBytes};
  return true;
}

std::expected<Battle::NoticePages, std::string> PreparePages(
    std::int32_t kind, std::int32_t subject) {
  if (kind == kActionMessage || kind == kSpellMastered) {
    return Battle::LiveActionNotice(subject, kind == kSpellMastered);
  }
  if (kind < 0 ||
      static_cast<std::size_t>(kind) >= Content::kBattleNotices.size()) {
    return std::unexpected("unknown scene notice");
  }
  const auto role =
      Content::kBattleNotices.at(static_cast<std::size_t>(kind)).role;
  return Battle::LiveBattleNotice(role, subject);
}

class LiveHost final : public SceneNotificationHost {
 public:
  explicit LiveHost(SceneNotificationState& state) : state_(state) {}
  std::expected<void, SceneNotificationResult> Prepare(
      std::int32_t kind, std::int32_t subject) override {
    auto pages = PreparePages(kind, subject);
    if (!pages) {
      Core::Warnf("menu", "Battle notice: %s", pages.error().c_str());
      return std::unexpected(SceneNotificationResult::kInvalidText);
    }
    pages_ = std::move(*pages);
    hide_header_ = kind == kActionMessage;
    return {};
  }
  bool OpenNotice() override {
    if (!pages_) return false;
    Publish(state_);
    StartLiveNotice(std::move(*pages_), false);
    if (hide_header_) {
      auto box = ReadLiveTextBox(kNotificationBox);
      box.flags.frame_shape = 0;
      WriteLiveTextBox(kNotificationBox, box);
    }
    return true;
  }
  bool BoxDone() const override {
    return ReadLiveTextBox(kNotificationBox).flags.done;
  }
  std::int32_t PollText() override {
    Publish(state_);
    return SetLiveTextBoxText(kNotificationBox, nullptr);
  }
  void DismissBox() override {
    Publish(state_);
    DismissLiveTextBox(kNotificationBox);
  }
  void Release(std::span<std::uint8_t> buffer) override {
    auto box = ReadLiveTextBox(kNotificationBox);
    const auto borrowed = Core::Memory::LivePayloadContaining(box.text);
    if (borrowed &&
        borrowed->data() == reinterpret_cast<const std::byte*>(buffer.data())) {
      // Kind4 draws only its backdrop while closing; it no longer reads text.
      box.text = nullptr;
      WriteLiveTextBox(kNotificationBox, box);
    }
    Core::Memory::FreeLiveFromHighEnd(buffer.data());
  }

 private:
  SceneNotificationState& state_;
  std::optional<Battle::NoticePages> pages_;
  bool hide_header_ = false;
};

const char* RefusalReason(SceneNotificationResult result) {
  switch (result) {
    case SceneNotificationResult::kAlreadyActive:
      return "another notification still owns the box";
    case SceneNotificationResult::kInvalidText:
      return "invalid source, subject or message layout";
    case SceneNotificationResult::kAllocationFailed:
      return "the game heap could not supply the notification payload";
    case SceneNotificationResult::kFormattingFailed:
      return "formatting changed after preflight";
    case SceneNotificationResult::kShown:
      return "unexpected shown-result refusal";
  }
  return "unknown notification result";
}
}  // namespace

// decomp: F01379 displaySceneMessage (src/BATTLE/BATTLE.PRG/5BF94.c:3337; was
// vs_battle_displaySceneMessage).
void ShowLiveSceneNotification(std::int32_t kind, std::int32_t subject,
                               std::int32_t timed) {
  SceneNotificationState state;
  if (!Load(state)) return;
  LiveHost host(state);
  const auto result = ShowSceneNotification(state, host, kind, subject, timed);
  Publish(state);
  if (result != SceneNotificationResult::kShown) Refuse(RefusalReason(result));
}

// decomp: F01380 func_800CB45C (src/BATTLE/BATTLE.PRG/5BF94.c:3368).
std::int32_t IsLiveSceneNotificationPending() {
  SceneNotificationState state;
  if (!Load(state)) return 1;
  LiveHost host(state);
  const auto result =
      IsSceneNotificationPending(state, host, VS::State::tickSpeed);
  Publish(state);
  return result;
}

bool CleanupLiveSceneNotificationOwnedState() {
  SceneNotificationState state;
  if (!Load(state)) return false;
  LiveHost host(state);
  ReleaseSceneNotification(state, host);
  Publish(state);
  return true;
}

// decomp: F01381 func_800CB50C (src/BATTLE/BATTLE.PRG/5BF94.c:3395).
void ReleaseLiveSceneNotification() {
  static_cast<void>(CleanupLiveSceneNotificationOwnedState());
}

std::uint64_t RefusedLiveSceneNotificationCount() {
  return refusedNotifications;
}
}  // namespace VS::Menu
