// Copied from the decomp by tools/port/copy_to_native.py; see each item's
// decomp line.
#include "Render/Text/VariableFont.hpp"

#include <algorithm>

namespace VS::Render {
// decomp: D_800EB98C (D_800EB98C@BATTLE/BATTLE.PRG)
// Four-bit coverage maps to a five-bit intensity replicated in R, G and B.
constexpr GlyphExpansion kCoverageRamp = [] {
  constexpr GlyphExpansion kIntensity{0,  5,  6,  7,  8,  9,  9,  10,
                                      11, 12, 13, 15, 16, 18, 20, 21};
  constexpr unsigned kGray = 0x421;
  GlyphExpansion pixels{};
  std::ranges::transform(kIntensity, pixels.begin(), [](auto intensity) {
    return static_cast<std::uint16_t>(intensity * kGray);
  });
  return pixels;
}();
// Text transition fixtures supply a color ramp to distinguish channels.
constinit GlyphExpansion kGlyphPixelExpansion = kCoverageRamp;
}  // namespace VS::Render
