#pragma once
// The enemy states saved for each recently visited room.
#include <array>
#include <cstddef>
#include <cstdint>

#include "Actors/RoomActorCache.hpp"

namespace VS::State {
inline constexpr std::size_t kRecentRoomCount = 4;
inline constexpr std::size_t kRoomActorStateSlots = 8;

// decomp: D_80061078_t (src/SLUS_010.40/main.h:412)
// One room's saved enemies: how recently it was visited, its zone and map, and
// the next actor-state slot to fill. The records are native; the memory card
// adapter (GameFilesLive.cpp) converts them to the original layout.
struct RoomEnemyStates {
  std::uint8_t recency = 0;
  std::uint8_t zone_id = 0;
  std::uint16_t map_id = 0;
  std::uint32_t next_slot = 0;
  std::array<VS::Actors::RoomActorRecord, kRoomActorStateSlots> actor_states{};

  friend bool operator==(const RoomEnemyStates&,
                         const RoomEnemyStates&) = default;
};
}  // namespace VS::State
