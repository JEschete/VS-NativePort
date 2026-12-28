#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>

#include "Render/DisplayControl.hpp"

// A scene segment renders to an isolated target. Its composites sample
// coordinates local to that target, in drawing order.
namespace VS::Render {
// The semi-transparency equation a composite blends with, as the GPU's modes
// 0-3 number them: back/2 + front/2, back + front, back - front and
// back + front/4.
enum class CaptureBlend : std::uint8_t {
  kAverage,
  kAdd,
  kSubtract,
  kAddQuarter,
};

inline constexpr std::uint8_t kNeutralCaptureBrightness = 0x80;

// One rectangle of the captured image drawn over the display.
struct CaptureComposite {
  ScreenRect destination{};
  std::int16_t source_x = 0;
  std::int16_t source_y = 0;
  // 0x80 draws the captured texels unchanged.
  std::uint8_t brightness = kNeutralCaptureBrightness;
  bool semi_transparent = false;
  CaptureBlend blend = CaptureBlend::kAverage;

  friend bool operator==(const CaptureComposite&,
                         const CaptureComposite&) = default;
};

}  // namespace VS::Render
