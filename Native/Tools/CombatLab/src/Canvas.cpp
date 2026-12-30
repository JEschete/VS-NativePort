#include "CombatLab/Canvas.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <stdexcept>
#include <utility>

#include "Content/NativeImage.hpp"

namespace VS::combat_lab {
namespace {
constexpr std::uint32_t kBackground = 0xFF211D19;
constexpr std::uint32_t kBorder = 0xFF897C61;
constexpr int kBorderInset = 8;
constexpr int kBorderThickness = 2;
constexpr int kGlyphHeight = 10;
constexpr int kGlyphAtlasTop = 76;
constexpr int kFontWidth = 256;
constexpr int kFontMinimumHeight = kGlyphAtlasTop + 2 * kGlyphHeight;
constexpr int kDefaultAdvance = 4;
constexpr int kColorChannels = 3;
constexpr int kColorBits = 5;
constexpr int kColorMask = 31;
constexpr int kByteBits = 8;
constexpr int kByteMask = 255;
constexpr std::uint32_t kAlphaMask = 0xFF000000;

Content::CompactFontAsset ReadSystemFont() {
  auto font = Content::LoadLiveCompactFont();
  if (!font) throw std::runtime_error(font.error());
  return std::move(*font);
}

std::uint32_t TintFontColor(std::uint16_t shade, std::uint32_t color) {
  std::uint32_t result = color & kAlphaMask;
  for (int channel = 0; channel < kColorChannels; ++channel) {
    const auto intensity = (shade >> (channel * kColorBits)) & kColorMask;
    const auto tint = (color >> (channel * kByteBits)) & kByteMask;
    result |= ((intensity * tint) / kColorMask) << (channel * kByteBits);
  }
  return result;
}
}  // namespace

LabPresentation LabPresentation::Select(
    bool encounter, bool help,
    const std::optional<Render::NativePresentation>& native, bool inspecting) {
  if (help) return {LabView::kHelp};
  if (!encounter) return {LabView::kEditor};
  if (!native || !native->enabled) return {LabView::kClear};
  return {inspecting ? LabView::kInspector : LabView::kNative, native->target};
}

Render::Presentation LabPresentation::Present(
    Render::Device& gpu, const std::uint32_t* canvas) const {
  if (view == LabView::kNative) {
    return Render::RequirePresentation(gpu.PresentNative(target));
  }
  if (view == LabView::kClear) {
    return Render::RequirePresentation(gpu.PresentClear({}));
  }
  return Render::RequirePresentation(
      gpu.PresentImage(canvas, Canvas::kWidth, Canvas::kHeight));
}

Canvas::Canvas() : Canvas(ReadSystemFont()) {}

Canvas::Canvas(Content::CompactFontAsset asset)
    : pixels_(std::size_t{kWidth} * kHeight), metrics_(asset.metrics) {
  auto& font = asset.atlas;
  if (auto valid = Content::ValidateImage(font); !valid) {
    throw std::runtime_error(valid.error());
  }
  if (font.depth != Content::ImageDepth::kIndexed4 ||
      font.width != kFontWidth || font.height < kFontMinimumHeight ||
      font.palettes.size() != 1 ||
      font.PaletteEntries() != kFontPaletteColors) {
    throw std::runtime_error("invalid compact HUD font or palette");
  }
  font_width_ = static_cast<int>(font.width);
  font_height_ = static_cast<int>(font.height);
  for (const auto& glyph : metrics_.glyphs) {
    if (glyph.advance == 0) continue;
    if (glyph.advance < 0 || glyph.x < 0 || glyph.y < 0 || glyph.width < 1 ||
        glyph.height < 1 || glyph.width > font_width_ - glyph.x ||
        glyph.height > font_height_ - glyph.y) {
      throw std::runtime_error("invalid compact HUD glyph");
    }
  }
  font_ = std::move(font.indices);
  std::ranges::copy(font.palettes.front(), font_palette_.begin());
}

void Canvas::Clear() {
  std::ranges::fill(pixels_, kBackground);
  Rectangle(kBorderInset, kBorderInset, kWidth - 2 * kBorderInset,
            kBorderThickness, kBorder);
  Rectangle(kBorderInset, kHeight - kBorderInset - kBorderThickness,
            kWidth - 2 * kBorderInset, kBorderThickness, kBorder);
}

void Canvas::Rectangle(int x, int y, int width, int height,
                       std::uint32_t color) {
  const int left = std::clamp(x, 0, kWidth);
  const int top = std::clamp(y, 0, kHeight);
  const int right = std::clamp(x + width, 0, kWidth);
  const int bottom = std::clamp(y + height, 0, kHeight);
  for (int row = top; row < bottom; ++row) {
    const auto offset = static_cast<std::ptrdiff_t>(row) * kWidth;
    std::fill(pixels_.begin() + offset + left, pixels_.begin() + offset + right,
              color);
  }
}

void Canvas::Text(int x, int y, std::string_view text, std::uint32_t color) {
  // The atlas and tables are the production compact font, not a substitute.
  // Provenance: BATTLE/5BF94.c:1345, vs_battle_renderTextRawColor.
  for (const unsigned char character : text) {
    const int upper = std::toupper(character);
    const int index = upper >= ' ' && upper <= 'Z' ? upper - ' ' : '?' - ' ';
    const auto& glyph = metrics_.glyphs.at(static_cast<std::size_t>(index));
    // Combat Lab uses the baseline rows of the star, not its raised cap.
    const int top = upper == '*' && glyph.height > kGlyphHeight ? 1 : 0;
    const int height = glyph.visible && glyph.advance ? glyph.height - top : 0;
    for (int row = 0; row < height; ++row) {
      for (int column = 0; column < glyph.width; ++column) {
        const auto pixel =
            font_[(glyph.y + top + row) * font_width_ + glyph.x + column];
        const auto shade = font_palette_[pixel];
        if (shade != 0) {
          Rectangle(x + column, y + row, 1, 1, TintFontColor(shade, color));
        }
      }
    }
    x += glyph.advance == 0 ? kDefaultAdvance : glyph.advance;
    if (x >= kWidth) break;
  }
}

void Canvas::Image(std::span<const std::uint32_t> pixels, int source_width,
                   int source_height, const CanvasImageRect& target) {
  if (source_width <= 0 || source_height <= 0 || target.width <= 0 ||
      target.height <= 0 ||
      pixels.size() != static_cast<std::size_t>(source_width) * source_height) {
    throw std::invalid_argument("invalid canvas image dimensions");
  }
  for (int row = 0; row < kHeight; ++row) {
    const auto dy = std::int64_t{row} - target.y;
    if (dy < 0 || dy >= target.height) continue;
    const auto source_row =
        static_cast<std::size_t>(dy * source_height / target.height);
    for (int column = 0; column < kWidth; ++column) {
      const auto dx = std::int64_t{column} - target.x;
      if (dx < 0 || dx >= target.width) continue;
      const auto source_column =
          static_cast<std::size_t>(dx * source_width / target.width);
      pixels_[static_cast<std::size_t>(row) * kWidth + column] =
          pixels[source_row * source_width + source_column];
    }
  }
}

}  // namespace VS::combat_lab
