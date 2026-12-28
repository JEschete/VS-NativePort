#include "Render/RoomTextures.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "Content/NativeImage.hpp"

namespace VS::Render {
namespace {
constexpr auto kDepth = Content::ImageDepth::kIndexed4;
constexpr auto kPixels = Content::PixelsPerHalfword(kDepth);
constexpr auto kBits = Content::BitsPerPixel(kDepth);
constexpr auto kColors = Content::kRoomPaletteColors;
constexpr auto kWordColumns = 64;
constexpr auto kSlices = kClutColorCount / kColors;
constexpr auto kPaletteCount = kSlices * kRoomClutRowCount;
constexpr std::uint16_t kSwatchColumn = 384;
using Colors = std::array<ClutRowColors, kRoomClutRowCount>;

std::expected<std::shared_ptr<TextureInstance>, std::string> Decode(
    const Content::TimBlock& block) {
  auto image = std::make_shared<Content::NativeImage>();
  image->depth = kDepth;
  image->width = block.rect.width * kPixels;
  image->height = block.rect.height;
  image->indices.reserve(block.words.size() * kPixels);
  for (const auto word : block.words) {
    for (unsigned i = 0; i < kPixels; ++i) {
      image->indices.push_back(
          static_cast<std::uint8_t>((word >> (i * kBits)) & (kColors - 1)));
    }
  }
  image->palettes.resize(1, std::vector<std::uint16_t>(kColors));
  auto texture = TextureInstance::Create(std::move(image));
  if (!texture) return std::unexpected(texture.error());
  const auto rows = block.rect.x == kSwatchColumn ? kPaletteCount + 2 * kSlices
                                                  : kPaletteCount;
  auto reset = texture->ResetPalettes(rows);
  if (!reset) return std::unexpected(reset.error());
  return std::make_shared<TextureInstance>(std::move(*texture));
}

bool Holds(const Content::TimRect& rect, int x, int y,
           const Content::TimRect& extent) {
  return rect.x <= x && rect.y <= y &&
         x <= rect.x + rect.width - extent.width &&
         y <= rect.y + rect.height - extent.height;
}
}  // namespace

std::expected<RoomTextures, std::string> RoomTextures::Create(
    std::span<const Content::TimBlock> images) {
  RoomTextures result;
  Colors colors{};
  for (const auto& block : images) {
    const auto& r = block.rect;
    const auto id = static_cast<std::uint32_t>(result.images_.size());
    if (r.x < 0 || r.y < 0 || !r.width || !r.height ||
        block.words.size() != std::size_t{r.width} * r.height) {
      return std::unexpected(std::format("invalid room image {}", id));
    }
    result.images_.push_back({id, r});
    if (static_cast<unsigned>(r.x) < Content::kRoomPaletteFirstColumn) {
      if (r.x % kWordColumns + r.width > kWordColumns) {
        return std::unexpected(
            std::format("room image {} crosses a column", id));
      }
      auto texture = Decode(block);
      if (!texture) return std::unexpected(texture.error());
      result.textures_.push_back(std::move(*texture));
      continue;
    }
    result.textures_.push_back(nullptr);
    const auto first =
        static_cast<unsigned>(r.x) - Content::kRoomPaletteFirstColumn;
    if (first + r.width > kClutColorCount) {
      return std::unexpected(
          std::format("room palette {} exceeds its row", id));
    }
    for (std::size_t y = 0; y < r.height; ++y) {
      const auto line = static_cast<std::size_t>(r.y) + y;
      if (line < Content::kRoomPaletteFirstRow) continue;
      const auto row = line - Content::kRoomPaletteFirstRow;
      if (row >= colors.size()) continue;
      const auto words = std::span(block.words).subspan(y * r.width, r.width);
      std::ranges::copy(words,
                        std::span(colors.at(row)).subspan(first).begin());
    }
  }
  if (auto update = result.Refresh(colors); !update) {
    return std::unexpected(update.error());
  }
  return result;
}

std::expected<void, std::string> RoomTextures::Refresh(
    std::span<const ClutRowColors, kRoomClutRowCount> colors) {
  for (const auto& texture : textures_) {
    if (!texture) continue;
    for (std::size_t slot = 0; slot < kPaletteCount; ++slot) {
      const auto source = std::span(colors[slot / kSlices])
                              .subspan((slot % kSlices) * kColors, kColors);
      if (std::ranges::equal(texture->Image().palettes.at(slot), source) &&
          texture->ValidatePalette(slot)) {
        continue;
      }
      auto updated = texture->UpdatePalette(slot, 0, source);
      if (!updated) return std::unexpected(updated.error());
    }
  }
  return {};
}

std::expected<void, std::string> RoomTextures::BindSurface(
    DrawPolygon& polygon, Surface surface) const {
  // Both swatches are in the same zone image. The third animated row
  // supplies its second palette to the backdrop and its last to rain.
  constexpr std::uint16_t kBackdropPalette = 0x38B1;
  constexpr std::uint16_t kSplashPalette = 0x38BF;
  const bool splash = surface == Surface::kRainSplash;
  auto draw = polygon;
  draw.material.page.word = kSwatchColumn / kWordColumns;
  draw.material.palette.word = splash ? kSplashPalette : kBackdropPalette;
  if (auto bound = Bind(draw); !bound) {
    return bound;
  }
  if (splash && draw.material.native_texture) {
    draw.material.native_texture->blend = BlendMode::kAddQuarter;
  }
  polygon = std::move(draw);
  return {};
}

std::expected<NativeTextureMaterial, std::string> RoomTextures::BindGimmick(
    std::size_t slot, bool pulse,
    std::span<const std::uint16_t, Content::kRoomPaletteColors> colors) {
  if (slot >= kSlices) return std::unexpected("invalid gimmick slot");
  const auto found = std::ranges::find_if(images_, [](const auto& source) {
    return source.rect.x == kSwatchColumn && source.rect.y == 0;
  });
  if (found == images_.end()) {
    return std::unexpected("no gimmick image in this zone");
  }
  const auto& texture = textures_.at(found->index);
  const auto row = kPaletteCount + 2 * slot + (pulse ? 1U : 0U);
  if (auto updated = texture->UpdatePalette(row, 0, colors); !updated) {
    return std::unexpected(updated.error());
  }
  return NativeTextureMaterial{texture, static_cast<std::uint32_t>(row)};
}

std::expected<void, std::string> RoomTextures::Bind(
    DrawPolygon& polygon) const {
  if (!polygon.HasValidCornerCount() || !polygon.material.textured ||
      polygon.material.native_texture) {
    return std::unexpected("expected an unbound textured room polygon");
  }
  auto corners = std::span(polygon.corners).first(polygon.corner_count);
  Content::RoomPolygon source;
  source.texture_page = polygon.material.page.word;
  source.clut = polygon.material.palette.word;
  for (std::size_t i = 0; i < corners.size(); ++i) {
    const auto& corner = corners[i];
    if (corner.u > UINT8_MAX || corner.v > UINT8_MAX) {
      return std::unexpected("room material needs byte texture coordinates");
    }
    source.uvs.at(i) = {static_cast<std::uint8_t>(corner.u),
                        static_cast<std::uint8_t>(corner.v)};
  }
  const auto kind = corners.size() == kDrawTriangleCorners
                        ? Content::RoomPolygonKind::kTriangle
                        : Content::RoomPolygonKind::kQuad;
  auto binding = Content::BindRoomPolygon(source, kind, images_);
  if (!binding) return std::unexpected(binding.error());
  if (!binding->image) {
    return std::unexpected("no converted zone image covers the room texels");
  }
  const auto row =
      Content::RoomClutRow(source.clut) - Content::kRoomPaletteFirstRow;
  const auto first =
      Content::RoomClutColumn(source.clut) - Content::kRoomPaletteFirstColumn;
  if (row >= kRoomClutRowCount || first >= kClutColorCount) {
    return std::unexpected("room palette outside the animated colors");
  }
  NativeTextureMaterial material{
      textures_.at(*binding->image),
      static_cast<std::uint32_t>(row * kSlices + first / kColors),
      static_cast<BlendMode>(Content::RoomBlendOf(source.texture_page))};
  if (auto valid = material.Validate(); !valid) {
    return std::unexpected(valid.error());
  }
  const auto& rect = images_.at(*binding->image).rect;
  const auto left = static_cast<unsigned>(rect.x % kWordColumns) * kPixels;
  for (auto& corner : corners) {
    corner.u = static_cast<std::uint8_t>(corner.u - left);
    corner.v = static_cast<std::uint8_t>(corner.v - rect.y);
  }
  polygon.material.page = {};
  polygon.material.palette = {};
  polygon.material.native_texture = std::move(material);
  return {};
}

std::expected<void, std::string> RoomTextures::Copy(Content::TimRect source,
                                                    int x, int y) {
  if (!source.width || !source.height) {
    return std::unexpected("empty room texture copy");
  }
  const auto find = [&](int left, int top) {
    return std::ranges::find_if(images_, [&](const auto& image) {
      return textures_.at(image.index) && Holds(image.rect, left, top, source);
    });
  };
  const auto from = find(source.x, source.y);
  const auto to = find(x, y);
  if (from == images_.end() || to == images_.end()) {
    return std::unexpected("room texture copy outside the zone images");
  }
  const auto& input = textures_.at(from->index);
  return textures_.at(to->index)->CopyPixels(
      {.source = {input, &input->Image()},
       .source_x = static_cast<unsigned>(source.x - from->rect.x) * kPixels,
       .source_y = static_cast<unsigned>(source.y - from->rect.y),
       .width = source.width * kPixels,
       .height = source.height,
       .target_x = static_cast<unsigned>(x - to->rect.x) * kPixels,
       .target_y = static_cast<unsigned>(y - to->rect.y)});
}
}  // namespace VS::Render
