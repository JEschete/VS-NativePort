#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "Render/DisplayControl.hpp"
#include "Render/InterfaceArt.hpp"

namespace VS::Render {
inline constexpr std::uint32_t kPackedWordLowMask = 0xFFFF;
inline constexpr int kPackedWordHighShift = 16;
// A screen position or size: low | high << 16.
[[nodiscard]] constexpr std::int32_t PackScreenWord(
    std::int32_t low, std::int32_t high) noexcept {
  return static_cast<std::int32_t>(
      (static_cast<std::uint32_t>(high) << kPackedWordHighShift) |
      (static_cast<std::uint32_t>(low) & kPackedWordLowMask));
}

// Font 2 is the separator ('/'); fonts 0 and 1 draw digits 0-9.
struct NumericGlyph {
  int font = 0;
  std::int32_t position = 0;
  std::int32_t digit = 0;
};

struct NumericSprite {
  InterfaceSprite geometry;
  std::uint16_t uv;
};
[[nodiscard]] NumericSprite LayoutNumericGlyph(const NumericGlyph& glyph);

// A non-negative int32 has at most ten decimal digits.
inline constexpr int kMaxDecimalDigits = 10;

struct NumberRequest {
  int font = 0;
  std::int32_t position = 0;
  std::int32_t value = 0;
};

struct RightAlignedNumber {
  // The position left of the last digit drawn.
  std::int32_t next_position = 0;
  // The original never terminated for a negative value or one of
  // 1342177280 or more (whose shifted quotient wraps negative); ten digits
  // are drawn instead.
  bool truncated = false;
};

struct NumberLayout {
  std::array<NumericGlyph, kMaxDecimalDigits> glyphs{};
  std::size_t count = 0;
  RightAlignedNumber result{};
};
[[nodiscard]] NumberLayout LayoutNumber(const NumberRequest& request);

struct StatGaugeRequest {
  std::uint32_t color_index = 0;
  // Filled pixels of the 64-pixel bar.
  std::int32_t fill_width = 0;
  std::int32_t position = 0;
};

struct StatGaugeLayout {
  std::uint32_t base_color;
  std::uint32_t fill_color;
  std::uint32_t top_left;
  std::uint32_t bottom_left;
  std::uint32_t width;
};
[[nodiscard]] std::optional<StatGaugeLayout> LayoutStatGauge(
    std::span<const std::uint32_t> palette,
    const StatGaugeRequest& request) noexcept;
[[nodiscard]] std::vector<DrawPolygon> GaugePolygons(
    const StatGaugeLayout& gauge);

// BATTLE.PRG _lerpColor (5BF94.c:2704): each byte of the 0xBBGGRR colours
// blended by blend_factor / 8 and scaled by brightness / 128. A channel past
// 255 carries into the next byte, as in the original.
[[nodiscard]] std::uint32_t BlendRgbWithBrightness(
    std::uint32_t color0, std::uint32_t color1, std::int32_t brightness,
    std::int32_t blend_factor) noexcept;

// MENU7.PRG _interpolateRGB (260.c:1718) and its TITLE.PRG copy: each byte of
// the 0xBBGGRR colours blended by factor / 8 in unsigned 32-bit arithmetic,
// so a factor past 8 wraps and a channel past 255 carries into the next
// byte, as in the original.
[[nodiscard]] std::uint32_t BlendRgb(std::uint32_t color1, std::uint32_t color2,
                                     std::uint32_t factor) noexcept;
}  // namespace VS::Render
