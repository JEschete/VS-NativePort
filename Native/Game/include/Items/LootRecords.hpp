#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "Items/InventoryModel.hpp"

namespace VS::Items {
// Dropped items. difficulty_flags is kLootDropped for an item that dropped.
inline constexpr std::uint8_t kLootDropped = 3;

struct LootHeader {
  std::uint8_t difficulty_flags{};
  friend bool operator==(const LootHeader&, const LootHeader&) = default;
};

struct LootedWeapon {
  LootHeader header{};
  BladeItem blade{};
  GripItem grip{};
  std::vector<std::optional<GemItem>> gems{};
  ItemName name{};
  friend bool operator==(const LootedWeapon&, const LootedWeapon&) = default;
};

struct LootedBlade {
  LootHeader header{};
  BladeItem blade{};
  friend bool operator==(const LootedBlade&, const LootedBlade&) = default;
};

struct LootedGrip {
  LootHeader header{};
  GripItem grip{};
  friend bool operator==(const LootedGrip&, const LootedGrip&) = default;
};

struct LootedShield {
  LootHeader header{};
  ArmorItem shield{};
  std::vector<std::optional<GemItem>> gems{};
  friend bool operator==(const LootedShield&, const LootedShield&) = default;
};

// Looted armour and accessories share the record.
struct LootedArmor {
  LootHeader header{};
  ArmorItem armor{};
  friend bool operator==(const LootedArmor&, const LootedArmor&) = default;
};

struct LootedGem {
  LootHeader header{};
  GemItem gem{};
  friend bool operator==(const LootedGem&, const LootedGem&) = default;
};

struct LootedItem {
  std::uint8_t difficulty_flags{};
  MiscItem item{};
  friend bool operator==(const LootedItem&, const LootedItem&) = default;
};

// One enemy's or chest's loot.
// decomp: vs_Loot (src/BATTLE/BATTLE.PRG/loot.h:80)
struct BattleLoot {
  LootedWeapon weapon{};
  LootedBlade blade{};
  LootedGrip grip{};
  LootedShield shield{};
  std::array<LootedArmor, kLootArmorSlots> armor{};
  LootedArmor accessory{};
  LootedGem gem{};
  std::vector<LootedItem> misc = std::vector<LootedItem>(kLootItemSlots);
  friend bool operator==(const BattleLoot&, const BattleLoot&) = default;
};

// One enemy's loot in the battle's list. actor_id names the enemy that dropped
// it; dropLoot (src/BATTLE/BATTLE.PRG/146C.c:1363) ORs the drop rolls' results
// into it before listing the node. decomp: vs_LootListNode
// (src/BATTLE/BATTLE.PRG/menuState.h:27)
struct LootListNode {
  LootListNode* next{};
  std::int32_t actor_id{};
  BattleLoot loot{};
};

// One chest in a room's MPD loot section.
// decomp: MpdRoomSection13 (src/BATTLE/BATTLE.PRG/mpd.h:164)
struct TreasureChest {
  std::int16_t tile_x{};
  std::int16_t tile_z{};
  std::int16_t layer{};
  std::int16_t lid_rotation_id{};
  std::int16_t is_open{};
  // Lid toggle: low byte frames until the toggle (0x14 at start), high byte
  // 1 while a toggle is pending (func_8008D5FC).
  std::int16_t toggle_state{};
  std::int16_t lock_level{};
  // The key or sigil that unlocks the chest (func_80073E30).
  std::int16_t required_item{};
  std::int16_t opened_flag{};
  std::int16_t facing{};
  BattleLoot loot{};
  friend bool operator==(const TreasureChest&, const TreasureChest&) = default;
};
}  // namespace VS::Items
