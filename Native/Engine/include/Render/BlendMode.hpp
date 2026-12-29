#pragma once

#include <cstdint>

namespace VS::Render {

// decomp: vs_semiTransparencyRate (src/include/gpu.h:8)
enum class BlendMode : std::uint8_t {
  kAverage = 0,
  kAdd = 1,
  kSubtract = 2,
  kAddQuarter = 3,
  // The GIM transition weights the two five-bit inputs separately.
  kCrossfade = 4
};

}  // namespace VS::Render
