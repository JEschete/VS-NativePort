#pragma once

#include <array>
#include <cstdint>

namespace VS::Content {

// Per grip family, the blade categories accepted by native weapon assembly.
inline constexpr std::array<std::uint16_t, 5> kGripBladeCategories{
    0, 0xE, 0xF0, 0x100, 0x200,
};

}  // namespace VS::Content
