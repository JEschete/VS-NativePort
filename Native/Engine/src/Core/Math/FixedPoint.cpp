// Copied from the decomp by tools/port/copy_to_native.py; see each item's
// decomp line.
#include "Core/Math/FixedPoint.hpp"

#include <bit>
#include <limits>

#include "Core/Math/ScalarMath.hpp"

namespace VS::Core::Math {
// decomp: D_80040A14 (D_80040A14@SLUS_010.40)
unsigned MaskedVectorLength(std::int16_t x, std::int16_t y) noexcept {
  constexpr unsigned kFirstRoot = 64;
  const auto square =
      static_cast<std::uint32_t>(x * x) + static_cast<std::uint32_t>(y * y);
  if (square == 0) return 0;
  if (square >= kFirstRoot &&
      square <= std::numeric_limits<std::int32_t>::max()) {
    return static_cast<unsigned>(
        SquareRootInteger(static_cast<std::int32_t>(square)));
  }

  // The masked right shift gives index 0 for squares 1..63 and -128
  // for the sole signed overflow (-32768 on both axes). Those two samples
  // were pairs of adjacent octant angles immediately before the root table.
  constexpr int kSmallAngle = 388;
  constexpr int kOverflowAngle = 132;
  constexpr int kOctantSteps = 512;
  constexpr unsigned kHighShift = 8;
  constexpr unsigned kFractionBits = 12;
  constexpr unsigned kOverflowExponent = 15;
  const bool small = square < kFirstRoot;
  const int angle = small ? kSmallAngle : kOverflowAngle;
  const auto low = static_cast<unsigned>(Arctangent2(angle, kOctantSteps) / 2);
  const auto high =
      static_cast<unsigned>(Arctangent2(angle + 1, kOctantSteps) / 2);
  const unsigned exponent =
      small ? (std::bit_width(square) - 1) / 2 : kOverflowExponent;
  return ((low | (high << kHighShift)) << exponent) >> kFractionBits;
}
}  // namespace VS::Core::Math
