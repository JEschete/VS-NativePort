#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <array>
#include <cstdint>

#include "Legacy/Psx.hpp"
#include "Menu/ManualTopics.hpp"

namespace VS::Content {
struct DiscQueueSlot;
}  // namespace VS::Content

namespace VS::Menu::Framework {
struct Context;
}  // namespace VS::Menu::Framework

// Bindings from the manual screen and help page cores (ManualScreen.hpp) to
// the menu framework, HUD, game heap, disc queue, display state, buttons and
// frame ordering table. Legacy module entries retain their original call
// shapes and publish state for bindings that still consume MENUE.PRG statics.
// A null screen step, invalid help resources, out-of-range uploads and a
// missing ordering-table entry are refused with a throttled warning.
namespace VS::Menu::manual {
struct HelpPagesState;
struct Screen;

// The disc queue and text box borrow these buffers until screen cleanup.
struct LiveResources {
  std::int32_t* help_text = nullptr;
  std::uint32_t* help_assets = nullptr;
  VS::Content::DiscQueueSlot* help_text_request = nullptr;
  VS::Content::DiscQueueSlot* help_assets_request = nullptr;
  std::array<std::uint8_t, kPageTextCapacity> page_text{};
};

// decomp: MENUE.PRG func_80102E9C (src/MENU/MENUE.PRG/494.c:138).
void LiveClearMenuExceptRow8();
// decomp: MENUE.PRG menuReady (src/MENU/MENUE.PRG/494.c:140; was _menuReady).
void LivePollMenuReady();
// decomp: MENUE.PRG vs_menuE_exec (src/MENU/MENUE.PRG/494.c:148).
int LiveUpdateScreen(std::uint8_t* state);
int LiveUpdateOwnedScreen(Screen& screen);
int LiveUpdateOwnedScreen(Screen& screen, LiveResources& resources);
// For a screen that runs on the framework context: the host acts on the
// context's State.
int LiveUpdateOwnedScreen(Framework::Context& framework, Screen& screen,
                          LiveResources& resources);
// decomp: MENUE.PRG initMenuState (src/MENU/MENUE.PRG/494.c:225; was
// _initMenuState).
int LiveInitHelpState();
int LiveInitOwnedHelpState(HelpPagesState& state);
int LiveInitOwnedHelpState(Screen& screen);
int LiveInitOwnedHelpState(Screen& screen, LiveResources& resources);
int LiveInitOwnedHelpState(Framework::Context& framework, Screen& screen,
                           LiveResources& resources);
// decomp: MENUE.PRG showMenu (src/MENU/MENUE.PRG/494.c:251; was _showMenu).
int LiveUpdateHelpPages();
int LiveUpdateOwnedHelpPages(HelpPagesState& state);
int LiveUpdateOwnedHelpPages(Screen& screen);
int LiveUpdateOwnedHelpPages(Screen& screen, LiveResources& resources);
int LiveUpdateOwnedHelpPages(Framework::Context& framework, Screen& screen,
                             LiveResources& resources);

[[nodiscard]] bool LiveCleanupOwnedResources(Screen& screen,
                                             LiveResources& resources);
// Inputs the binding refused since start-up.
[[nodiscard]] std::uint64_t LiveManualScreenRefusalCount() noexcept;
}  // namespace VS::Menu::manual
