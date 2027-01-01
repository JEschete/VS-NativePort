#include "Render/InterfaceArt.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "Content/CompactFont.hpp"
#include "Content/NativeImage.hpp"
#include "Content/SystemImages.hpp"
#include "Content/VariableFont.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Input/Pad.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/GameFont.hpp"
#include "Render/GameFontLive.hpp"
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

namespace {
constexpr std::size_t kFaces = 4;
constexpr std::size_t kFirstFace = 0xAE;
constexpr std::size_t kCell = kVariableFontCellSize;
constexpr std::size_t kBadge = 16;
using Input::Action;
constexpr std::array kButtons{
    Action::kTriangle, Action::kSquare, Action::kCircle,
    Action::kCross,    Action::kL1,     Action::kR1,
    Action::kL2,       Action::kR2,     Action::kStart,
};
using PromptCell = std::array<std::uint8_t, kCell * kCell>;

std::size_t GlyphOffset(std::size_t glyph, std::size_t pitch) {
  return (glyph / kVariableFontGlyphsPerRow * pitch +
          glyph % kVariableFontGlyphsPerRow) *
         kCell;
}

// Face-button art and shoulder art occupy successive rows; Start is separate.
std::size_t BadgeOffset(std::size_t index, std::size_t pitch) {
  constexpr std::size_t kStartX = 176, kStartY = 112, kButtonY = 128;
  if (kButtons.at(index) == Action::kStart) return kStartY * pitch + kStartX;
  return (kButtonY + index / kFaces * kBadge) * pitch + index % kFaces * kBadge;
}

PromptCell KeyCell(const Content::NativeImage& font, std::string_view key) {
  constexpr std::size_t kAdvance = 6, kMaxLetters = 3;
  if (key.empty() || key.size() > kMaxLetters) {
    throw std::logic_error("Invalid button prompt width");
  }
  constexpr auto kNarrow = kCell / kMaxLetters;
  const auto width = key.size() == kMaxLetters ? kNarrow : kAdvance;
  auto left = (kCell - width * key.size()) / 2;
  PromptCell pixels{};
  for (const char letter : key) {
    const auto glyph = Content::VariableFontCell(std::string_view(&letter, 1));
    if (!glyph) throw std::logic_error("Unsupported button prompt glyph");
    const auto offset = GlyphOffset(*glyph, font.width);
    for (std::size_t y = 0; y < kCell; ++y) {
      for (std::size_t x = 0; x < width; ++x) {
        const auto u =
            width == kAdvance ? x : (x * kAdvance + kNarrow / 2) / kNarrow;
        pixels.at(y * kCell + left + x) =
            font.indices.at(offset + y * font.width + u);
      }
    }
    left += width;
  }
  return pixels;
}

// The shortcut diamonds have only nine pixels of vertical separation. Use
// the wider HUD capitals for single keys and the text cells for abbreviations.
void PaintKey(Content::NativeImage& badges, std::size_t center,
              const PromptCell& pixels, std::string_view key) {
  constexpr std::array<std::size_t, 7> kRows{3, 4, 5, 6, 7, 8, 10};
  constexpr std::array<std::uint8_t, 16> kInk{1, 1,  1,  1,  2,  3,  5,  6,
                                              8, 10, 10, 12, 12, 12, 12, 12};
  constexpr std::uint8_t kHighlight = 8, kShadow = 1;
  const auto* font = LiveCompactFont();
  const auto* letter =
      font && key.size() == 1 && key.front() >= 'A' && key.front() <= 'Z'
          ? &font->glyphs.at(key.front() - ' ')
          : nullptr;
  constexpr int kTop = 2;
  if (letter && (!letter->visible || letter->width <= 0 ||
                 letter->height < kTop + static_cast<int>(kRows.size()))) {
    letter = nullptr;
  }
  const auto width =
      letter ? std::min(kCell, static_cast<std::size_t>(letter->width))
      : key.size() == 1 ? kCell / 2
                        : kCell;
  const auto start =
      center - (kRows.size() / 2 + 1) * badges.width - width / 2 - 1;
  for (std::size_t y = 0; y < kRows.size() + 2; ++y) {
    for (std::size_t x = 0; x < width + 2; ++x) {
      auto value = x == 0 || y == 0 ? kHighlight : kShadow;
      if (y > 0 && y <= kRows.size() && x > 0 && x <= width) {
        const auto ink =
            letter
                ? badges.indices.at((letter->y + kTop + y - 1) * badges.width +
                                    letter->x + x - 1)
                : pixels.at(kRows.at(y - 1) * kCell + (kCell - width) / 2 + x -
                            1);
        value = kInk.at(ink);
      }
      badges.indices.at(start + y * badges.width + x) = value;
    }
  }
}

void PaintDirections(Content::NativeImage& badges,
                     const Content::NativeImage& glyphs) {
  constexpr std::array kDirections{Action::kUp, Action::kLeft, Action::kRight,
                                   Action::kDown};
  if (std::ranges::all_of(kDirections, [](Action action) {
        return Input::PromptName(action) == Input::ActionName(action);
      })) {
    return;
  }
  constexpr std::size_t kU = 184, kV = 160, kSize = 30;
  constexpr std::array<ImageOrigin, 4> kCenters{
      {{15, 5}, {7, 14}, {23, 14}, {15, 23}}};
  const auto start = kV * badges.width + kU;
  for (std::size_t y = 0; y < kSize; ++y) {
    std::fill_n(&badges.indices.at(start + y * badges.width), kSize, 0);
  }
  for (std::size_t i = 0; i < kDirections.size(); ++i) {
    const auto key = Input::CompactPrompt(kDirections.at(i));
    const auto center = kCenters.at(i);
    PaintKey(badges, start + std::size_t{center.v} * badges.width + center.u,
             KeyCell(glyphs, key), key);
  }
}

void PaintBadge(Content::NativeImage& badges, const Content::NativeImage& hud,
                std::size_t index, std::size_t source, const PromptCell& pixels,
                std::string_view label) {
  const auto dest = BadgeOffset(index, hud.width);
  const bool key = source == kButtons.size();
  const auto from = key ? 0 : BadgeOffset(source, hud.width);
  for (std::size_t y = 0; y < kBadge; ++y) {
    for (std::size_t x = 0; x < kBadge; ++x) {
      const auto offset = y * hud.width + x;
      badges.indices.at(dest + offset) =
          key ? 0 : hud.indices.at(from + offset);
    }
  }
  if (key) {
    PaintKey(badges, dest + (hud.width + 1) * (kBadge / 2), pixels, label);
  }
}

std::shared_ptr<const TextureInstance> PromptSheet(Content::NativeImage image) {
  auto texture = TextureInstance::Create(
      std::make_shared<Content::NativeImage>(std::move(image)));
  if (!texture) throw std::runtime_error(texture.error());
  return std::make_shared<TextureInstance>(*std::move(texture));
}
}  // namespace

void InterfaceArt::ApplyDevicePrompts(Content::NativeImage& glyphs) {
  auto& sheet = sheets_.at(std::to_underlying(InterfaceSheet::kVariable));
  const auto& artwork = sheets_.at(std::to_underlying(InterfaceSheet::kHud));
  constexpr auto kRows = kVariableFontGlyphCount / kVariableFontGlyphsPerRow;
  constexpr std::size_t kHudWidth = 214, kHudHeight = 190;
  if (!sheet || !artwork || glyphs.width < kVariableFontGlyphsPerRow * kCell ||
      glyphs.height < kRows * kCell || artwork->Image().width < kHudWidth ||
      artwork->Image().height < kHudHeight ||
      glyphs.indices.size() != std::size_t{glyphs.width} * glyphs.height) {
    throw std::logic_error("Incomplete prompt artwork");
  }
  const auto& hud = artwork->Image();
  auto badges = hud;
  PaintDirections(badges, glyphs);
  const auto original = glyphs.indices;
  for (std::size_t index = 0; index < kButtons.size(); ++index) {
    const auto action = kButtons.at(index);
    const auto name = Input::PromptName(action);
    const auto symbol = std::ranges::find(kButtons, name, Input::ActionName);
    const auto source = static_cast<std::size_t>(symbol - kButtons.begin());
    const auto key = Input::CompactPrompt(action);
    auto pixels = KeyCell(glyphs, key);
    PaintBadge(badges, hud, index, source, pixels, key);
    if (index >= kFaces) continue;
    if (source < kFaces) {
      const auto offset = GlyphOffset(kFirstFace + source, glyphs.width);
      for (std::size_t y = 0; y < kCell; ++y) {
        std::copy_n(&original.at(offset + y * glyphs.width), kCell,
                    &pixels.at(y * kCell));
      }
    }
    for (const auto bank : {0U, kVariableFontGlyphsPerTable}) {
      const auto dest = GlyphOffset(bank + kFirstFace + index, glyphs.width);
      for (std::size_t y = 0; y < kCell; ++y) {
        std::copy_n(&pixels.at(y * kCell), kCell,
                    &glyphs.indices.at(dest + y * glyphs.width));
      }
    }
  }
  auto copy = glyphs;
  copy.palettes = sheet->Image().palettes;
  sheet = PromptSheet(std::move(copy));
  badges_ = PromptSheet(std::move(badges));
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
  const auto& texture = badges_ && sheet == InterfaceSheet::kHud &&
                                palette == InterfacePalette::kBadge
                            ? badges_
                            : sheets_.at(std::to_underlying(sheet));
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
                       std::int32_t position, std::uint32_t color,
                       float scale) {
  const auto glyphs = LayoutCompactText(font, text, position);
  std::vector<DrawPolygon> draws;
  draws.reserve(glyphs.size());
  for (auto glyph = glyphs.rbegin(); glyph != glyphs.rend(); ++glyph) {
    auto& draw = draws.emplace_back(
        art.Sprite({.palette = InterfacePalette::kCompact, .uv = glyph->uv},
                   glyph->sprite));
    TintRectangle(draw, color);
    if (scale != 1.0f) {
      constexpr int kShift = 16;
      const int x = static_cast<std::int16_t>(position);
      const int y = position >> kShift;
      draw.fitted_sprite = true;
      for (std::size_t i = 0; i < draw.corner_count; ++i) {
        const auto& point = draw.corners.at(i);
        draw.projection.at(i) = {static_cast<float>(point.x - x) * (scale - 1),
                                 static_cast<float>(point.y - y) * (scale - 1)};
      }
    }
  }
  return draws.empty() || SubmitFieldOverlay(layer, draws);
}
}  // namespace VS::Render
