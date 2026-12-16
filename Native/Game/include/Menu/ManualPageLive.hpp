#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>
#include <span>

#include "Menu/ManualPage.hpp"

namespace VS::Content {
struct HelpPage;
}  // namespace VS::Content

// Bindings from the manual page cores (ManualPage.hpp) to the back buffer's
// draw environment, the page arrow counter, last frame's buttons and the
// current frame's primitive buffer. Blink states that do not match the page,
// an unknown gradient or arrow, an oversized control box, a missing
// ordering-table entry or a primitive buffer without room for the whole call
// is refused with a throttled warning, drawing nothing.
namespace VS::Menu::manual {
struct BlinkState;

// decomp: MENUE.PRG drawContent (src/MENU/MENUE.PRG/494.c:581; was
// _drawContent). Draws `page`'s diagram lines and illustrations scrolled to
// `scroll_position`, advancing their blinks: one state per illustration and
// per line.
void LiveDrawPageContent(const Content::HelpPage& page,
                         std::span<BlinkState> illustration_blinks,
                         std::span<BlinkState> line_blinks,
                         std::int32_t scroll_position);
// decomp: MENUE.PRG setPageBg (src/MENU/MENUE.PRG/494.c:720; was _setPageBg).
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
void LiveDrawPageBackground(int x, int y, int w, int h, int color);
// decomp: MENUE.PRG fadeMenuUpper (src/MENU/MENUE.PRG/494.c:744; was
// _fadeMenuUpper).
void LiveDrawUpperScrollFade();
// decomp: MENUE.PRG fadeMenuLower (src/MENU/MENUE.PRG/494.c:795; was
// _fadeMenuLower).
void LiveDrawLowerScrollFade();
// decomp: MENUE.PRG drawPaginationArrow (src/MENU/MENUE.PRG/494.c:848; was
// _drawPaginationArrow).
void LiveDrawPageArrow(PageArrow arrow);
// decomp: MENUE.PRG drawControlsBg (src/MENU/MENUE.PRG/494.c:966; was
// _drawControlsBg). NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the
// original order.
void LiveDrawControlsBackground(int x, int y, int w, int h);
// Refusals logged since start-up.
[[nodiscard]] std::uint64_t LivePageRefusalCount();
}  // namespace VS::Menu::manual
