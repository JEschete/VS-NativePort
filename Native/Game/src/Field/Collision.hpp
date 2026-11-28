#pragma once
// The surface id of each collision tile kind. The module image fills this
// table at start-up; collision queries copy the values into their context.

#include <array>
#include <cstddef>
#include <cstdint>

namespace VS::Field {

// The inventory extent of D_800E9278, up to the next known global.
inline constexpr std::size_t kTileSurfaceIdBytes = 2744;

// decomp: D_800E9278 (src/BATTLE/BATTLE.PRG/44F14Private.h:5)
extern std::array<std::uint8_t, kTileSurfaceIdBytes> tileSurfaceIds;
}  // namespace VS::Field
