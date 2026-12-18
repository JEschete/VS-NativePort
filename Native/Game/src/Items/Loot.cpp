// Hand-maintained (tools/port/owned.csv).
#include "Items/Loot.hpp"  // NOLINT(build/include): native C++ interface.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "Core/Diagnostics.hpp"
#include "Items/EquipmentStats.hpp"
#include "Items/ItemRecords.hpp"

namespace VS::Items {
namespace {
bool DrawDrops(DropChance chance, ItemRandom& random) {
  return random.NextBounded(static_cast<std::int32_t>(chance.denominator)) <
         static_cast<std::int32_t>(chance.numerator);
}

DropChance LegacyDropChance(std::uint8_t drop_rate) {
  return {.numerator = drop_rate, .denominator = kLegacyDropChanceDenominator};
}

void CopyPresentGems(std::span<InventoryGem, kWeaponGemCount> looted,
                     std::span<const EquipmentPart, kWeaponGemCount> base) {
  for (std::size_t i = 0; i < kWeaponGemCount; ++i) {
    if (base[i].id != 0) WriteInventoryGemStats(looted[i], base[i]);
  }
}

bool RollWeaponDrop(LootedWeapon& looted, const WeaponLoadout& base,
                    DropChance chance, ItemRandom& random) {
  if (!DrawDrops(chance, random)) return false;
  WriteInventoryBladeStats(looted.blade, base.blade);
  WriteInventoryGripStats(looted.grip, base.grip);
  CopyPresentGems(looted.gems, base.gems);
  looted.name = base.name;
  looted.header.difficulty_flags = kLootDropped;
  return true;
}

bool RollShieldDrop(LootedShield& looted, const ShieldLoadout& base,
                    DropChance chance, ItemRandom& random) {
  if (!DrawDrops(chance, random)) return false;
  WriteInventoryArmorStats(looted.shield, base.base);
  CopyPresentGems(looted.gems, base.gems);
  looted.header.difficulty_flags = kLootDropped;
  return true;
}

bool RollAccessoryDrop(LootedArmor& looted, const AccessorySpawnLoadout& base,
                       DropChance chance, ItemRandom& random) {
  if (!DrawDrops(chance, random)) return false;
  WriteInventoryArmorStats(looted.armor, base.accessory);
  looted.header.difficulty_flags = kLootDropped;
  return true;
}

bool RollArmorDrop(std::span<LootedArmor, kLootArmorSlots> looted,
                   const ArmorLoadout& base, DropChance chance,
                   ItemRandom& random) {
  if (!DrawDrops(chance, random)) return false;
  const auto empty =
      std::find_if(looted.begin(), looted.end(),
                   [](const LootedArmor& slot) { return slot.armor.id == 0; });
  if (empty == looted.end()) return false;
  WriteInventoryArmorStats(empty->armor, base.armor);
  empty->header.difficulty_flags = kLootDropped;
  return true;
}

}  // namespace

// decomp: BATTLE.PRG dropWeaponRand (src/BATTLE/BATTLE.PRG/146C.c:1251; was
// _dropWeaponRand)
bool RollEnemyWeaponDrop(LootedWeapon& looted, const WeaponLoadout& base,
                         ItemRandom& random) {
  return RollWeaponDrop(looted, base, LegacyDropChance(base.drop_rate), random);
}

// decomp: BATTLE.PRG dropShieldRand (src/BATTLE/BATTLE.PRG/146C.c:1275; was
// _dropShieldRand)
bool RollEnemyShieldDrop(LootedShield& looted, const ShieldLoadout& base,
                         ItemRandom& random) {
  return RollShieldDrop(looted, base, LegacyDropChance(base.drop_rate), random);
}

// decomp: BATTLE.PRG dropAccessoryRand (src/BATTLE/BATTLE.PRG/146C.c:1295; was
// _dropAccessoryRand)
bool RollEnemyAccessoryDrop(LootedArmor& looted,
                            const AccessorySpawnLoadout& base,
                            ItemRandom& random) {
  return RollAccessoryDrop(looted, base, LegacyDropChance(base.drop_rate),
                           random);
}

// decomp: BATTLE.PRG dropArmorRand (src/BATTLE/BATTLE.PRG/146C.c:1308; was
// _dropArmorRand)
bool RollEnemyArmorDrop(std::span<LootedArmor, kLootArmorSlots> looted,
                        const ArmorLoadout& base, ItemRandom& random) {
  return RollArmorDrop(looted, base, LegacyDropChance(base.drop_rate), random);
}

// decomp: BATTLE.PRG dropMisc (src/BATTLE/BATTLE.PRG/146C.c:1327; was
// _dropMisc)
bool CopyGuaranteedEnemyItemDrops(
    BattleLoot& looted,
    std::span<const MiscItemStack, kGuaranteedDropCount> base) {
  bool dropped = false;
  for (std::size_t i = 0; i < kGuaranteedDropCount; ++i) {
    auto& item = looted.misc[i];
    item.item_id = base[i].id;
    if (item.item_id == 0) continue;
    item.count = base[i].count;
    item.difficulty_flags = kLootDropped;
    dropped = true;
  }
  return dropped;
}

// decomp: BATTLE.PRG dropMiscRand (src/BATTLE/BATTLE.PRG/146C.c:1348; was
// _dropMiscRand)
bool RollEnemyItemDrop(BattleLoot& looted, const MiscItemDrop& base,
                       ItemRandom& random) {
  auto& item = looted.misc[kRandomDropSlot];
  item.item_id = base.id;
  if (item.item_id == 0 ||
      !DrawDrops(LegacyDropChance(base.drop_rate), random)) {
    return false;
  }
  item.count = 1;
  item.difficulty_flags = kLootDropped;
  return true;
}

// decomp: BATTLE.PRG dropLoot (src/BATTLE/BATTLE.PRG/146C.c:1363; was
// _dropLoot) The original rolled into the reserved node; an enemy already
// listed (or one that dropped nothing) gives the node back.
void QueueEnemyLoot(const EnemyDrops& enemy, LootList& list,
                    ItemRandom& random) {
  if (enemy.limb_armor.size() != enemy.equipment_drop_chances.armor.size()) {
    Core::Errorf("items", "Enemy %d has %zu armor parts but %zu drop chances",
                 enemy.actor_id, enemy.limb_armor.size(),
                 enemy.equipment_drop_chances.armor.size());
    return;
  }
  if (!list.ReserveEntry()) return;
  BattleLoot loot{};
  bool dropped = RollWeaponDrop(loot.weapon, enemy.weapon,
                                enemy.equipment_drop_chances.weapon, random);
  dropped |= RollShieldDrop(loot.shield, enemy.shield,
                            enemy.equipment_drop_chances.shield, random);
  dropped |= RollAccessoryDrop(loot.accessory, enemy.accessory,
                               enemy.equipment_drop_chances.accessory, random);
  for (std::size_t limb = 0; limb < enemy.limb_armor.size(); ++limb) {
    const auto& armor = enemy.limb_armor[limb];
    if (armor.armor.id != 0) {
      dropped |= RollArmorDrop(
          loot.armor, armor, enemy.equipment_drop_chances.armor[limb], random);
    }
  }
  dropped |= CopyGuaranteedEnemyItemDrops(loot, enemy.guaranteed_items);
  dropped |= RollEnemyItemDrop(loot, enemy.random_item, random);
  if (dropped && !list.HasEntryFrom(enemy.actor_id)) {
    list.PushReservedEntry(enemy.actor_id, loot);
    return;
  }
  list.ReleaseReservedEntry();
}

// decomp: BATTLE.PRG func_8006FB48 (src/BATTLE/BATTLE.PRG/146C.c:3076)
void OpenPendingEnemyLoot(const LootList& list, LootFlowHost& flow) {
  if (flow.RewardStage() <= kEnemyLootRewardStage) {
    flow.WaitForPostActionMovement();
    return;
  }
  if (list.IsEmpty()) {
    flow.BeginPendingAbilityReward();
    return;
  }
  flow.OpenEnemyLootList();
}

// decomp: BATTLE.PRG func_8007BA98 (src/BATTLE/BATTLE.PRG/146C.c:8399)
void PresentScriptedLoot(
    std::span<const MiscItemStack, kGuaranteedDropCount> items, LootList& list,
    LootFlowHost& flow) {
  if (list.ReserveEntry()) {
    BattleLoot loot{};
    if (CopyGuaranteedEnemyItemDrops(loot, items)) {
      list.PushReservedEntry(kScriptedLootDropper, loot);
    } else {
      list.ReleaseReservedEntry();
    }
  }
  if (list.IsEmpty()) {
    flow.ResumeAfterRewards();
    return;
  }
  flow.OpenScriptedLootList();
}

// decomp: BATTLE.PRG func_8008A6FC (src/BATTLE/BATTLE.PRG/146C.c:15466)
// Resetting the loot pages first is a port fix: room exit and a Combat Lab
// stop drop the menu's references before the entries are freed.
void ClearRoomLootList(LootList& list, LootFlowHost& flow) {
  flow.ResetLootPaging();
  list.Clear();
}

// decomp: BATTLE.PRG func_8008D508 (src/BATTLE/BATTLE.PRG/146C.c:16706)
std::optional<std::size_t> TreasureChestAtTile(
    std::span<const TreasureChest> chests, std::int32_t tile_x,
    std::int32_t tile_z, std::int32_t tile_layer) {
  const auto chest =
      std::find_if(chests.begin(), chests.end(), [&](const TreasureChest& c) {
        return c.tile_x == tile_x && c.tile_z == tile_z &&
               c.layer == tile_layer;
      });
  if (chest == chests.end()) return std::nullopt;
  return static_cast<std::size_t>(chest - chests.begin());
}

// decomp: BATTLE.PRG func_8008D710 (src/BATTLE/BATTLE.PRG/146C.c:16777)
void RestoreRoomChestStates(std::span<TreasureChest> chests,
                            ChestStateHost& host) {
  for (auto& chest : chests) {
    const auto flag =
        static_cast<std::int16_t>(chest.opened_flag + kChestOpenedFlagBase);
    if (host.ScriptFlag(flag)) {
      chest.is_open = 1;
      host.FinishLidRotation(chest.lid_rotation_id);
      host.SetTilePassability(chest, kOpenChestPassability);
    } else {
      chest.is_open = 0;
      host.SetTilePassability(chest, kClosedChestPassability);
    }
  }
}

// decomp: BATTLE.PRG func_8008E370 (src/BATTLE/BATTLE.PRG/146C.c:17164)
std::size_t RoomTreasureChests(std::optional<std::uint32_t> section_bytes) {
  return section_bytes ? *section_bytes / sizeof(TreasureChest) : 0;
}

// decomp: BATTLE.PRG loadMpdLootSection (src/BATTLE/BATTLE.PRG/146C.c:17268;
// was _loadMpdLootSection) The original wrote the first record even when the
// section was too short to hold one.
ItemsStatus LoadRoomChestLoot(std::span<TreasureChest> chests,
                              const BattleLoot& loot) {
  if (chests.empty()) return ItemsStatus::kNoChests;
  chests.front().loot = loot;
  return ItemsStatus::kOk;
}
}  // namespace VS::Items
