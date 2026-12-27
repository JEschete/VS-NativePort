#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

#include "Menu/SceneNotifications.hpp"
#include "Render/EncodedText.hpp"

namespace VS::tests::notifications {
enum class Call {
  kAllocate,
  kInit,
  kBind,
  kShape,
  kFormat,
  kSet,
  kPoll,
  kDismiss,
  kFree
};

struct World final : Menu::SceneNotificationHost {
  Menu::SceneNotificationState state;
  std::array<std::uint8_t, Menu::kSceneNotificationBytes> storage{};
  std::array<std::uint8_t, 3> action_name{7, 8, Render::kTextTerminator};
  std::array<std::uint8_t, 4> action_message{0x25, Render::kTextPrintString, 0,
                                             Render::kTextTerminator};
  std::array<std::uint8_t, 4> spell_message{0x33, Render::kTextPrintString, 0,
                                            Render::kTextTerminator};
  std::optional<std::span<const std::uint8_t>> action_name_override;
  std::vector<Call> calls;
  Render::EncodedTextArguments arguments;
  std::size_t allocation_bytes = storage.size();
  std::uint8_t observed_timer = 0;
  std::uint8_t observed_timed = 0;
  const std::uint8_t* observed_buffer = nullptr;
  const std::uint8_t* released_buffer = nullptr;
  const std::uint8_t* shown_buffer = nullptr;
  bool format_allowed = true;
  bool format_succeeds = true;
  bool done = false;
  std::int32_t poll_result = 1;

  World() { storage.fill(0xA5); }
  // Keep byte-level controls for the old host at the test boundary only.
  static constexpr std::array<std::uint8_t, 4> kPrefix{0xF8, 0, 0xFB, 4};
  std::int32_t kind = 0;
  std::expected<void, Menu::SceneNotificationResult> Prepare(
      std::int32_t selected, std::int32_t subject) override {
    using Result = Menu::SceneNotificationResult;
    kind = selected;
    if (kind == 2 && subject == 458) return {};
    if ((kind != 11 && kind != 12) || subject < 0 || subject >= 8) {
      return std::unexpected(Result::kInvalidText);
    }
    arguments.strings[0] = action_name_override.value_or(action_name);
    const auto bytes = Render::EncodedTextBytes(
        kind == 11 ? action_message : spell_message, arguments);
    if (!format_allowed || !bytes || *bytes > storage.size() - kPrefix.size()) {
      return std::unexpected(Result::kInvalidText);
    }
    calls.push_back(Call::kAllocate);
    if (allocation_bytes < storage.size()) {
      if (allocation_bytes != 0) {
        Release(std::span(storage).first(allocation_bytes));
      }
      return std::unexpected(Result::kAllocationFailed);
    }
    state.buffer = storage;
    return {};
  }
  bool OpenNotice() override {
    if (kind == 2) {
      calls.push_back(Call::kSet);
      return true;
    }
    calls.push_back(Call::kInit);
    observed_buffer = state.buffer.data();
    observed_timer = state.timer;
    observed_timed = state.timed;
    std::ranges::copy(kPrefix, storage.begin());
    calls.push_back(Call::kBind);
    if (kind == 11) calls.push_back(Call::kShape);
    calls.push_back(Call::kFormat);
    if (!format_succeeds ||
        !Render::FormatEncodedText(state.buffer.subspan(kPrefix.size()),
                                   kind == 11 ? action_message : spell_message,
                                   arguments)) {
      return false;
    }
    calls.push_back(Call::kSet);
    shown_buffer = state.buffer.data();
    return true;
  }
  bool BoxDone() const override { return done; }
  std::int32_t PollText() override {
    calls.push_back(Call::kPoll);
    return poll_result;
  }
  void DismissBox() override { calls.push_back(Call::kDismiss); }
  void Release(std::span<std::uint8_t> buffer) override {
    calls.push_back(Call::kFree);
    released_buffer = buffer.data();
  }
};
}  // namespace VS::tests::notifications
