#include "Render/GimImages.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>

#include "Content/GimComposition.hpp"
#include "Content/NativeImage.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/TextureInstance.hpp"

namespace VS::Render {
namespace {
constexpr unsigned kFixedShift = 12;
constexpr unsigned kColumnShift = 7;
constexpr unsigned kRowShift = 13;
constexpr std::uint16_t kTransparentBlack = 0x8000;
constexpr std::uint32_t kGray = 0x010101;
constexpr int kSceneDepth = 0x7FE;
constexpr int kFrontDepth = 8;
constexpr int kWipeColumns = kGimScreenWidth / kGimTileWidth;
constexpr int kWipeRandomBits = 10;
constexpr int kWipeStartBits = 9;
constexpr int kWipeStepBits = 8;
constexpr int kWipeStepBias = 64;
constexpr int kWipeRestartAngle = 128;
constexpr int kWipeSineShift = 3;

bool Bind(GimImageSet& set, const Content::GimCompositionAssets& assets) {
  const auto& source = assets.composition;
  if (!Content::ValidateGimCompositionImages(source, assets.indexed4,
                                             assets.indexed8)) {
    return false;
  }
  std::array<std::shared_ptr<TextureInstance>, 2> sheets;
  for (std::size_t index = 0; index < source.layers.size(); ++index) {
    const auto& layer = source.layers.at(index);
    const bool four =
        layer.palette_mode == Content::GimPaletteMode::kIndexed4Layer;
    auto& texture = sheets.at(four ? 0 : 1);
    if (!texture) {
      const auto& image = four ? assets.indexed4.image : assets.indexed8.image;
      auto created = TextureInstance::Create(
          std::make_shared<Content::NativeImage>(image));
      if (!created) return false;
      texture = std::make_shared<TextureInstance>(*std::move(created));
    }
    auto& target = set.layers.at(index);
    target.material = {texture, layer.palette_row, BlendMode::kAdd};
    target.columns = layer.columns;
    target.rows = layer.rows;
    target.cells = layer.cells;
    target.backdrop_color = layer.backdrop_color_word;
  }
  return true;
}

int Scale(const GimLayer& layer) {
  return layer.placement.scale_and_order & kGimScaleMask;
}

int TileScale(const GimLayer& layer) {
  const int scale = Scale(layer);
  const bool scene =
      (layer.placement.scale_and_order & kGimSceneOrderFlag) != 0;
  if (!scene || layer.routine != GimDrawRoutine::kTiles ||
      !layer.backdrop_color ||
      layer.columns * kGimTileWidth != kGimScreenWidth ||
      layer.rows * kGimTileHeight != kGimScreenHeight || scale == 0 ||
      scale >= kGimUnitScale || layer.placement.offset_y >= 0) {
    return scale;
  }
  // During the residence pullback a full scene plate pans upward and
  // shrinks. Keep its sky at the top edge, preserving aspect and tween state.
  constexpr int kHalfHeight = kGimScreenHeight / 2;
  const int center = kHalfHeight + layer.placement.offset_y;
  return std::max(scale, center * kGimUnitScale / kHalfHeight);
}

std::uint32_t Shade(std::uint16_t color, std::uint32_t brightness) {
  constexpr unsigned kChannelBits = 5;
  constexpr unsigned kByteBits = 8;
  constexpr unsigned kWiden = kByteBits - kChannelBits;
  constexpr unsigned kMask = 31;
  constexpr unsigned kBrightnessShift = 7;
  std::uint32_t packed = 0;
  constexpr unsigned kChannels = 3;
  for (unsigned channel = 0; channel < kChannels; ++channel) {
    const auto value = ((color >> (channel * kChannelBits)) & kMask) << kWiden;
    packed |= ((value * brightness) >> kBrightnessShift)
              << (channel * kByteBits);
  }
  return packed;
}

ScreenRect Rect(int x, int y, int width, int height) {
  return {static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
          static_cast<std::int16_t>(width), static_cast<std::int16_t>(height)};
}

struct Grid {
  const GimLayer& layer;
  int scale;
  std::int16_t Left(int column) const {
    return static_cast<std::int16_t>(
        (((column * 2 - layer.columns) * scale) >> kColumnShift) +
        layer.placement.offset_x + kGimScreenWidth / 2);
  }
  std::int16_t Top(int row) const {
    return static_cast<std::int16_t>(
        (((row * 2 - layer.rows) * scale * kGimTileHeight) >> kRowShift) +
        layer.placement.offset_y + kGimScreenHeight / 2);
  }
};

ImageOrigin Origin(const GimLayer& layer, const Content::GimTileCell& cell) {
  const bool four =
      layer.material.texture->Image().depth == Content::ImageDepth::kIndexed4;
  const int per_strip = four ? 4 : 2;
  return {static_cast<std::uint16_t>(
              (cell.page_offset * per_strip + cell.column) * kGimTileWidth),
          static_cast<std::uint16_t>(cell.row * kGimTileHeight)};
}

void Backdrop(GimDraws& draws, ScreenRect area, std::uint32_t color,
              bool blend) {
  auto draw = SolidRectangle(area, color);
  draw.material.semi_transparent = blend;
  draw.material.solid_blend = BlendMode::kAdd;
  draws.push_back(std::move(draw));
}

void Border(GimDraws& draws, const Grid& grid, std::uint32_t color,
            bool blend) {
  const auto top = grid.Top(0), bottom = grid.Top(grid.layer.rows);
  const auto left = grid.Left(0), right = grid.Left(grid.layer.columns);
  if (top > 0) Backdrop(draws, Rect(0, 0, kGimScreenWidth, top), color, blend);
  if (bottom < kGimScreenHeight) {
    Backdrop(draws, Rect(0, bottom, kGimScreenWidth, kGimScreenHeight - bottom),
             color, blend);
  }
  if (left > 0) {
    Backdrop(draws, Rect(0, 0, left, kGimScreenHeight), color, blend);
  }
  if (right < kGimScreenWidth) {
    Backdrop(draws, Rect(right, 0, kGimScreenWidth - right, kGimScreenHeight),
             color, blend);
  }
}

void Tile(GimDraws& draws, const Grid& grid, const Content::GimTileCell& cell,
          ScreenRect area, std::uint32_t tint, bool blend) {
  const bool unit = grid.scale == kGimUnitScale;
  // Unit-scale sprites originally sign-extended a negative left edge into Y.
  if (unit && area.x < 0) area.y = -1;
  const auto source = Origin(grid.layer, cell);
  auto draw = TextureRectangle(grid.layer.material, area, source, tint, blend);
  if (!unit) {
    constexpr int kLastColumn = 3;
    const auto right = static_cast<std::uint16_t>(source.u + kGimTileWidth -
                                                  (cell.column == kLastColumn));
    const auto bottom = static_cast<std::uint16_t>(source.v + kGimTileHeight);
    draw.corners[1].u = draw.corners.back().u = right;
    draw.corners[2].v = draw.corners.back().v = bottom;
  }
  draws.push_back(std::move(draw));
}

void Tiles(GimDraws& draws, const GimLayer& layer, std::uint8_t brightness,
           bool blend) {
  const Grid grid{layer, TileScale(layer)};
  const auto color = Shade(layer.backdrop_color, brightness);
  if (layer.backdrop_color) Border(draws, grid, color, blend);
  const bool fill = layer.backdrop_color &&
                    (!blend || layer.backdrop_color != kTransparentBlack);
  for (std::size_t y = 0; y < layer.rows; ++y) {
    const auto top = grid.Top(static_cast<int>(y)),
               bottom = grid.Top(static_cast<int>(y) + 1);
    if (top >= kGimScreenHeight || bottom < 0) continue;
    for (std::size_t x = 0; x < layer.columns; ++x) {
      const auto left = grid.Left(static_cast<int>(x)),
                 right = grid.Left(static_cast<int>(x) + 1);
      if (left >= kGimScreenWidth || right < 0) continue;
      const auto& cell = layer.cells.at(y * layer.columns + x);
      const auto area = Rect(left, top, right - left, bottom - top);
      if (!cell.empty) {
        Tile(draws, grid, cell, area, brightness * kGray, blend);
      } else if (fill) {
        Backdrop(draws, area, color, blend);
      }
    }
  }
}

void WipeSpan(GimDraws& draws, const GimLayer& layer, ScreenRect span) {
  const auto column = static_cast<std::size_t>(span.x) / kGimTileWidth;
  const auto index =
      static_cast<std::size_t>(span.y) / kGimTileHeight * kWipeColumns + column;
  if (index >= layer.cells.size() || layer.cells.at(index).empty) {
    if (layer.backdrop_color) {
      Backdrop(draws, span, Shade(layer.backdrop_color, kGimFullBrightness),
               false);
    }
    return;
  }
  auto source = Origin(layer, layer.cells.at(index));
  source.u += span.x % kGimTileWidth;
  source.v += span.y % kGimTileHeight;
  draws.push_back(TextureRectangle(layer.material, span, source));
}
}  // namespace

GimImageSet MakeGimImageSet() { return {}; }

void ActivateGimLayer(GimImageSet& set, std::size_t layer, GimHost& host) {
  if (layer >= set.layers.size()) {
    host.Refuse(GimRefusal::kLayerOutOfRange);
    return;
  }
  auto& target = set.layers.at(layer);
  target.draw_enabled = true;
  if (target.routine != GimDrawRoutine::kScanlineWipe) return;
  auto angle = static_cast<int>(host.RandomBits(kWipeStartBits));
  auto goal = static_cast<int>(host.RandomBits(kWipeRandomBits));
  for (auto& width : target.wipe_widths) {
    width = static_cast<std::uint16_t>(
        (Core::Math::Sine(angle) >> kWipeSineShift) + kGimScreenWidth);
    const int step =
        static_cast<int>(host.RandomBits(kWipeStepBits)) - kWipeStepBias;
    const auto next = static_cast<int>(host.RandomBits(kWipeRandomBits));
    if (goal < angle) {
      angle -= step;
      if (goal >= angle) goal = next;
    } else {
      angle += step;
      if (goal <= angle) goal = next;
    }
    if (angle < 0) {
      angle = kWipeRestartAngle;
      goal = static_cast<int>(host.RandomBits(kWipeRandomBits));
    }
  }
}

bool ConfigureGimLayer(GimImageSet& set, std::size_t layer,
                       const GimLayerSetup& setup, GimHost& host) {
  if (layer >= set.layers.size()) {
    host.Refuse(GimRefusal::kLayerOutOfRange);
    return false;
  }
  if (static_cast<int>(setup.routine) >= kGimDrawRoutineCount) {
    host.Refuse(GimRefusal::kRoutineOutOfRange);
    return false;
  }
  set.layers.at(layer).routine = setup.routine;
  set.layers.at(layer).placement = setup.placement;
  ActivateGimLayer(set, layer, host);
  return true;
}

bool UpdateGimImageSet(GimImageSet& set,
                       const Content::GimCompositionAssets* assets,
                       GimHost& host) {
  if (set.phase == GimLoadPhase::kReading) {
    auto next = set;
    if (assets && Bind(next, *assets)) {
      next.usable = true;
      set = std::move(next);
    } else {
      host.Refuse(GimRefusal::kInvalidAssets);
    }
    set.phase = GimLoadPhase::kBound;
    return false;
  }
  if (set.phase == GimLoadPhase::kBound) {
    set.phase = GimLoadPhase::kReady;
    return false;
  }
  return true;
}

bool ReleaseGimImageSet(GimImageSet& set) {
  if (set.phase != GimLoadPhase::kReady) return false;
  set = {};
  return true;
}

GimOrder GimLayerOrder(const GimImageSet& set, std::size_t layer) {
  const auto index = static_cast<int>(layer);
  const bool scene = (set.layers.at(layer).placement.scale_and_order &
                      kGimSceneOrderFlag) != 0;
  return {scene, scene ? kSceneDepth - index : kFrontDepth - 2 * index};
}

void DrawGimTiles(GimDraws& draws, const GimLayer& layer) {
  Tiles(draws, layer, layer.placement.brightness, false);
}

ScreenRect SetGimFramebufferDrawArea() {
  return {0, 0, kGimScreenWidth, kGimScreenHeight};
}

namespace {
void ShadePicture(GimDraws& draws, ScreenRect area, std::uint8_t remaining) {
  auto under = SolidRectangle(area, remaining * kGray);
  under.material = {.gouraud = true,
                    .textured = true,
                    .dither = false,
                    .picture = PictureSample{Picture::kActive}};
  for (auto& corner : under.corners) {
    corner.u = static_cast<std::uint16_t>(corner.x);
    corner.v = static_cast<std::uint16_t>(corner.y);
  }
  draws.push_back(std::move(under));
}
}  // namespace

void DrawGimFramebufferFade(GimDraws& draws, const GimLayer& layer) {
  const auto level = layer.placement.brightness;
  if (level == kGimFullBrightness) {
    DrawGimTiles(draws, layer);
    return;
  }
  Tiles(draws, layer, level, true);
  ShadePicture(draws, SetGimFramebufferDrawArea(),
               static_cast<std::uint8_t>(kGimFullBrightness - level));
}

void DrawGimScanlineWipe(GimDraws& draws, const GimLayer& layer) {
  const auto scale = Scale(layer);
  if (scale == kGimUnitScale) {
    Tiles(draws, layer, kGimFullBrightness, false);
    return;
  }
  const bool right = layer.placement.brightness != 0;
  const bool opening = scale < kGimUnitScale;
  for (std::size_t y = 0; y < layer.wipe_widths.size(); ++y) {
    const int width =
        layer.wipe_widths.at(y) * (opening ? scale : scale - kGimUnitScale) >>
        kFixedShift;
    // Negative sine excursions wrap in the unsigned width table, then the
    // scaled edges narrow to signed halfwords before clipping.
    const int start = static_cast<std::int16_t>(
        right ? (opening ? kGimScreenWidth - width : 0)
              : (opening ? 0 : width));
    const int finish = static_cast<std::int16_t>(
        right ? (opening ? kGimScreenWidth : kGimScreenWidth - width)
              : (opening ? width : kGimScreenWidth));
    for (int col = 0; col < kWipeColumns; ++col) {
      const auto left = std::max(start, col * kGimTileWidth);
      const auto end = std::min(finish, (col + 1) * kGimTileWidth);
      if (left < end) {
        WipeSpan(draws, layer, Rect(left, static_cast<int>(y), end - left, 1));
      }
    }
  }
}

ScreenRect SetGimWorkspaceDrawArea(const GimLayer& layer) {
  const int height = layer.rows * kGimTileHeight;
  return Rect(0,
              layer.placement.offset_y + kGimScreenHeight / 2 - (height >> 1),
              layer.columns * kGimTileWidth, height);
}

void DrawGimCrossfade(GimDraws& draws, const GimLayer& layer) {
  if (layer.placement.brightness == kGimFullBrightness) {
    DrawGimTiles(draws, layer);
    return;
  }
  auto clip = SetGimWorkspaceDrawArea(layer);
  const auto first_line = clip.y - (clip.height & 1);
  // The original composition band is 256 lines high. Below that band the
  // wrapped, already cleared column leaves only the weighted destination.
  constexpr std::int16_t kBandHeight = 256;
  constexpr int kRounding = 7;
  if (clip.height > kBandHeight) {
    ShadePicture(
        draws,
        Rect(0, clip.y + kBandHeight, clip.width, clip.height - kBandHeight),
        static_cast<std::uint8_t>(kGimFullBrightness -
                                  layer.placement.brightness + kRounding));
    clip.height = kBandHeight;
  }
  auto material = layer.material;
  material.blend = BlendMode::kCrossfade;
  const auto tint = layer.placement.brightness * kGray;
  // An odd-height grid starts one line above its band. The uncovered last
  // line still passes through the same blend as an empty cell.
  if ((clip.height & 1) != 0) {
    auto last =
        SolidRectangle(Rect(0, clip.y + clip.height - 1, clip.width, 1), tint);
    last.material.solid_blend = BlendMode::kCrossfade;
    last.material.semi_transparent = true;
    draws.push_back(std::move(last));
  }
  for (std::size_t col = 0; col < layer.columns; ++col) {
    for (std::size_t row = 0; row < layer.rows; ++row) {
      const auto& cell = layer.cells.at(row * layer.columns + col);
      const int y = first_line + static_cast<int>(row) * kGimTileHeight;
      if (y >= clip.y + clip.height || y + kGimTileHeight <= 0) continue;
      const auto area = Rect(static_cast<int>(col) * kGimTileWidth, y,
                             kGimTileWidth, kGimTileHeight);
      auto draw = cell.empty
                      ? SolidRectangle(area, tint)
                      : TextureRectangle(material, area, Origin(layer, cell),
                                         tint, true);
      if (cell.empty) {
        draw.material.solid_blend = BlendMode::kCrossfade;
        draw.material.semi_transparent = true;
      }
      draw.clip = clip;
      draws.push_back(std::move(draw));
    }
  }
}

bool DrawGimLayer(GimDraws& draws, const GimImageSet& set, std::size_t layer) {
  if (!set.usable || layer >= set.layers.size()) return false;
  const auto& target = set.layers.at(layer);
  if (target.placement.brightness == 0 &&
      target.routine != GimDrawRoutine::kScanlineWipe) {
    return false;
  }
  const auto cells = std::size_t{target.columns} * target.rows;
  if (cells > Content::kGimMaxCompositionCells ||
      cells != target.cells.size() || (cells && !target.material.Validate())) {
    return false;
  }
  switch (target.routine) {
    case GimDrawRoutine::kTiles:
      DrawGimTiles(draws, target);
      break;
    case GimDrawRoutine::kFramebufferFade:
      DrawGimFramebufferFade(draws, target);
      break;
    case GimDrawRoutine::kScanlineWipe:
      DrawGimScanlineWipe(draws, target);
      break;
    case GimDrawRoutine::kCrossfade:
      DrawGimCrossfade(draws, target);
      break;
    default:
      return false;
  }
  return true;
}
}  // namespace VS::Render
