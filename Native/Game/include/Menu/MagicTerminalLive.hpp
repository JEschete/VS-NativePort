#pragma once

#include <cstdint>

#include "Menu/Framework/Screen.hpp"
#include "Menu/MagicTerminal.hpp"

namespace VS::Menu::Framework {
struct Context;
}

// NOLINTNEXTLINE(readability-identifier-naming): established subsystem API.
namespace VS::Menu::Magic {
int RunLiveScreen(Framework::Context& context,
                  Framework::OwnedScreen<ScreenState>& screen, int state_index);
}  // namespace VS::Menu::Magic
