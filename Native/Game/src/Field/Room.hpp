#pragma once
// The room tint record (RoomRenderingLiveState.hpp roomTint).

#include <cstddef>
#include <cstdint>

namespace VS::Field {

// decomp: D_800F1BB0_t (src/BATTLE/BATTLE.PRG/2EA3C.h:4-11)
struct RoomTintRecord {
  std::int8_t red;
  std::int8_t green;
  std::int8_t blue;
  char reserved03;
  std::int16_t strength;
  std::int16_t is_active;
};
inline constexpr std::size_t kRoomTintRecordBytes = 0x8;
static_assert(sizeof(RoomTintRecord) == kRoomTintRecordBytes);

}  // namespace VS::Field
