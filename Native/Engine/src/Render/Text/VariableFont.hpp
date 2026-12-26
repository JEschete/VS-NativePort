#pragma once
// The framebuffer blend's pixel expansion table still comes from BATTLE.
#include <cstddef>
#include <cstdint>

namespace VS::Render {
inline constexpr std::size_t kGlyphPixelExpansionEntries = 16;

// decomp: D_800EB98C (D_800EB98C@BATTLE/BATTLE.PRG)
extern std::uint16_t kGlyphPixelExpansion[kGlyphPixelExpansionEntries];
}  // namespace VS::Render
