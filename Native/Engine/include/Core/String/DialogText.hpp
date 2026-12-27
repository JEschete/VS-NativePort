#pragma once

#include <cstdint>
#include <vector>

namespace VS::Core::String {
enum class DialogOp {
  kGlyph,
  kRevealGap,
  kMeasure,
  kMeasureCell,
  kMeasureEnd,
  kNewline,
  kPage,
  kConfirm,
  kSpacing,
  kDown,
  kJustify,
  kBaseFont,
  kAlternateFont,
  kPalette,
  kGlyphCost,
  kSound,
  kSpeakerPause,
  kDecimal,
  kHex
};

struct DialogToken {
  DialogOp op{};
  // Glyph cell, pen displacement in pixels, style value or integer slot.
  std::int32_t value = 0;
  // Non-printing cells can have different reveal and justification widths.
  std::uint16_t measure_pixels = 0;
  std::uint8_t digits = 0;
  bool operator==(const DialogToken&) const = default;
};
using DialogText = std::vector<DialogToken>;
}  // namespace VS::Core::String
