// Hand-maintained (tools/port/owned.csv).
#include "Menu/ManualIllustration.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "Content/HelpArt.hpp"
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
constexpr int kFourBitTexelShift = 4;
constexpr int kEightBitTexelShift = 3;
constexpr std::int32_t kAtlasColumns = 16;
constexpr std::int32_t kAtlasRowTiles = 48;
constexpr int kAtlasRowShift = 4;
// Atlas tiles sit on texture pages 27-31 (x 704-1023 at y 256); 8-bit
// pages add the colour-depth bit.
constexpr std::int32_t kAtlasPages = 3;
constexpr std::uint16_t kAtlasFirstPage = 0x1D;
constexpr std::uint16_t kEightBitPage = 0x80;
// The palette's packed CLUT word: x / 16 in bits 0-5, y in bits 6-14.
constexpr std::uint32_t kClutColumnBase = 0x30;
constexpr int kClutRowShift = 6;
constexpr unsigned kHalfwordBits = 16;

// The record's blink, advanced: true when it hides the content.
bool AdvanceBlink(const std::optional<Content::HelpBlink>& blink,
                  BlinkState& state) noexcept {
  return blink.has_value() && AdvanceVisibilityAnimation(*blink, state);
}

[[nodiscard]] IllustrationTile BuildTile(std::int32_t atlas_index,
                                         bool four_bit) noexcept {
  const std::int32_t column_group = atlas_index / kAtlasColumns;
  const std::int32_t column = atlas_index - (column_group * kAtlasColumns);
  auto page = static_cast<std::uint16_t>((column_group % kAtlasPages) +
                                         kAtlasFirstPage);
  const int texel_shift = four_bit ? kFourBitTexelShift : kEightBitTexelShift;
  if (!four_bit) {
    page |= kEightBitPage;
  }
  const std::int32_t row = atlas_index / kAtlasRowTiles;
  IllustrationTile tile;
  tile.u = static_cast<std::uint8_t>(static_cast<std::uint32_t>(column)
                                     << static_cast<unsigned>(texel_shift));
  tile.v = static_cast<std::uint8_t>(static_cast<std::uint32_t>(row)
                                     << static_cast<unsigned>(kAtlasRowShift));
  tile.texture_page = page;
  return tile;
}
}  // namespace

Render::ScreenRect SpriteTileRect(std::int32_t index) noexcept {
  const std::int32_t row = index / kTilesPerAtlasRow;
  const std::int32_t column = index - (row * kTilesPerAtlasRow);
  return {
      .x = static_cast<std::int16_t>((column * kTileVramWidth) + kTileAtlasX),
      .y = static_cast<std::int16_t>((row * kTileHeight) + kTileAtlasY),
      .width = kTileVramWidth,
      .height = kTileHeight};
}

Render::ScreenRect ClutRect(std::int32_t index) noexcept {
  const std::int32_t row = index / kClutsPerRow;
  const std::int32_t column = index - (row * kClutsPerRow);
  return {.x = static_cast<std::int16_t>((column * kClutWidth) + kClutGridX),
          .y = static_cast<std::int16_t>(row + kClutGridY),
          .width = kClutWidth,
          .height = 1};
}

namespace {
static_assert(Content::kHelpArtTileHalfwords == kTileWords * 2);
static_assert(Content::kHelpArtClutColors == kClutWords * 2);

// VRAM words hold two halfwords, the first in the low bits.
template <std::size_t Halfwords>
std::array<std::uint32_t, Halfwords / 2> PackWords(
    const std::array<std::uint16_t, Halfwords>& halfwords) noexcept {
  std::array<std::uint32_t, Halfwords / 2> words{};
  for (std::size_t word = 0; word < words.size(); ++word) {
    words.at(word) = static_cast<std::uint32_t>(halfwords.at(word * 2)) |
                     (static_cast<std::uint32_t>(halfwords.at((word * 2) + 1))
                      << kHalfwordBits);
  }
  return words;
}
}  // namespace

bool UploadHelpArt(const Content::HelpArt& art, ImageUploader& uploader) {
  const auto tile_fits = [](const Content::HelpArtTile& tile) {
    return tile.slot < static_cast<std::uint32_t>(kMaxSpriteTiles);
  };
  const auto clut_fits = [](const Content::HelpArtClut& clut) {
    return clut.slot < static_cast<std::uint32_t>(kMaxCluts);
  };
  if (!std::ranges::all_of(art.tiles, tile_fits) ||
      !std::ranges::all_of(art.cluts, clut_fits)) {
    return false;
  }
  for (const Content::HelpArtTile& tile : art.tiles) {
    const auto words = PackWords(tile.words);
    uploader.Upload(SpriteTileRect(static_cast<std::int32_t>(tile.slot)),
                    words);
  }
  for (const Content::HelpArtClut& clut : art.cluts) {
    const auto words = PackWords(clut.colors);
    uploader.Upload(ClutRect(static_cast<std::int32_t>(clut.slot)), words);
  }
  return true;
}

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

std::uint16_t IllustrationClut(std::uint32_t palette) noexcept {
  constexpr auto kPerRow = static_cast<std::uint32_t>(kClutsPerRow);
  const std::uint32_t row = palette / kPerRow;
  const std::uint32_t column = palette % kPerRow;
  const std::uint32_t clut_row = (row + static_cast<std::uint32_t>(kClutGridY))
                                 << static_cast<unsigned>(kClutRowShift);
  return static_cast<std::uint16_t>((column + kClutColumnBase) | clut_row);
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
  const std::uint16_t clut = IllustrationClut(sprite.clut);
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
      IllustrationTile tile =
          BuildTile(static_cast<std::int32_t>(sprite.tiles[cell]), four_bit);
      tile.x = WrapSigned16(
          static_cast<std::uint32_t>(sprite.at.x + column + kContentLeft));
      tile.y = static_cast<std::int16_t>(y);
      tile.clut = clut;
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
