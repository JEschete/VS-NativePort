// Hand-maintained (tools/port/owned.csv).
// The manual page's frame: content clipping, the page background, the
// scroll fades, the page arrows and the control hint boxes (MENUE.PRG
// 494.c:577-616, 716-881, 962-987).
#include "Menu/ManualPage.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

#include "Core/Math/ScalarMath.hpp"
#include "Render/DisplayControl.hpp"

namespace VS::Menu::manual {
namespace {
using Core::Math::WrappingAdd;
using Core::Math::WrappingSubtract;

// _colorStops0 and _colorStops1 (494.c): each gradient's left and right
// colours.
constexpr std::array<PageColor, kPageGradients> kGradientLeft{{
    {0x00, 0x20, 0x50},
    {0x19, 0x82, 0x6C},
    {0x40, 0x30, 0x66},
    {0x40, 0x38, 0x20},
}};
constexpr std::array<PageColor, kPageGradients> kGradientRight{{
    {0x00, 0x05, 0x33},
    {0x01, 0x28, 0x26},
    {0x08, 0x08, 0x20},
    {0x10, 0x10, 0x08},
}};
constexpr std::int32_t kArrowLeft = 152;
constexpr std::int32_t kArrowSize = 16;
constexpr std::int32_t kArrowTexelTop = 48;
constexpr std::int32_t kArrowBounceFrames = 9;
constexpr std::int32_t kDownArrowTop = 184;
constexpr std::int32_t kDownArrowReturn = 190;
constexpr std::int32_t kUpArrowTop = 40;
constexpr std::int32_t kUpArrowReturn = 34;
constexpr int kArrowRiseShift = 1;
constexpr int kArrowFallShift = 2;

// The last strip repeats the first 64 texels rather than sampling x 256.
constexpr std::int32_t kFadeWrap = 256;
constexpr int kFadeChunkShift = 7;
constexpr std::int32_t kUpperFadeTop = 52;
constexpr std::int32_t kLowerFadeTop = 187;
constexpr std::int16_t kFadeTileWidth = 320;
constexpr std::int16_t kFadeTileHeight = 1;

// _drawControlsBg: the shading runs from (64, 56, 32) to (16, 16, 8) and the
// shadow quad sits 2 pixels down and right.
constexpr PageColor kControlsLeft{64, 56, 32};
constexpr PageColor kControlsRight{16, 16, 8};
constexpr std::int32_t kControlsShadowOffset = 2;

// The original's int coordinates, stored as halfwords.
PagePoint Point(std::int32_t x, std::int32_t y) noexcept {
  return {static_cast<std::int16_t>(x), static_cast<std::int16_t>(y)};
}

PageColor Grey(std::uint8_t level) noexcept { return {level, level, level}; }

// One chunk of a fade row: rows `top` and `top + 1` of the page background,
// with v equal to the screen row.
TexturedQuad FadeChunk(std::int32_t chunk, std::int32_t top,
                       std::uint8_t level) {
  const std::int32_t left = chunk << kFadeChunkShift;
  const std::int32_t right =
      left + kScrollFadeChunkWidths.at(static_cast<std::size_t>(chunk));
  const auto u = static_cast<std::uint16_t>(left % kFadeWrap);
  const auto end = static_cast<std::uint16_t>(u + right - left);
  const auto v_top = static_cast<std::uint8_t>(top);
  const auto v_bottom = static_cast<std::uint8_t>(top + 1);
  return {
      .corners = {Point(left, top), Point(right, top), Point(left, top + 1),
                  Point(right, top + 1)},
      .texels = {{{u, v_top}, {end, v_top}, {u, v_bottom}, {end, v_bottom}}},
      .color = Grey(level),
      .image = PageImage::kBackdrop};
}

// `row_top(i)` gives the screen row of fade row i, row 0 the strongest.
template <typename RowTop>
void DrawScrollFade(PageArrow arrow, const PageArrowState& state,
                    RowTop row_top, PagePrimitiveTarget& target) {
  DrawPageArrow(arrow, state, target);
  for (std::int32_t row = 0; row < kScrollFadeRows; ++row) {
    for (std::int32_t chunk = 0; chunk < kScrollFadeChunks; ++chunk) {
      target.DrawTexturedQuad(
          kPageFadeSlot,
          FadeChunk(chunk, row_top(row),
                    kScrollFadeLevels.at(static_cast<std::size_t>(row))));
    }
  }
  for (std::int32_t row = 0; row < kScrollFadeRows; ++row) {
    target.DrawTile(
        kPageFadeSlot,
        {.position = Point(0, row_top(row)),
         .width = kFadeTileWidth,
         .height = kFadeTileHeight,
         .color = Grey(kScrollFadeLevels.at(static_cast<std::size_t>(row))),
         .semi_transparent = true});
  }
}
}  // namespace

// decomp: MENUE.PRG setPageBg (src/MENU/MENUE.PRG/494.c:720; was _setPageBg)
PageDrawResult DrawPageBackground(const PageRect& rect, std::int32_t gradient,
                                  PagePrimitiveTarget& target) {
  if (gradient < 0 || gradient >= kPageGradients) {
    return PageDrawResult::kRefused;
  }
  const std::int32_t right =
      WrappingSubtract(WrappingAdd(rect.x, rect.width), 1);
  const std::int32_t bottom =
      WrappingSubtract(WrappingAdd(rect.y, rect.height), 1);
  const PageColor left_color =
      kGradientLeft.at(static_cast<std::size_t>(gradient));
  const PageColor right_color =
      kGradientRight.at(static_cast<std::size_t>(gradient));
  target.DrawGradientQuad(
      kPagePanelSlot,
      {.corners = {Point(rect.x, rect.y), Point(right, rect.y),
                   Point(rect.x, bottom), Point(right, bottom)},
       .colors = {left_color, right_color, left_color, right_color}});
  return PageDrawResult::kDrawn;
}

std::int32_t PageArrowTop(PageArrow arrow,
                          std::int32_t animation_state) noexcept {
  // Arithmetic shifts of the signed counter, as the original.
  if (arrow != PageArrow::kUp) {
    return animation_state < kArrowBounceFrames
               ? WrappingAdd(animation_state >> kArrowRiseShift, kDownArrowTop)
               : kDownArrowReturn - (animation_state >> kArrowFallShift);
  }
  return animation_state < kArrowBounceFrames
             ? kUpArrowTop - (animation_state >> kArrowRiseShift)
             : (animation_state >> kArrowFallShift) + kUpArrowReturn;
}

// decomp: MENUE.PRG drawPaginationArrow (src/MENU/MENUE.PRG/494.c:848; was
// _drawPaginationArrow)
void DrawPageArrow(PageArrow arrow, const PageArrowState& state,
                   PagePrimitiveTarget& target) {
  const std::int32_t top = PageArrowTop(arrow, state.animation_state);
  const std::int32_t bottom = top + kArrowSize;
  const std::int32_t right = kArrowLeft + kArrowSize;
  const auto u =
      static_cast<std::uint8_t>(static_cast<std::int32_t>(arrow) * kArrowSize);
  const auto u_right = static_cast<std::uint8_t>(u + kArrowSize);
  constexpr auto kTexelBottom =
      static_cast<std::uint8_t>(kArrowTexelTop + kArrowSize);
  constexpr auto kTexelTop = static_cast<std::uint8_t>(kArrowTexelTop);
  target.DrawTexturedQuad(
      kPageFadeSlot,
      {.corners = {Point(kArrowLeft, top), Point(right, top),
                   Point(kArrowLeft, bottom), Point(right, bottom)},
       .texels = {{{u, kTexelTop},
                   {u_right, kTexelTop},
                   {u, kTexelBottom},
                   {u_right, kTexelBottom}}},
       .color = {},
       .image = state.square_held ? PageImage::kDimArrow : PageImage::kArrow});
}

// decomp: MENUE.PRG fadeMenuUpper (src/MENU/MENUE.PRG/494.c:744; was
// _fadeMenuUpper)
void DrawUpperScrollFade(const PageArrowState& arrow,
                         PagePrimitiveTarget& target) {
  DrawScrollFade(
      PageArrow::kUp, arrow,
      [](std::int32_t row) { return kUpperFadeTop + row; }, target);
}

// decomp: MENUE.PRG fadeMenuLower (src/MENU/MENUE.PRG/494.c:795; was
// _fadeMenuLower)
void DrawLowerScrollFade(const PageArrowState& arrow,
                         PagePrimitiveTarget& target) {
  DrawScrollFade(
      PageArrow::kDown, arrow,
      [](std::int32_t row) { return kLowerFadeTop - row; }, target);
}

ScrollFades VisibleScrollFades(std::int32_t scroll_position,
                               std::int32_t line_count) noexcept {
  return {.upper = scroll_position > 0, .lower = scroll_position < line_count};
}

// decomp: MENUE.PRG drawControlsBg (src/MENU/MENUE.PRG/494.c:966; was
// _drawControlsBg)
PageDrawResult DrawControlsBackground(const PageRect& rect,
                                      PagePrimitiveTarget& target) {
  // The loop runs while i < (y + h) - 1 in wrapping 32-bit arithmetic.
  const std::int32_t last_row =
      WrappingSubtract(WrappingAdd(rect.y, rect.height), 1);
  const std::int64_t rows = last_row > rect.y
                                ? static_cast<std::int64_t>(last_row) -
                                      static_cast<std::int64_t>(rect.y)
                                : 0;
  if (rows > kMaxControlRows) {
    return PageDrawResult::kRefused;
  }
  std::int32_t length = rect.width;
  for (std::int32_t row = rect.y; row < last_row; ++row) {
    target.DrawGradientLine(
        kPagePanelSlot,
        {.from = Point(rect.x, row),
         .to = Point(WrappingSubtract(WrappingAdd(rect.x, length), 1), row),
         .from_color = kControlsLeft,
         .to_color = kControlsRight});
    length = WrappingSubtract(length, 1);
  }
  const std::int32_t x = WrappingAdd(rect.x, kControlsShadowOffset);
  const std::int32_t y = WrappingAdd(rect.y, kControlsShadowOffset);
  const std::int32_t bottom = WrappingSubtract(WrappingAdd(y, rect.height), 1);
  target.DrawFlatQuad(
      kPagePanelSlot,
      {.corners = {Point(x, y),
                   Point(WrappingSubtract(WrappingAdd(x, rect.width), 1), y),
                   Point(x, bottom),
                   Point(WrappingSubtract(WrappingAdd(x, rect.width),
                                          rect.height),
                         bottom)},
       .color = {}});
  return PageDrawResult::kDrawn;
}

// decomp: MENUE.PRG drawContent (src/MENU/MENUE.PRG/494.c:581; was
// _drawContent)
void DrawPageContent(std::size_t illustration_count,
                     PageContentTarget& target) {
  target.DrawDiagramLines(kContentClip);
  for (std::size_t index = 0; index < illustration_count; ++index) {
    target.DrawIllustration(index, kContentClip);
  }
}
}  // namespace VS::Menu::manual
