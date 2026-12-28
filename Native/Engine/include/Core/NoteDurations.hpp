#pragma once

#include <array>
#include <cstdint>

namespace VS::Core {
// Seven binary divisions of a whole note, followed by four triplet values.
inline constexpr auto kNoteDurations = std::to_array<std::uint16_t>({
    192,
    96,
    48,
    24,
    12,
    6,
    3,
    32,
    16,
    8,
    4,
});
}  // namespace VS::Core
