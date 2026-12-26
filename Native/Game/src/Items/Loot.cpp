// Hand-maintained (tools/port/owned.csv).
#include "Items/Loot.hpp"  // NOLINT(build/include): native C++ interface.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "Core/Diagnostics.hpp"
#include "Core/Log.hpp"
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

bool Copied(const std::expected<void, std::string>& result) {
  if (result) return true;
  Core::LogWarn("items", "Loot conversion refused: {}", result.error());
  return false;
}

bool CopyPresentGems(std::vector<std::optional<GemItem>>& looted,
                     std::span<const EquipmentPart, kWeaponGemCount> base,
                     const Content::ItemCatalog& catalog) {
  looted.resize(base.size());
  for (std::size_t i = 0; i < kWeaponGemCount; ++i) {
    if (!HasEquipment(base[i])) continue;
    GemItem gem;
    if (!Copied(WriteInventoryGemStats(gem, base[i], catalog))) return false;
    looted[i] = std::move(gem);
  }
  return true;
}

bool RollWeaponDrop(LootedWeapon& looted, const WeaponLoadout& base,
                    DropChance chance, ItemRandom& random,
                    const Content::ItemCatalog& catalog) {
  if (!DrawDrops(chance, random)) return false;
  LootedWeapon next;
  if (!Copied(WriteInventoryBladeStats(next.blade, base.blade, catalog)) ||
      !Copied(WriteInventoryGripStats(next.grip, base.grip, catalog)) ||
      !CopyPresentGems(next.gems, base.gems, catalog)) {
    return false;
  }
  next.name = base.name;
  next.header.difficulty_flags = kLootDropped;
  looted = std::move(next);
  return true;
}

bool RollShieldDrop(LootedShield& looted, const ShieldLoadout& base,
                    DropChance chance, ItemRandom& random,
                    const Content::ItemCatalog& catalog) {
  if (!DrawDrops(chance, random)) return false;
  LootedShield next;
  if (!Copied(WriteInventoryArmorStats(next.shield, base.base, catalog)) ||
      !CopyPresentGems(next.gems, base.gems, catalog)) {
    return false;
  }
  next.header.difficulty_flags = kLootDropped;
  looted = std::move(next);
  return true;
}

bool RollAccessoryDrop(LootedArmor& looted, const AccessorySpawnLoadout& base,
                       DropChance chance, ItemRandom& random,
                       const Content::ItemCatalog& catalog) {
  if (!DrawDrops(chance, random)) return false;
  LootedArmor next;
  if (!Copied(WriteInventoryArmorStats(next.armor, base.accessory, catalog))) {
    return false;
  }
  next.header.difficulty_flags = kLootDropped;
  looted = std::move(next);
  return true;
}

bool RollArmorDrop(std::span<LootedArmor, kLootArmorSlots> looted,
                   const ArmorLoadout& base, DropChance chance,
                   ItemRandom& random, const Content::ItemCatalog& catalog) {
  if (!DrawDrops(chance, random)) return false;
  const auto empty = std::find_if(
      looted.begin(), looted.end(),
      [](const LootedArmor& slot) { return slot.armor.definition.empty(); });
  if (empty == looted.end()) return false;
  LootedArmor next;
  if (!Copied(WriteInventoryArmorStats(next.armor, base.armor, catalog))) {
    return false;
  }
  next.header.difficulty_flags = kLootDropped;
  *empty = std::move(next);
  return true;
}

std::optional<MiscItem> MiscDrop(std::uint16_t id, std::string_view identity,
                                 std::uint8_t count,
                                 const Content::ItemCatalog& catalog) {
  if ((id == 0 && identity.empty()) || count == 0) return std::nullopt;
  const auto reference =
      identity.empty() ? catalog.FindLegacy(id) : catalog.Find(identity);
  const auto* definition = reference ? catalog.Get(*reference) : nullptr;
  if (definition == nullptr || (!identity.empty() && id != 0) ||
      definition->kind < Content::ItemKind::kConsumable) {
    Core::LogWarn("items", "Invalid miscellaneous loot '{}' (import {})",
                  identity, id);
    return std::nullopt;
  }
  return MiscItem{.definition = definition->id, .count = count};
}

}  // namespace

// decomp: BATTLE.PRG dropWeaponRand (src/BATTLE/BATTLE.PRG/146C.c:1251; was
// _dropWeaponRand)
bool RollEnemyWeaponDrop(LootedWeapon& looted, const WeaponLoadout& base,
                         ItemRandom& random,
                         const Content::ItemCatalog& catalog) {
  return RollWeaponDrop(looted, base, LegacyDropChance(base.drop_rate), random,
                        catalog);
}

// decomp: BATTLE.PRG dropShieldRand (src/BATTLE/BATTLE.PRG/146C.c:1275; was
// _dropShieldRand)
bool RollEnemyShieldDrop(LootedShield& looted, const ShieldLoadout& base,
                         ItemRandom& random,
                         const Content::ItemCatalog& catalog) {
  return RollShieldDrop(looted, base, LegacyDropChance(base.drop_rate), random,
                        catalog);
}

// decomp: BATTLE.PRG dropAccessoryRand (src/BATTLE/BATTLE.PRG/146C.c:1295; was
// _dropAccessoryRand)
bool RollEnemyAccessoryDrop(LootedArmor& looted,
                            const AccessorySpawnLoadout& base,
                            ItemRandom& random,
                            const Content::ItemCatalog& catalog) {
  return RollAccessoryDrop(looted, base, LegacyDropChance(base.drop_rate),
                           random, catalog);
}

// decomp: BATTLE.PRG dropArmorRand (src/BATTLE/BATTLE.PRG/146C.c:1308; was
// _dropArmorRand)
bool RollEnemyArmorDrop(std::span<LootedArmor, kLootArmorSlots> looted,
                        const ArmorLoadout& base, ItemRandom& random,
                        const Content::ItemCatalog& catalog) {
  return RollArmorDrop(looted, base, LegacyDropChance(base.drop_rate), random,
                       catalog);
}

// decomp: BATTLE.PRG dropMisc (src/BATTLE/BATTLE.PRG/146C.c:1327; was
// _dropMisc)
bool CopyGuaranteedEnemyItemDrops(BattleLoot& looted,
                                  std::span<const MiscItemStack> base,
                                  const Content::ItemCatalog& catalog) {
  // The random result follows all guaranteed slots, including empty ones.
  LootedItem random;
  if (!looted.misc.empty()) random = std::move(looted.misc.back());
  looted.misc.assign(std::max(kGuaranteedDropCount, base.size()) + 1, {});
  looted.misc.back() = std::move(random);
  bool dropped = false;
  for (std::size_t i = 0; i < base.size(); ++i) {
    const auto value =
        MiscDrop(base[i].id, base[i].definition, base[i].count, catalog);
    if (!value) continue;
    looted.misc[i] = {.difficulty_flags = kLootDropped, .item = *value};
    dropped = true;
  }
  return dropped;
}

// decomp: BATTLE.PRG dropMiscRand (src/BATTLE/BATTLE.PRG/146C.c:1348; was
// _dropMiscRand)
bool RollEnemyItemDrop(BattleLoot& looted, const MiscItemDrop& base,
                       ItemRandom& random,
                       const Content::ItemCatalog& catalog) {
  if ((base.id == 0 && base.definition.empty()) ||
      !DrawDrops(LegacyDropChance(base.drop_rate), random)) {
    return false;
  }
  const auto value = MiscDrop(base.id, base.definition, 1, catalog);
  if (!value) return false;
  if (looted.misc.size() < kLootItemSlots) looted.misc.resize(kLootItemSlots);
  looted.misc.back() = {.difficulty_flags = kLootDropped, .item = *value};
  return true;
}

// decomp: BATTLE.PRG dropLoot (src/BATTLE/BATTLE.PRG/146C.c:1363; was
// _dropLoot) The original rolled into the reserved node; an enemy already
// listed (or one that dropped nothing) gives the node back.
void QueueEnemyLoot(const EnemyDrops& enemy, LootList& list, ItemRandom& random,
                    const Content::ItemCatalog& catalog) {
  if (enemy.limb_armor.size() != enemy.equipment_drop_chances.armor.size()) {
    Core::Errorf("items", "Enemy %d has %zu armor parts but %zu drop chances",
                 enemy.actor_id, enemy.limb_armor.size(),
                 enemy.equipment_drop_chances.armor.size());
    return;
  }
  if (!list.ReserveEntry()) return;
  BattleLoot loot{};
  bool dropped =
      RollWeaponDrop(loot.weapon, enemy.weapon,
                     enemy.equipment_drop_chances.weapon, random, catalog);
  dropped |=
      RollShieldDrop(loot.shield, enemy.shield,
                     enemy.equipment_drop_chances.shield, random, catalog);
  dropped |= RollAccessoryDrop(loot.accessory, enemy.accessory,
                               enemy.equipment_drop_chances.accessory, random,
                               catalog);
  for (std::size_t limb = 0; limb < enemy.limb_armor.size(); ++limb) {
    const auto& armor = enemy.limb_armor[limb];
    if (HasEquipment(armor.armor)) {
      dropped |= RollArmorDrop(loot.armor, armor,
                               enemy.equipment_drop_chances.armor[limb], random,
                               catalog);
    }
  }
  dropped |=
      CopyGuaranteedEnemyItemDrops(loot, enemy.guaranteed_items, catalog);
  dropped |= RollEnemyItemDrop(loot, enemy.random_item, random, catalog);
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
    LootFlowHost& flow, const Content::ItemCatalog& catalog) {
  if (list.ReserveEntry()) {
    BattleLoot loot{};
    if (CopyGuaranteedEnemyItemDrops(loot, items, catalog)) {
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
  return section_bytes ? *section_bytes / layout::kTreasureChestBytes : 0;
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
