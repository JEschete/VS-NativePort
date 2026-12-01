#pragma once

#include <array>
#include <cstdint>
#include <optional>

#include "Menu/MagicCosts.hpp"
#include "Menu/MagicMenus.hpp"

// NOLINTNEXTLINE(readability-identifier-naming): established subsystem API.
namespace VS::Menu::Magic {
struct ScreenState {
  std::uint8_t step = 0;
  std::array<SpellMenuState, kSchoolCount> schools{};
  TeleportMenuState teleport{};
};

// decomp: vs_menu0_exec (src/MENU/MENU0.PRG/15AC.c:166).
// The caller owns the top-level and per-school state. Nested menu writes
// remain visible.
std::optional<int> Update(ScreenState& state, MenuHost& host);
}  // namespace VS::Menu::Magic
