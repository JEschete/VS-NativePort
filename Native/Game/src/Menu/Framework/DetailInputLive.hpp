#pragma once

#include <cstdint>

#include "Input/ControllerLive.hpp"

namespace VS::Menu::Framework {
template <typename World>
class LiveDetailInputWorld : public World {
 public:
  std::uint32_t HeldButtons() override { return VS::Input::LiveButtons().held; }
  std::uint32_t RepeatButtons() override {
    return VS::Input::LiveButtons().repeat;
  }
  std::uint32_t PressedButtons() override {
    return VS::Input::LiveButtons().pressed;
  }
};
}  // namespace VS::Menu::Framework
