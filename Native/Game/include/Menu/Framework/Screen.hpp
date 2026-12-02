#pragma once

#include <concepts>
#include <cstdint>
#include <optional>
#include <utility>

#include "Menu/Framework/Program.hpp"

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

// One screen instance the framework owns for its program. Enter replaces any
// previous instance; Destroy ends the current one and reports whether one
// existed, so a screen is destroyed once however many teardown paths reach it.
// Every end runs one release contract first: the owner's own, or the one a
// caller names with DestroyWith. A contract releases the instance's outside
// resources and aborts when they cannot be released.
template <class T>
class OwnedScreen {
 public:
  using Release = void (*)(T&);

  constexpr explicit OwnedScreen(MenuProgram program,
                                 Release release = nullptr) noexcept
      : program_(program), release_(release) {}

  [[nodiscard]] constexpr MenuProgram Program() const { return program_; }

  template <class... Args>
  T& Enter(Args&&... args) {
    Destroy();
    return screen_.emplace(std::forward<Args>(args)...);
  }

  [[nodiscard]] bool Active() const { return screen_.has_value(); }
  [[nodiscard]] T* Get() { return screen_ ? &*screen_ : nullptr; }
  [[nodiscard]] const T* Get() const { return screen_ ? &*screen_ : nullptr; }

  bool Destroy() {
    if (!screen_) {
      return false;
    }
    if (release_ != nullptr) {
      release_(*screen_);
    }
    screen_.reset();
    return true;
  }

  template <std::invocable<T&> F>
  bool DestroyWith(F&& release) {
    if (!screen_) {
      return false;
    }
    std::forward<F>(release)(*screen_);
    screen_.reset();
    return true;
  }

 private:
  std::optional<T> screen_;
  MenuProgram program_;
  Release release_;
};
}  // namespace VS::Menu::Framework
