// Hand-maintained (tools/port/owned.csv).
#include "Menu/ManualIllustration.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "Content/HelpPage.hpp"
#include "Core/Math/ScalarMath.hpp"

namespace VS::Menu::manual {
namespace {
using Core::Math::WrappingAdd;
using Core::Math::WrappingMultiply;
using Core::Math::WrappingSubtract;
using Core::Math::WrapSigned16;

// Help text pages scroll by one 13-pixel text line.
constexpr std::int32_t kLineHeight = 13;
// The content panel's left edge and the y of its first text line.
constexpr std::int32_t kContentLeft = 13;
constexpr std::int32_t kContentTop = 55;
// Illustration rows outside y 39-184 are skipped.
constexpr std::int32_t kSpriteVisibleTop = 39;
constexpr std::uint32_t kSpriteVisibleRows = 146;
// A diagram line is drawn when an end lies above y 186.
constexpr std::int16_t kLineVisibleBottom = 186;
// 4-bit tiles are 16 texels wide, 8-bit tiles 8.
constexpr std::int32_t kFourBitTileTexels = 16;
constexpr std::int32_t kEightBitTileTexels = 8;

// The record's blink, advanced: true when it hides the content.
bool AdvanceBlink(const std::optional<Content::HelpBlink>& blink,
                  BlinkState& state) noexcept {
  return blink.has_value() && AdvanceVisibilityAnimation(*blink, state);
}

}  // namespace

// decomp: MENUE.PRG getAnimationState (src/MENU/MENUE.PRG/494.c:944; was
// _getAnimationState).
bool AdvanceVisibilityAnimation(const Content::HelpBlink& blink,
                                BlinkState& state) noexcept {
  if (state.frame >= blink.frames.size()) {
    return state.hidden;
  }
  const bool visible = blink.frames[state.frame] == Content::kHelpBlinkShown;
  ++state.timer;
  if (state.timer >= blink.frame_ticks) {
    state.timer = 0;
    ++state.frame;
    if (state.frame >= blink.frames.size() && blink.repeat) {
      state.frame = 0;
    }
  }
  state.hidden = !visible;
  return state.hidden;
}

// decomp: MENUE.PRG drawSprite (src/MENU/MENUE.PRG/494.c:633; was _drawSprite).
DrawResult DrawIllustration(const Content::HelpPageSprite& sprite,
                            BlinkState& blink, std::int32_t scroll_position,
                            IllustrationTarget& target) {
  const std::size_t cells =
      Content::HelpPageTileCount(sprite.width, sprite.height, sprite.four_bit);
  const auto past_atlas = [](std::uint32_t tile) {
    return tile >= static_cast<std::uint32_t>(kMaxSpriteTiles);
  };
  if (sprite.tiles.size() < cells ||
      std::ranges::any_of(sprite.tiles, past_atlas) ||
      sprite.clut >= static_cast<std::uint32_t>(kMaxCluts) ||
      sprite.width > Content::kHelpPageMaximumWidth ||
      sprite.height > Content::kHelpPageMaximumHeight) {
    return DrawResult::kRefused;
  }
  if (AdvanceBlink(sprite.blink, blink)) {
    return DrawResult::kHidden;
  }
  const bool four_bit = sprite.four_bit;
  const std::int32_t stride =
      four_bit ? kFourBitTileTexels : kEightBitTileTexels;
  const auto width = static_cast<std::int32_t>(sprite.width);
  const auto height = static_cast<std::int32_t>(sprite.height);
  const std::int32_t scroll_pixels =
      WrappingMultiply(scroll_position, kLineHeight);
  std::size_t cell = 0;
  // The original's static inline _min (494.c:619) and _add_int (494.c:627)
  // survive only inlined here; std::min and WrappingAdd replace them.
  for (std::int32_t band = 0; band < height; band += kTileHeight) {
    const std::int32_t tile_height =
        std::min<std::int32_t>(height - band, kTileHeight);
    for (std::int32_t column = 0; column < width; ++cell, column += stride) {
      const std::int32_t tile_width = std::min(width - column, stride);
      const std::int32_t y = WrappingSubtract(
          WrappingAdd(sprite.at.y, band + kContentTop), scroll_pixels);
      if (static_cast<std::uint32_t>(WrappingSubtract(y, kSpriteVisibleTop)) >=
          kSpriteVisibleRows) {
        continue;
      }
      IllustrationTile tile;
      tile.tile = sprite.tiles.at(cell);
      tile.four_bit = four_bit;
      tile.x = WrapSigned16(static_cast<std::uint32_t>(
          WrappingAdd(sprite.at.x, column + kContentLeft)));
      tile.y = static_cast<std::int16_t>(y);
      tile.palette = sprite.clut;
      tile.width = static_cast<std::int16_t>(tile_width);
      tile.height = static_cast<std::int16_t>(tile_height);
      target.DrawTile(tile);
    }
  }
  return DrawResult::kDrawn;
}

// decomp: MENUE.PRG drawContentLines (src/MENU/MENUE.PRG/494.c:887; was
// _drawContentLines).
DrawResult DrawDiagramLines(std::span<const Content::HelpPageLine> lines,
                            std::span<BlinkState> blinks,
                            std::int32_t scroll_position,
                            DiagramLineTarget& target) {
  if (blinks.size() != lines.size()) {
    return DrawResult::kRefused;
  }
  const std::int32_t scroll_pixels = WrappingSubtract(
      WrappingMultiply(scroll_position, kLineHeight), kContentTop);
  for (std::size_t index = 0; index < lines.size(); ++index) {
    const Content::HelpPageLine& source = lines[index];
    const bool hidden = AdvanceBlink(source.blink, blinks[index]);
    const auto x_of = [](std::int32_t x) {
      return WrapSigned16(
          static_cast<std::uint32_t>(WrappingAdd(x, kContentLeft)));
    };
    const auto y_of = [&](std::int32_t y) {
      return WrapSigned16(
          static_cast<std::uint32_t>(WrappingSubtract(y, scroll_pixels)));
    };
    const DiagramLine line{.x0 = x_of(source.from.x),
                           .y0 = y_of(source.from.y),
                           .x1 = x_of(source.to.x),
                           .y1 = y_of(source.to.y),
                           .red = source.red,
                           .green = source.green,
                           .blue = source.blue};
    if (line.y0 < kContentTop && line.y1 < kContentTop) {
      continue;
    }
    if ((line.y0 < kLineVisibleBottom || line.y1 < kLineVisibleBottom) &&
        !hidden) {
      target.DrawLine(line);
    }
  }
  return DrawResult::kDrawn;
}
}  // namespace VS::Menu::manual
