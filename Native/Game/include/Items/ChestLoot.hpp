#pragma once

#include "Content/RoomGameplay.hpp"
#include "Items/LootRecords.hpp"

// A room's loot records (Content::RoomLoot, #198) as the loot record its first
// chest holds (Loot.hpp LoadRoomChestLoot).
namespace VS::Items {
// Resolves imported item/material numbers once, preserving native attributes
// and sparse sockets. Invalid definitions, fields, relations or capacities
// refuse the whole bundle; no partially converted loot is published.
[[nodiscard]] InventoryModel::Result<BattleLoot> ChestLoot(
    const Content::RoomLoot& loot, InventoryModel::Catalog catalog);
}  // namespace VS::Items
