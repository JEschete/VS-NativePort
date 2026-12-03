#pragma once
// ENDING.PRG's staff roll data: the trailing module span the glyph widths
// are read from.
#include <cstddef>
#include <cstdint>

namespace VS::Ending::Credits {
// The glyph widths; the rest of the span held the staff roll's embedded TIMs,
// which now load as converted images (Content/EndingArt.hpp).
inline constexpr std::size_t kGlyphWidthSpanBytes = 440244;

// decomp: _glyphWidths (_glyphWidths@ENDING/ENDING.PRG)
extern std::uint8_t glyphWidths[kGlyphWidthSpanBytes];
}  // namespace VS::Ending::Credits
