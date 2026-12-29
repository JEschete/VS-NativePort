#include "Render/InterfaceArt.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "Content/NativeImage.hpp"
#include "Content/SystemImages.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/GameFont.hpp"
#include "Render/TextureInstance.hpp"

namespace VS::Render {
namespace {
constexpr unsigned kChannelBits = 8;
constexpr unsigned kHalfBits = 16;
constexpr unsigned kWidthMask = 0x3FF;
constexpr unsigned kHeightMask = 0x1FF;
constexpr unsigned kTranslucent = 0x100;
constexpr std::size_t kBankRows = 16;
constexpr std::uint32_t kNeutral = 0x010101;

ScreenRect Area(const InterfaceSprite& sprite) {
  const auto xy = static_cast<std::uint32_t>(sprite.packed_position);
  const auto size = static_cast<std::uint32_t>(sprite.packed_size);
  // Screen origins use the signed field coordinate, not their unclipped
  // halfwords. Width and height extend from that origin without wrapping.
  const auto position = [](std::uint32_t value) {
    return static_cast<std::int16_t>(
        ScreenCoordinate(Core::Math::WrapSigned16(value)));
  };
  return {position(xy), position(xy >> kHalfBits),
          static_cast<std::int16_t>(size & kWidthMask),
          static_cast<std::int16_t>((size >> kHalfBits) & kHeightMask)};
}
}  // namespace

std::expected<InterfaceArt, std::string> InterfaceArt::Create(
    const Content::BattleImages& images) {
  using enum Content::SystemImage;
  std::vector<std::vector<std::uint16_t>> colors;
  for (const auto role : {kPrimaryFont, kSecondaryFont, kDebugFont}) {
    const auto& font = images.Get(role);
    if (font.depth != Content::ImageDepth::kIndexed4 ||
        font.palettes.size() != kBankRows ||
        font.PaletteEntries() != Content::PaletteCapacity(font.depth)) {
      return std::unexpected("incomplete interface color bank");
    }
    colors.insert(colors.end(), font.palettes.begin(), font.palettes.end());
  }
  InterfaceArt art;
  constexpr std::array kSheets{kHud, kMenu, kPrimaryFont, kMenu};
  static_assert(kSheets.size() == kSheetCount);
  for (std::size_t i = 0; i < kSheets.size(); ++i) {
    auto sheet =
        std::make_shared<Content::NativeImage>(images.Get(kSheets.at(i)));
    if (sheet->depth != Content::ImageDepth::kIndexed4) {
      return std::unexpected("expected four-bit interface artwork");
    }
    if (i == std::to_underlying(InterfaceSheet::kDialogFrame)) {
      // The frame repeats after interpolation, not at the triangle corners.
      constexpr unsigned kPattern = 64;
      constexpr unsigned kExtent = 256;
      if (sheet->width < kPattern || sheet->height < kPattern ||
          sheet->indices.size() != std::size_t{sheet->width} * sheet->height) {
        return std::unexpected("incomplete dialogue frame tile");
      }
      const auto& source = images.Get(kMenu);
      sheet->width = sheet->height = kExtent;
      sheet->indices.resize(std::size_t{kExtent} * kExtent);
      for (std::size_t y = 0; y < kExtent; ++y) {
        for (std::size_t x = 0; x < kExtent; ++x) {
          sheet->indices.at(y * kExtent + x) =
              source.indices.at((y % kPattern) * source.width + x % kPattern);
        }
      }
    }
    sheet->palettes = colors;
    auto texture = TextureInstance::Create(std::move(sheet));
    if (!texture) return std::unexpected(texture.error());
    art.sheets_.at(i) = std::make_shared<TextureInstance>(*std::move(texture));
  }
  return art;
}

void TintRectangle(DrawPolygon& draw, std::uint32_t color) {
  for (auto& corner : draw.corners) {
    corner.red = static_cast<std::uint8_t>(color);
    corner.green = static_cast<std::uint8_t>(color >> kChannelBits);
    corner.blue = static_cast<std::uint8_t>(color >> kHalfBits);
  }
}

DrawPolygon SolidRectangle(ScreenRect area, std::uint32_t color) {
  const auto right = static_cast<std::int16_t>(area.x + area.width);
  const auto bottom = static_cast<std::int16_t>(area.y + area.height);
  DrawPolygon quad{
      .material = {.solid_blend = BlendMode::kAverage, .dither = false},
      .corner_count = kDrawQuadCorners,
      .corners = {{{area.x, area.y},
                   {right, area.y},
                   {area.x, bottom},
                   {right, bottom}}}};
  TintRectangle(quad, color);
  return quad;
}

NativeTextureMaterial InterfaceArt::Material(InterfaceSheet sheet,
                                             InterfacePalette palette,
                                             BlendMode blend) const {
  const auto& texture = sheets_.at(std::to_underlying(sheet));
  if (!texture) throw std::logic_error("interface artwork is not bound");
  return {texture, std::to_underlying(palette), blend};
}

DrawPolygon InterfaceArt::Sprite(InterfaceSample sample,
                                 const InterfaceSprite& geometry) const {
  const auto brightness =
      static_cast<std::uint32_t>(geometry.brightness_transparency);
  return Rectangle(sample, Area(geometry), (brightness & UINT8_MAX) * kNeutral,
                   (brightness & kTranslucent) != 0);
}

DrawPolygon InterfaceArt::Rectangle(InterfaceSample sample, ScreenRect area,
                                    std::uint32_t tint,
                                    bool translucent) const {
  return TextureRectangle(
      Material(sample.sheet, sample.palette, sample.blend), area,
      {static_cast<std::uint8_t>(sample.uv),
       static_cast<std::uint8_t>(sample.uv >> kChannelBits)},
      tint, translucent);
}

DrawPolygon TextureRectangle(NativeTextureMaterial material, ScreenRect area,
                             ImageOrigin source, std::uint32_t tint,
                             bool translucent) {
  auto quad = SolidRectangle(area, tint);
  quad.material = {.textured = true,
                   .semi_transparent = translucent,
                   .native_texture = std::move(material),
                   .dither = false};
  const auto [left, top] = source;
  for (std::size_t i = 0; i < quad.corners.size(); ++i) {
    auto& corner = quad.corners.at(i);
    corner.u = static_cast<std::uint16_t>(left + ((i & 1) ? area.width : 0));
    corner.v = static_cast<std::uint16_t>(top + ((i & 2) ? area.height : 0));
  }
  return quad;
}
bool SubmitCompactText(const InterfaceArt& art, OverlayLayer layer,
                       const Content::CompactFont& font, std::string_view text,
                       std::int32_t position, std::uint32_t color) {
  const auto glyphs = LayoutCompactText(font, text, position);
  std::vector<DrawPolygon> draws;
  draws.reserve(glyphs.size());
  for (auto glyph = glyphs.rbegin(); glyph != glyphs.rend(); ++glyph) {
    auto& draw = draws.emplace_back(
        art.Sprite({.palette = InterfacePalette::kCompact, .uv = glyph->uv},
                   glyph->sprite));
    TintRectangle(draw, color);
  }
  return draws.empty() || SubmitFieldOverlay(layer, draws);
}
}  // namespace VS::Render
