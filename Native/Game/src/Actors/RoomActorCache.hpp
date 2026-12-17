#pragma once
// A room enemy's remembered state, as the recent-room cache stores it
// (VS::State::recentRoomEnemyStates) and the room spawner reads it back. The
// memory card keeps the original halfword layout (LegacyRoomActorRecord); only
// the card adapter converts to it.

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace VS::Actors {
inline constexpr std::size_t kRoomActorRecordLimbs = 6;

// The native record. Vitals and attributes are words so modded enemies keep
// values beyond a halfword (#593).
struct RoomActorRecord {
  // The room spawn index plus one (upstream index).
  std::uint8_t spawn_slot = 0;
  std::uint8_t hidden = 0;
  std::int16_t ai_flags = 0;
  std::int32_t current_hp = 0;
  std::int32_t max_hp = 0;
  std::int32_t current_mp = 0;
  std::int32_t max_mp = 0;
  std::int32_t strength = 0;
  std::int32_t intelligence = 0;
  std::int32_t agility = 0;
  std::array<std::int32_t, kRoomActorRecordLimbs> limb_hp{};
  std::int16_t reserved_1e = 0;
  std::int32_t statuses = 0;
  std::uint8_t tile_x = 0;
  // vs_TilePosition surface: the collision surface the enemy stands on.
  std::uint8_t surface = 0;
  std::uint8_t tile_z = 0;
  // vs_TilePosition extra, a placement's facing in 1/256 turns
  // (src/include/tilePosition.h:7-10).
  std::uint8_t facing = 0;

  friend bool operator==(const RoomActorRecord&,
                         const RoomActorRecord&) = default;
};
static_assert(std::is_trivially_copyable_v<RoomActorRecord>);

// decomp: vs_SavedEnemyState (src/SLUS_010.40/zoneState.h:6-21); the four
// placement bytes are its vs_TilePosition tile.
struct LegacyRoomActorRecord {
  std::uint8_t spawn_slot = 0;
  std::uint8_t hidden = 0;
  std::int16_t ai_flags = 0;
  std::int16_t current_hp = 0;
  std::int16_t max_hp = 0;
  std::int16_t current_mp = 0;
  std::int16_t max_mp = 0;
  std::int16_t strength = 0;
  std::int16_t intelligence = 0;
  std::int16_t agility = 0;
  std::array<std::int16_t, kRoomActorRecordLimbs> limb_hp{};
  std::int16_t reserved_1e = 0;
  std::int32_t statuses = 0;
  std::uint8_t tile_x = 0;
  std::uint8_t surface = 0;
  std::uint8_t tile_z = 0;
  std::uint8_t facing = 0;
};

namespace layout {
inline constexpr std::size_t kRoomActorRecordBytes = 0x28;
static_assert(sizeof(LegacyRoomActorRecord) == kRoomActorRecordBytes);
inline constexpr std::size_t kRoomActorLimbHpOffset = 0x12;
static_assert(offsetof(LegacyRoomActorRecord, limb_hp) ==
              kRoomActorLimbHpOffset);
inline constexpr std::size_t kRoomActorStatusesOffset = 0x20;
static_assert(offsetof(LegacyRoomActorRecord, statuses) ==
              kRoomActorStatusesOffset);
inline constexpr std::size_t kRoomActorTileXOffset = 0x24;
static_assert(offsetof(LegacyRoomActorRecord, tile_x) == kRoomActorTileXOffset);
static_assert(std::is_trivially_copyable_v<LegacyRoomActorRecord>);
}  // namespace layout

// Widens a card record; every halfword is sign-extended as the originals read
// it.
[[nodiscard]] RoomActorRecord FromLegacy(const LegacyRoomActorRecord& legacy);
// Narrows a record to the card layout. A value outside a halfword saturates
// and clears `exact`; the caller reports the loss.
[[nodiscard]] LegacyRoomActorRecord ToLegacy(const RoomActorRecord& record,
                                             bool& exact);
}  // namespace VS::Actors
