#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>
#include <span>
#include <string_view>

namespace VS::Menu::Framework {
struct Context;
struct MenuRow;
}  // namespace VS::Menu::Framework

// Binds the gazette rows (GazetteRows.hpp) to the frame's primitive buffer
// and overlay ordering table (VS::Render::FrameScratchpad()), vs_main_frameBuf
// (VS::Render::frameBuf), the menu framework's rows and cursor memory
// (VS::Menu::Framework::SessionMenuMemory()), the cursor memory setting
// (Input::LiveSettings), the gazette's remembered row
// (VS::Battle::menu9CursorMemory) and the top menu's catalog IDs. The arrow
// animation and the top menu's step are MENU9.PRG program state, which the
// program's reload restarts (238.c's statics are bss). A
// null row, text or ordering table, a row count outside 0-256, a full primitive
// buffer and row text without an end are refused and reported on the
// "menu.score" channel.
namespace VS::Menu::Score {  // NOLINT(readability-identifier-naming)
struct ScrollableRowAnimation;
struct TopMenuState;

// MENU9.PRG (238.c).
void RenderLiveScrollableRow(Framework::MenuRow* row);
void RestoreLiveTopMenuCursor(int row_count, int absolute_row,
                              std::span<const std::string_view> choices);
int LiveSelectedTopMenuRow();
int UpdateLiveTopMenu(int initialize);
// The scrollable row and the top menu on a screen's framework context; the
// registered entries run them on the session's.
void RenderOwnedScrollableRow(Framework::Context& framework,
                              Framework::MenuRow& row);
int UpdateOwnedTopMenu(Framework::Context& framework, int initialize);
void ClearLiveMenuExceptRow8();
void PollLiveMenuReady();

// The bound state, for tests.
[[nodiscard]] ScrollableRowAnimation& LiveScrollableRowAnimation();
[[nodiscard]] TopMenuState& LiveTopMenuState();
// Inputs the binding refused since start-up.
[[nodiscard]] std::uint64_t LiveGazetteRowsRefusals() noexcept;
}  // namespace VS::Menu::Score
