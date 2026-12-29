#include "Render/NativeTextDraw.hpp"

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Render/TextureInstance.hpp"
#include "Render/UiTexturedQuads.hpp"

namespace VS::Render {
namespace {
constexpr int kPaletteBaseX = 832, kPaletteY = 222, kPaletteBaseSlot = 4;
constexpr std::uint16_t kPage = 0x2D;
constexpr int kAtlasWidth = 256, kAtlasHeight = 220;
constexpr int kPaletteColors = 16, kLastTexel = 255;
constexpr std::uint8_t kPaletteSlotCount = 4;
constexpr int kScreenWidth = 320, kScreenHeight = 224;

template <typename Emit>
std::expected<void, std::string> PlaceGlyphs(
    std::span<const NativeTextDraw> draws, const Content::NativeImage& atlas,
    Emit emit) {
  if (atlas.width > kAtlasWidth || atlas.height > kAtlasHeight ||
      atlas.depth != Content::ImageDepth::kIndexed4 || atlas.palettes.empty() ||
      atlas.PaletteEntries() != kPaletteColors) {
    return std::unexpected(
        "native text backend: atlas exceeds save-page binding");
  }
  for (const auto& draw : draws) {
    if (draw.layout == nullptr) {
      return std::unexpected("native text backend: missing layout");
    }
    for (const auto& glyph : draw.layout->glyphs) {
      const auto& source = glyph.source;
      const double left = draw.x + glyph.x, top = draw.y + glyph.y;
      const double right = left + glyph.width, bottom = top + glyph.height;
      if (!std::isfinite(left) || !std::isfinite(top) ||
          !std::isfinite(right) || !std::isfinite(bottom) ||
          glyph.palette >= kPaletteSlotCount ||
          glyph.palette >= atlas.palettes.size() ||
          (!draw.clip_to_viewport &&
           (left < 0 || top < 0 || right > kScreenWidth ||
            bottom > kScreenHeight)) ||
          left < INT16_MIN || top < INT16_MIN || right > INT16_MAX ||
          bottom > INT16_MAX || right <= left || bottom <= top ||
          source.x < 0 || source.y < 0 || source.width <= 0 ||
          source.height <= 0 ||
          static_cast<std::int64_t>(source.x) + source.width > atlas.width ||
          static_cast<std::int64_t>(source.y) + source.height > atlas.height ||
          static_cast<std::int64_t>(source.x) + source.width > kLastTexel ||
          static_cast<std::int64_t>(source.y) + source.height > kLastTexel) {
        return std::unexpected(
            "native text backend: glyph rectangle out of bounds");
      }
      emit(glyph,
           ScreenVertex{static_cast<std::int16_t>(std::lround(left)),
                        static_cast<std::int16_t>(std::lround(top))},
           ScreenVertex{static_cast<std::int16_t>(std::lround(right)),
                        static_cast<std::int16_t>(std::lround(bottom))});
    }
  }
  return {};
}

}  // namespace

std::expected<void, std::string> DrawNativeText(
    ImmediatePacketTarget& target, std::span<const NativeTextDraw> draws,
    const Content::NativeImage& atlas) {
  if (auto valid = Content::ValidateImage(atlas); !valid) {
    return std::unexpected(valid.error());
  }
  std::vector<UiTexturedQuadPacket> packets;
  auto result = PlaceGlyphs(
      draws, atlas,
      [&](const PlacedTextGlyph& glyph, ScreenVertex first, ScreenVertex last) {
        const auto& source = glyph.source;
        const int palette_x =
            kPaletteBaseX + (kPaletteBaseSlot + glyph.palette) * kPaletteColors;
        const auto palette =
            static_cast<std::uint16_t>((kPaletteY << 6) | (palette_x >> 4));
        const UiTexturedQuad quad{
            .top_left = first,
            .bottom_right = last,
            .texture = {static_cast<std::uint8_t>(source.x),
                        static_cast<std::uint8_t>(source.y),
                        static_cast<std::uint8_t>(source.width),
                        static_cast<std::uint8_t>(source.height), kPage,
                        palette},
            .translucent = true};
        packets.push_back(BuildUiTexturedQuadPacket(quad, {}, kPacketLinkMask));
      });
  if (!result) return result;
  for (const auto& packet : packets) target.Submit(packet);
  return {};
}

std::expected<std::vector<DrawPolygon>, std::string> NativeTextGeometry(
    std::span<const NativeTextDraw> draws,
    const std::shared_ptr<const TextureInstance>& atlas) {
  if (!atlas) return std::unexpected("native text backend: missing atlas");
  std::vector<DrawPolygon> quads;
  auto result = PlaceGlyphs(
      draws, atlas->Image(),
      [&](const PlacedTextGlyph& glyph, ScreenVertex first, ScreenVertex last) {
        const auto& source = glyph.source;
        const auto u = static_cast<std::uint16_t>(source.x);
        const auto v = static_cast<std::uint16_t>(source.y);
        const auto right = static_cast<std::uint16_t>(source.x + source.width);
        const auto bottom =
            static_cast<std::uint16_t>(source.y + source.height);
        quads.push_back(
            {.material = {.textured = true,
                          .semi_transparent = true,
                          .raw_texture = true,
                          .native_texture =
                              NativeTextureMaterial{atlas, glyph.palette,
                                                    BlendMode::kAdd},
                          .dither = false},
             .corner_count = kDrawQuadCorners,
             .corners = {
                 {{.x = first.x, .y = first.y, .u = u, .v = v},
                  {.x = last.x, .y = first.y, .u = right, .v = v},
                  {.x = first.x, .y = last.y, .u = u, .v = bottom},
                  {.x = last.x, .y = last.y, .u = right, .v = bottom}}}});
      });
  if (!result) return std::unexpected(result.error());
  return quads;
}

}  // namespace VS::Render
