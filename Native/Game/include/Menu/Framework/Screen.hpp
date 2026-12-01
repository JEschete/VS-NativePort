#pragma once

#include <cstdint>
#include <optional>
#include <utility>

namespace VS::Menu::Framework {
// What a screen's frame asks of the framework (ApplyScreenExit).
enum class ScreenOutcome : std::uint8_t {
  kRunning,
  // Back to whatever opened the screen: the main menu when it was opened from
  // there, otherwise the menu closes.
  kReturn,
  // The menu closes even when the screen was opened from the main menu.
  kClose,
  // The menu closes for an action; the screen stays suspended until the
  // framework resumes it after the action selection.
  kExecuteAction,
};

// One screen instance the framework owns. Enter replaces any previous
// instance; Destroy ends the current one and reports whether one existed, so a
// screen is destroyed once however many teardown paths reach it.
template <class T>
class OwnedScreen {
 public:
  template <class... Args>
  T& Enter(Args&&... args) {
    screen_.reset();
    return screen_.emplace(std::forward<Args>(args)...);
  }

  [[nodiscard]] bool Active() const { return screen_.has_value(); }
  [[nodiscard]] T* Get() { return screen_ ? &*screen_ : nullptr; }
  [[nodiscard]] const T* Get() const { return screen_ ? &*screen_ : nullptr; }

  bool Destroy() {
    if (!screen_) {
      return false;
    }
    screen_.reset();
    return true;
  }

 private:
  std::optional<T> screen_;
};
}  // namespace VS::Menu::Framework
