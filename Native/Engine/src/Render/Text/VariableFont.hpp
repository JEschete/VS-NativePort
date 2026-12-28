#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace VS::Render {
inline constexpr std::size_t kGlyphPixelExpansionEntries = 16;

// decomp: D_800EB98C (D_800EB98C@BATTLE/BATTLE.PRG)
using GlyphExpansion = std::array<std::uint16_t, kGlyphPixelExpansionEntries>;
extern GlyphExpansion kGlyphPixelExpansion;
}  // namespace VS::Render
