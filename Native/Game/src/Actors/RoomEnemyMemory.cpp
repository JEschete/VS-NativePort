// Hand-maintained (tools/port/owned.csv).
// The remembered enemies of the recently visited rooms (BATTLE.PRG
// 146C.c:783-882).
#include "Actors/RoomEnemyMemory.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>

#include "Actors/RoomActorCache.hpp"
#include "Battle/StatValues.hpp"

namespace VS::Actors {
namespace {
std::int16_t NarrowHalfword(std::int32_t value, bool& exact) {
  return VS::Battle::NarrowStat<std::int16_t>(value, exact);
}

// The record tag a spawn index is stored under; it wraps like the original's
// byte store, so index 255 takes the unused tag 0.
std::uint8_t SpawnTag(int spawn_index) {
  return static_cast<std::uint8_t>(spawn_index + 1);
}

// The original compares the record's tag byte with the int spawn_index + 1,
// so index 255 never matches.
bool HoldsSpawn(const RememberedEnemy& enemy, int spawn_index) {
  return static_cast<int>(enemy.spawn_tag) == spawn_index + 1;
}
}  // namespace

RememberedRoom* CurrentRememberedRoom(RoomEnemyMemory& memory) {
  if (memory.current_room < 0 ||
      static_cast<std::size_t>(memory.current_room) >= memory.rooms.size()) {
    return nullptr;
  }
  return &memory.rooms[static_cast<std::size_t>(memory.current_room)];
}

const RememberedRoom* CurrentRememberedRoom(const RoomEnemyMemory& memory) {
  if (memory.current_room < 0 ||
      static_cast<std::size_t>(memory.current_room) >= memory.rooms.size()) {
    return nullptr;
  }
  return &memory.rooms[static_cast<std::size_t>(memory.current_room)];
}

void ClearRoomEnemyMemory(RoomEnemyMemory& memory) { memory = {}; }

void ForgetRoomEnemies(RoomEnemyMemory& memory, int map, int zone) {
  for (RememberedRoom& room : memory.rooms) {
    if (static_cast<int>(room.map) == map &&
        static_cast<int>(room.zone) == zone) {
      room.enemies = {};
    }
  }
}

RememberedEnemy* FindRememberedEnemy(RoomEnemyMemory& memory, int spawn_index) {
  RememberedRoom* room = CurrentRememberedRoom(memory);
  if (room == nullptr) {
    return nullptr;
  }
  RememberedEnemy* found = nullptr;
  for (RememberedEnemy& enemy : room->enemies) {
    if (HoldsSpawn(enemy, spawn_index)) {
      found = &enemy;
    }
  }
  return found;
}

RememberedEnemy* AcquireRememberedEnemy(RoomEnemyMemory& memory,
                                        int spawn_index) {
  RememberedRoom* room = CurrentRememberedRoom(memory);
  if (room == nullptr) {
    return nullptr;
  }
  const auto match = std::ranges::find_if(
      room->enemies, [spawn_index](const RememberedEnemy& enemy) {
        return HoldsSpawn(enemy, spawn_index);
      });
  if (match != room->enemies.end()) {
    return &*match;
  }
  if (room->next_slot >= room->enemies.size()) {
    return nullptr;
  }
  RememberedEnemy* taken = &room->enemies[room->next_slot];
  ++room->next_slot;
  if (room->next_slot >= room->enemies.size()) {
    room->next_slot = 0;
  }
  return taken;
}

bool RememberEnemy(RoomEnemyMemory& memory, const EnemyStanding& enemy,
                   std::uint8_t hidden) {
  RememberedEnemy* record = AcquireRememberedEnemy(memory, enemy.spawn_index);
  if (record == nullptr) {
    return false;
  }
  record->spawn_tag = SpawnTag(enemy.spawn_index);
  record->current_hp = enemy.fading ? std::int32_t{1} : enemy.current_hp;
  record->max_hp = enemy.max_hp;
  record->current_mp = enemy.current_mp;
  record->max_mp = enemy.max_mp;
  record->strength = enemy.strength;
  record->intelligence = enemy.intelligence;
  record->agility = enemy.agility;
  record->limb_hp = enemy.limb_hp;
  record->statuses = enemy.statuses;
  record->hidden = hidden;
  record->ai_flags = enemy.ai_flags;
  record->placement = enemy.placement;
  return true;
}

bool IsCurrentRememberedRoom(const RoomEnemyMemory& memory, int zone, int map) {
  const RememberedRoom* room = CurrentRememberedRoom(memory);
  return room != nullptr && static_cast<int>(room->zone) == zone &&
         static_cast<int>(room->map) == map;
}

RoomActorRecord FromLegacy(const LegacyRoomActorRecord& legacy) {
  RoomActorRecord record{.spawn_slot = legacy.spawn_slot,
                         .hidden = legacy.hidden,
                         .ai_flags = legacy.ai_flags,
                         .current_hp = legacy.current_hp,
                         .max_hp = legacy.max_hp,
                         .current_mp = legacy.current_mp,
                         .max_mp = legacy.max_mp,
                         .strength = legacy.strength,
                         .intelligence = legacy.intelligence,
                         .agility = legacy.agility,
                         .limb_hp = {},
                         .reserved_1e = legacy.reserved_1e,
                         .statuses = legacy.statuses,
                         .tile_x = legacy.tile_x,
                         .surface = legacy.surface,
                         .tile_z = legacy.tile_z,
                         .facing = legacy.facing};
  std::ranges::copy(legacy.limb_hp, record.limb_hp.begin());
  return record;
}

LegacyRoomActorRecord ToLegacy(const RoomActorRecord& record, bool& exact) {
  LegacyRoomActorRecord legacy{
      .spawn_slot = record.spawn_slot,
      .hidden = record.hidden,
      .ai_flags = record.ai_flags,
      .current_hp = NarrowHalfword(record.current_hp, exact),
      .max_hp = NarrowHalfword(record.max_hp, exact),
      .current_mp = NarrowHalfword(record.current_mp, exact),
      .max_mp = NarrowHalfword(record.max_mp, exact),
      .strength = NarrowHalfword(record.strength, exact),
      .intelligence = NarrowHalfword(record.intelligence, exact),
      .agility = NarrowHalfword(record.agility, exact),
      .limb_hp = {},
      .reserved_1e = record.reserved_1e,
      .statuses = record.statuses,
      .tile_x = record.tile_x,
      .surface = record.surface,
      .tile_z = record.tile_z,
      .facing = record.facing};
  std::ranges::transform(
      record.limb_hp, legacy.limb_hp.begin(),
      [&exact](std::int32_t hp) { return NarrowHalfword(hp, exact); });
  return legacy;
}
}  // namespace VS::Actors
