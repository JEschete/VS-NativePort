#pragma once

#include "Content/RoomGameplay.hpp"
#include "Items/ItemRecords.hpp"

// A room's loot records (Content::RoomLoot, #198) as the loot record its first
// chest holds (Loot.hpp LoadRoomChestLoot), in place of the room file's loot
// section (EC-04-T-MPD).
namespace VS::Items {
// Each slot the records fill carries their fields; an empty slot, gem or name
// byte stays zero, as the room's canonical encoding (Content::EncodeRoom)
// writes it. Each field keeps its record field's low bits: a converted room's
// values fit, as its room file encoding (Content::RoomFileBytes) checks before
// the room loads.
[[nodiscard]] BattleLoot ChestLoot(const Content::RoomLoot& loot);
}  // namespace VS::Items
