#pragma once

#include <cstdint>

namespace VS::Core::Math {
// decomp: D_80040A14 (D_80040A14@SLUS_010.40)
// Radial distance with the original masked normalization near the center.
[[nodiscard]] unsigned MaskedVectorLength(std::int16_t x,
                                          std::int16_t y) noexcept;
}  // namespace VS::Core::Math
