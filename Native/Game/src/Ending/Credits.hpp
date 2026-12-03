#pragma once
// ENDING.PRG's staff roll data: the credits script and the trailing module
// span the glyph widths are read from.
#pragma once
#include <cstddef>
#include <cstdint>

namespace VS::Ending::Credits {
inline constexpr std::size_t kScriptBytes = 7040;
// The glyph widths; the rest of the span held the staff roll's embedded TIMs,
// which now load as converted images (Content/EndingArt.hpp).
inline constexpr std::size_t kGlyphWidthSpanBytes = 440244;

// decomp: D_8006E3FC (D_8006E3FC@ENDING/ENDING.PRG)
extern std::uint8_t scriptBytes[kScriptBytes];
// decomp: _glyphWidths (_glyphWidths@ENDING/ENDING.PRG)
extern std::uint8_t glyphWidths[kGlyphWidthSpanBytes];
}  // namespace VS::Ending::Credits
