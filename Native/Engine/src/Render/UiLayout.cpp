// Hand-maintained (tools/port/owned.csv).
#include "Render/UiLayout.hpp"

#include <vector>

#include "Core/Math/ScalarMath.hpp"

namespace VS::Render {
namespace {
constexpr std::uint32_t kNibbleMask = 0xF;
constexpr int kNibbleBits = 4;

// Glyph sizes (w | h << 16) by font, packed a nibble apart; the shift uses
// only its low five bits, as srav does.
constexpr std::uint32_t kGlyphSizes = 0x05CA0576;
constexpr std::uint32_t kGlyphSizeMask = 0xF000F;
constexpr std::uint32_t kGlyphSizeShift = 4;
constexpr std::uint32_t kShiftAmountMask = 31;
constexpr std::uint32_t kGlyphFontRowFlag = 2;
constexpr int kSeparatorFont = 2;
constexpr std::int32_t kGlyphUBase = 64;
constexpr std::int32_t kGlyphWidthBase = 3;
constexpr std::int32_t kGlyphUOffset = 192;
constexpr std::int32_t kDigitAdvance = 5;

constexpr std::uint32_t kGaugeLength = 0x40;
constexpr int kGaugeShift = 6;
constexpr std::uint32_t kGaugeRedFull = 0xFF;
constexpr std::uint32_t kGaugeGreenFull = 0xF0;
constexpr std::uint32_t kGaugeBlueFull = 0x9E;
constexpr int kGreenShift = 8;
constexpr int kBlueShift = 16;
constexpr std::uint32_t kByteMask = 0xFF;

constexpr int kBlendChannels = 3;
constexpr std::uint32_t kBlendSteps = 8;
constexpr int kBlendShift = 10;
constexpr int kBlendChannelShift = 16;
constexpr int kBlendStepShift = 3;

constexpr int kHalfwordBits = 16;
constexpr std::uint32_t kLowHalfMask = 0xFFFF;
constexpr std::uint16_t kGlyphTexture = 0x0B20;
constexpr std::uint32_t kGaugeFrameColor = 0x60402800;
constexpr std::uint32_t kGaugeFrameSize = 0x50042;
constexpr std::uint32_t kGaugeBarOffset = 0x10001;
constexpr std::uint32_t kGaugeBarHeight = 0x30000;
std::uint32_t GaugeChannel(std::uint32_t full, std::uint32_t base,
                           std::uint32_t fill) {
  return (fill * full + base * (kGaugeLength - fill)) >> kGaugeShift;
}
}  // namespace

NumericSprite LayoutNumericGlyph(const NumericGlyph& glyph) {
  using Core::Math::WrappingAdd;
  using Core::Math::WrappingMultiply;
  using Core::Math::WrappingSubtract;
  const auto font = static_cast<std::uint32_t>(glyph.font);
  const std::uint32_t row_offset = (font & kGlyphFontRowFlag) << kHalfwordBits;
  const std::uint32_t size =
      (kGlyphSizes >> ((font * kGlyphSizeShift) & kShiftAmountMask)) &
      kGlyphSizeMask;
  NumericSprite sprite{
      .geometry = {.packed_position = WrappingAdd(
                       glyph.position, static_cast<std::int32_t>(row_offset)),
                   .packed_size = static_cast<std::int32_t>(size)},
      .uv = static_cast<std::uint16_t>(kGlyphTexture)};
  if (glyph.font != kSeparatorFont) {
    const std::int32_t u = WrappingSubtract(
        WrappingMultiply(
            WrappingAdd(WrappingMultiply(glyph.digit, 2), kGlyphUBase),
            WrappingAdd(glyph.font, kGlyphWidthBase)),
        kGlyphUOffset);
    sprite.uv = static_cast<std::uint16_t>(u);
  }
  return sprite;
}

NumberLayout LayoutNumber(const NumberRequest& request) {
  using Core::Math::WrappingSubtract;
  NumberLayout layout;
  auto position = request.position;
  const auto append = [&](int digit) {
    layout.glyphs.at(layout.count++) = {request.font, position, digit};
    position = WrappingSubtract(WrappingSubtract(position, kDigitAdvance),
                                request.font);
  };
  // Ten-digit positive values do not fit in the legacy packed-BCD word.
  if (request.value >= 0) {
    constexpr std::uint32_t kRadix = 10;
    std::uint32_t value = static_cast<std::uint32_t>(request.value);
    for (int digit = 0; digit < kMaxDecimalDigits; ++digit) {
      const auto decimal = value % kRadix;
      value /= kRadix;
      append(static_cast<int>(decimal));
      if (value == 0) break;
    }
    layout.result.truncated = value != 0;
  } else {
    std::int32_t value = request.value;
    for (int digit = 0; digit < kMaxDecimalDigits; ++digit) {
      value = Core::Math::SplitDecimalDigit(value);
      append(static_cast<int>(static_cast<std::uint32_t>(value) & kNibbleMask));
      value >>= kNibbleBits;
      if (value == 0) break;
    }
    layout.result.truncated = value != 0;
  }
  layout.result.next_position = position;
  return layout;
}

std::optional<StatGaugeLayout> LayoutStatGauge(
    std::span<const std::uint32_t> palette,
    const StatGaugeRequest& request) noexcept {
  if (request.color_index >= palette.size()) {
    return std::nullopt;
  }
  const std::uint32_t base = palette[request.color_index];
  const auto fill = static_cast<std::uint32_t>(request.fill_width);
  const std::uint32_t fill_color =
      GaugeChannel(kGaugeRedFull, base & kByteMask, fill) |
      (GaugeChannel(kGaugeGreenFull, (base >> kGreenShift) & kByteMask, fill)
       << kGreenShift) |
      // The original left the blue source unmasked.
      (GaugeChannel(kGaugeBlueFull, base >> kBlueShift, fill) << kBlueShift);
  const auto position = static_cast<std::uint32_t>(request.position);
  const std::uint32_t top_left = position + kGaugeBarOffset;
  const std::uint32_t bottom_left = top_left + kGaugeBarHeight;
  return StatGaugeLayout{base, fill_color, top_left, bottom_left, fill};
}

std::vector<DrawPolygon> GaugePolygons(const StatGaugeLayout& gauge) {
  const auto corner = [](std::uint32_t xy, std::uint32_t color) {
    return DrawCorner{Core::Math::WrapSigned16(xy),
                      Core::Math::WrapSigned16(xy >> kHalfwordBits),
                      static_cast<std::uint8_t>(color),
                      static_cast<std::uint8_t>(color >> kGreenShift),
                      static_cast<std::uint8_t>(color >> kBlueShift)};
  };
  std::vector<DrawPolygon> draws;
  draws.reserve(2);
  // The field layer visits later submissions first: frame, then gradient.
  if (gauge.width) {
    draws.push_back(
        {.material = {.gouraud = true,
                      .solid_blend = BlendMode::kAverage,
                      .dither = true},
         .corner_count = kDrawQuadCorners,
         .corners = {
             corner(gauge.top_left, gauge.fill_color),
             corner(gauge.top_left + gauge.width, gauge.base_color),
             corner(gauge.bottom_left, gauge.fill_color),
             corner(gauge.bottom_left + gauge.width, gauge.base_color)}});
  }
  const auto origin = corner(gauge.top_left - kGaugeBarOffset, 0);
  draws.push_back(SolidRectangle(
      {origin.x, origin.y,
       static_cast<std::int16_t>(kGaugeFrameSize & kLowHalfMask),
       static_cast<std::int16_t>(kGaugeFrameSize >> kHalfwordBits)},
      kGaugeFrameColor));
  return draws;
}

std::uint32_t BlendRgbWithBrightness(std::uint32_t color0, std::uint32_t color1,
                                     std::int32_t brightness,
                                     std::int32_t blend_factor) noexcept {
  const auto factor = static_cast<std::uint32_t>(blend_factor);
  const auto scale = static_cast<std::uint32_t>(brightness);
  std::uint32_t blended = 0;
  for (int channel = 0; channel < kBlendChannels; ++channel) {
    const std::uint32_t weighted =
        (((color0 >> kBlendChannelShift) & kByteMask) * (kBlendSteps - factor) +
         ((color1 >> kBlendChannelShift) & kByteMask) * factor) *
        scale;
    blended = (blended << kGreenShift) + (weighted >> kBlendShift);
    color0 <<= kGreenShift;
    color1 <<= kGreenShift;
  }
  return blended;
}

std::uint32_t BlendRgb(std::uint32_t color1, std::uint32_t color2,
                       std::uint32_t factor) noexcept {
  std::uint32_t blended = 0;
  for (int channel = 0; channel < kBlendChannels; ++channel) {
    const std::uint32_t weighted =
        ((color1 >> kBlendChannelShift) & kByteMask) * (kBlendSteps - factor) +
        ((color2 >> kBlendChannelShift) & kByteMask) * factor;
    blended = (blended << kGreenShift) + (weighted >> kBlendStepShift);
    color1 <<= kGreenShift;
    color2 <<= kGreenShift;
  }
  return blended;
}
}  // namespace VS::Render
