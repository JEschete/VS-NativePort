#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>
#include <optional>
#include <vector>

#include "Content/HelpArt.hpp"
#include "Content/HelpPage.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/ManualIllustration.hpp"

namespace VS::Menu::Framework {
struct Context;
}  // namespace VS::Menu::Framework

// Bindings from the manual screen and help page cores (ManualScreen.hpp) to
// the menu framework, HUD, converted help atlases and pages, display state,
// buttons and frame ordering table. Legacy module entries
// retain their original call shapes and publish state for bindings that
// still consume MENUE.PRG statics. A null screen step, invalid help
// resources, art that fails to load or upload and a missing ordering-table
// entry are refused with a throttled warning.
namespace VS::Menu::manual {
struct HelpPagesState;
struct Screen;

// The help page and its blinks are held from topic selection until the page
// is left; the help art from topic selection until its upload. Text box 0
// borrows the page text until the next page replaces it; cleanup clears it
// but keeps its storage.
struct LiveResources {
  std::optional<VS::Content::HelpPage> help_page;
  std::vector<BlinkState> illustration_blinks;
  std::vector<BlinkState> line_blinks;
  std::optional<VS::Content::HelpArt> help_art;
  std::vector<std::uint8_t> page_text;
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
