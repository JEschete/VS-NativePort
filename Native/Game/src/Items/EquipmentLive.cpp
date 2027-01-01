// Hand-maintained (tools/port/owned.csv).
// Live binding for the equipment statistics, growth, wear and recovery rules
// (EquipmentStats.hpp, EquipmentAffinity.hpp, EquipmentWear.hpp,
// Recovery.hpp): the battle actor records, Ashley's battle actor and the
// owned native inventory.
#include "Items/EquipmentLive.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>

#include "Battle/AbilityState.hpp"
#include "Battle/Feedback.hpp"
#include "Battle/FloatingLabelPlacementLive.hpp"
#include "Battle/Hit.hpp"
#include "Battle/StatusEffects.hpp"
#include "Content/ActionCatalog.hpp"
#include "Items/EquipmentAffinity.hpp"
#include "Items/EquipmentStats.hpp"
#include "Items/EquipmentWear.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/ItemRecords.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Items/Recovery.hpp"

namespace VS::Items {
namespace {
using Live::AshleyStats;
using Live::LiveEquipStatusHost;
using Live::WarnNullRecord;
using Live::WarnRefusal;

// The game's random draws and Ashley's stat-change notices
// (vs_battle_queueStatChangeLabel: 1 raises a stat, 0x80000001 lowers it).
class LiveGrowthHost final : public EquipmentGrowthHost {
 public:
  std::int32_t NextBounded(std::int32_t bound) override {
    return random_.NextBounded(bound);
  }
  std::int32_t NextAveraged(std::int32_t bound) override {
    return random_.NextAveraged(bound);
  }
  void QueueStatChange(std::int32_t label, std::int32_t stat,
                       StatChange change) override {
    constexpr auto kLowered = static_cast<std::int32_t>(0x80000001U);
    Battle::LiveQueueEquipmentStatChange(
        label, stat, change == StatChange::kIncrease ? 1 : kLowered);
  }

 private:
  Live::LiveItemRandom random_;
};

}  // namespace

// decomp: BATTLE.PRG vs_battle_applyWeaponStats
// (src/BATTLE/BATTLE.PRG/146C.c:624)
void BuildLiveWeaponStatsFromParts(
    VS::Items::WeaponLoadout* target,
    const VS::Items::WeaponSpawnLoadout* source) {
  if (target == nullptr || source == nullptr) {
    WarnNullRecord("BuildWeaponStatsFromParts");
    return;
  }
  auto weapon = *target;
  WarnRefusal("BuildWeaponStatsFromParts",
              BuildWeaponStatsFromParts(weapon, *source));
  *target = weapon;
}

// decomp: BATTLE.PRG vs_battle_applyShieldStats
// (src/BATTLE/BATTLE.PRG/146C.c:683)
void BuildLiveShieldStatsFromParts(
    VS::Items::ShieldLoadout* target,
    const VS::Items::ShieldSpawnLoadout* source) {
  if (target == nullptr || source == nullptr) {
    WarnNullRecord("BuildShieldStatsFromParts");
    return;
  }
  auto shield = *target;
  BuildShieldStatsFromParts(shield, *source);
  *target = shield;
}

// decomp: BATTLE.PRG applyAccessoryStats (src/BATTLE/BATTLE.PRG/146C.c:734; was
// _applyAccessoryStats)
void BuildLiveAccessoryStatsFromPart(VS::Items::AccessorySpawnLoadout* target,
                                     const VS::Items::AccessoryInit* source) {
  if (target == nullptr || source == nullptr) {
    WarnNullRecord("BuildAccessoryStatsFromPart");
    return;
  }
  auto accessory = *target;
  BuildAccessoryStatsFromPart(accessory, *source);
  *target = accessory;
}

// decomp: BATTLE.PRG applyArmorStats (src/BATTLE/BATTLE.PRG/146C.c:759; was
// _applyArmorStats)
void BuildLiveArmorStatsFromPart(VS::Items::ArmorLoadout* target,
                                 const VS::Items::ArmorInit* source) {
  if (target == nullptr || source == nullptr) {
    WarnNullRecord("BuildArmorStatsFromPart");
    return;
  }
  auto armor = *target;
  BuildArmorStatsFromPart(armor, *source);
  *target = armor;
}

// decomp: BATTLE.PRG vs_battle_copyInventoryBladeStats
// (src/BATTLE/BATTLE.PRG/146C.c:796)
void ReadLiveInventoryBladeStats(VS::Items::EquipmentPart* target,
                                 const BladeItem* source) {
  if (target == nullptr || source == nullptr) {
    WarnNullRecord("ReadInventoryBladeStats");
    return;
  }
  WarnRefusal(
      "ReadInventoryBladeStats",
      ReadInventoryBladeStats(*target, *source, LiveInventory().Items()));
}

// decomp: BATTLE.PRG vs_battle_copyInventoryGripStats
// (src/BATTLE/BATTLE.PRG/146C.c:832)
void ReadLiveInventoryGripStats(VS::Items::EquipmentPart* target,
                                const GripItem* source) {
  if (target == nullptr || source == nullptr) {
    WarnNullRecord("ReadInventoryGripStats");
    return;
  }
  WarnRefusal(
      "ReadInventoryGripStats",
      ReadInventoryGripStats(*target, *source, LiveInventory().Items()));
}

// decomp: BATTLE.PRG vs_battle_copyInventoryArmorStats
// (src/BATTLE/BATTLE.PRG/146C.c:850)
void ReadLiveInventoryArmorStats(VS::Items::EquipmentPart* target,
                                 const ArmorItem* source) {
  if (target == nullptr || source == nullptr) {
    WarnNullRecord("ReadInventoryArmorStats");
    return;
  }
  WarnRefusal(
      "ReadInventoryArmorStats",
      ReadInventoryArmorStats(*target, *source, LiveInventory().Items()));
}

// decomp: BATTLE.PRG vs_battle_copyInventoryGemStats
// (src/BATTLE/BATTLE.PRG/146C.c:886)
void ReadLiveInventoryGemStats(VS::Items::EquipmentPart* target,
                               const GemItem* source) {
  if (target == nullptr || source == nullptr) {
    WarnNullRecord("ReadInventoryGemStats");
    return;
  }
  WarnRefusal("ReadInventoryGemStats",
              ReadInventoryGemStats(*target, *source, LiveInventory().Items()));
}

// decomp: BATTLE.PRG vs_battle_applyWeapon (src/BATTLE/BATTLE.PRG/146C.c:907)
void LoadLiveInventoryWeaponStats(VS::Items::WeaponLoadout* target,
                                  std::optional<ItemHandle> source) {
  if (target == nullptr) {
    WarnNullRecord("LoadInventoryWeaponStats");
    return;
  }
  auto weapon = *target;
  WarnRefusal("LoadInventoryWeaponStats",
              LoadInventoryWeaponStats(weapon, source, LiveInventory()));
  *target = weapon;
}

// decomp: BATTLE.PRG vs_battle_applyShield (src/BATTLE/BATTLE.PRG/146C.c:945)
void LoadLiveInventoryShieldStats(VS::Items::ShieldLoadout* target,
                                  std::optional<ItemHandle> source) {
  if (target == nullptr) {
    WarnNullRecord("LoadInventoryShieldStats");
    return;
  }
  auto shield = *target;
  WarnRefusal("LoadInventoryShieldStats",
              LoadInventoryShieldStats(shield, source, LiveInventory()));
  *target = shield;
}

// decomp: BATTLE.PRG vs_battle_applyArmor (src/BATTLE/BATTLE.PRG/146C.c:971)
void LoadLiveInventoryArmorStats(VS::Items::ArmorLoadout* target,
                                 std::optional<ItemHandle> source) {
  if (target == nullptr) {
    WarnNullRecord("LoadInventoryArmorStats");
    return;
  }
  auto armor = *target;
  WarnRefusal("LoadInventoryArmorStats",
              LoadInventoryArmorStats(armor, source, LiveInventory()));
  *target = armor;
}

// decomp: BATTLE.PRG vs_battle_applyAccessory
// (src/BATTLE/BATTLE.PRG/146C.c:988)
void LoadLiveInventoryAccessoryStats(VS::Items::AccessorySpawnLoadout* target,
                                     std::optional<ItemHandle> source) {
  if (target == nullptr) {
    WarnNullRecord("LoadInventoryAccessoryStats");
    return;
  }
  auto accessory = *target;
  WarnRefusal("LoadInventoryAccessoryStats",
              LoadInventoryAccessoryStats(accessory, source, LiveInventory()));
  *target = accessory;
}

// decomp: BATTLE.PRG vs_battle_equipWeapon (src/BATTLE/BATTLE.PRG/146C.c:1035)
bool EquipLiveAshleyWeapon(std::optional<ItemHandle> weapon) {
  auto* stats = AshleyStats("EquipAshleyWeapon");
  if (stats == nullptr) return false;
  auto& actor = *VS::Battle::characterState;
  auto ashley = Live::ToAshleyWeapon(*stats, actor);
  LiveEquipStatusHost host(
      *stats, [&] { Live::CommitAshleyWeapon(*stats, actor, ashley); });
  const auto status = EquipAshleyWeapon(ashley, weapon, LiveInventory(), host);
  if (status) host.Finish();
  WarnRefusal("EquipAshleyWeapon", status);
  return status.has_value();
}

// decomp: BATTLE.PRG vs_battle_equipShield (src/BATTLE/BATTLE.PRG/146C.c:1060)
bool EquipLiveAshleyShield(std::optional<ItemHandle> shield) {
  auto* stats = AshleyStats("EquipAshleyShield");
  if (stats == nullptr) return false;
  auto loadout = stats->shield;
  LiveEquipStatusHost host(*stats, [&] { stats->shield = loadout; });
  const auto status = EquipAshleyShield(loadout, shield, LiveInventory(), host);
  if (status) host.Finish();
  WarnRefusal("EquipAshleyShield", status);
  return status.has_value();
}

// decomp: BATTLE.PRG vs_battle_equipArmor (src/BATTLE/BATTLE.PRG/146C.c:1068)
bool EquipLiveAshleyArmor(int body_part, std::optional<ItemHandle> armor) {
  auto* stats = AshleyStats("EquipAshleyArmor");
  if (stats == nullptr) return false;
  if (stats->limbs.size() < kLimbCount) {
    WarnRefusal("EquipAshleyArmor", ItemsStatus::kBodyPartOutOfRange);
    return false;
  }
  std::array<ArmorLoadout, kLimbCount> limb_armor{};
  for (std::size_t i = 0; i < kLimbCount; ++i) {
    limb_armor[i] = stats->limbs[i].armor;
  }
  LiveEquipStatusHost host(*stats, [&] {
    for (std::size_t i = 0; i < kLimbCount; ++i) {
      stats->limbs[i].armor = limb_armor[i];
    }
  });
  const auto status =
      EquipAshleyArmor(limb_armor, body_part, armor, LiveInventory(), host);
  if (status) host.Finish();
  WarnRefusal("EquipAshleyArmor", status);
  return status.has_value();
}

// decomp: BATTLE.PRG vs_battle_equipAccessory
// (src/BATTLE/BATTLE.PRG/146C.c:1076)
bool EquipLiveAshleyAccessory(std::optional<ItemHandle> accessory) {
  auto* stats = AshleyStats("EquipAshleyAccessory");
  if (stats == nullptr) return false;
  auto loadout = stats->accessory;
  LiveEquipStatusHost host(*stats, [&] { stats->accessory = loadout; });
  const auto status =
      EquipAshleyAccessory(loadout, accessory, LiveInventory(), host);
  if (status) host.Finish();
  WarnRefusal("EquipAshleyAccessory", status);
  return status.has_value();
}

// decomp: BATTLE.PRG vs_battle_copyUiBladeStats
// (src/BATTLE/BATTLE.PRG/146C.c:1084)
void WriteLiveInventoryBladeStats(BladeItem* target,
                                  const VS::Items::EquipmentPart* source) {
  if (target == nullptr || source == nullptr) {
    WarnNullRecord("WriteInventoryBladeStats");
    return;
  }
  WarnRefusal(
      "WriteInventoryBladeStats",
      WriteInventoryBladeStats(*target, *source, LiveInventory().Items()));
}

// decomp: BATTLE.PRG vs_battle_copyUiGripStats
// (src/BATTLE/BATTLE.PRG/146C.c:1119)
void WriteLiveInventoryGripStats(GripItem* target,
                                 const VS::Items::EquipmentPart* source) {
  if (target == nullptr || source == nullptr) {
    WarnNullRecord("WriteInventoryGripStats");
    return;
  }
  WarnRefusal(
      "WriteInventoryGripStats",
      WriteInventoryGripStats(*target, *source, LiveInventory().Items()));
}

// decomp: BATTLE.PRG vs_battle_copyUiGemStats
// (src/BATTLE/BATTLE.PRG/146C.c:1136)
void WriteLiveInventoryGemStats(GemItem* target,
                                const VS::Items::EquipmentPart* source) {
  if (target == nullptr || source == nullptr) {
    WarnNullRecord("WriteInventoryGemStats");
    return;
  }
  WarnRefusal(
      "WriteInventoryGemStats",
      WriteInventoryGemStats(*target, *source, LiveInventory().Items()));
}

// decomp: BATTLE.PRG copyUiEquipmentStats
// (src/BATTLE/BATTLE.PRG/146C.c:1156; was vs_battle_copyUiEquipmentStats)
void WriteLiveInventoryArmorStats(ArmorItem* target,
                                  const VS::Items::EquipmentPart* source) {
  if (target == nullptr || source == nullptr) {
    WarnNullRecord("WriteInventoryArmorStats");
    return;
  }
  WarnRefusal(
      "WriteInventoryArmorStats",
      WriteInventoryArmorStats(*target, *source, LiveInventory().Items()));
}

// decomp: BATTLE.PRG vs_battle_copyUiWeaponStats
// (src/BATTLE/BATTLE.PRG/146C.c:1191)
void StoreLiveInventoryWeaponStats(ItemHandle target,
                                   VS::Items::WeaponLoadout* source) {
  if (source == nullptr) {
    WarnNullRecord("StoreInventoryWeaponStats");
    return;
  }
  auto weapon = *source;
  const auto status =
      StoreInventoryWeaponStats(target, weapon, LiveInventory());
  if (status) *source = weapon;
  WarnRefusal("StoreInventoryWeaponStats", status);
}

// decomp: BATTLE.PRG vs_battle_copyUiAccessoryStats
// (src/BATTLE/BATTLE.PRG/146C.c:1244)
void StoreLiveInventoryAccessoryStats(
    ItemHandle target, const VS::Items::AccessorySpawnLoadout* source) {
  if (source == nullptr) {
    WarnNullRecord("StoreInventoryAccessoryStats");
    return;
  }
  WarnRefusal("StoreInventoryAccessoryStats",
              StoreInventoryAccessoryStats(target, *source, LiveInventory()));
}

// decomp: BATTLE.PRG calculateArmorClassAffinity
// (src/BATTLE/BATTLE.PRG/146C.c:9572; was _calculateArmorClassAffinity)
void RebuildLiveArmorClassAffinity(VS::Battle::ActorStats* actor_stats,
                                   int limb_index) {
  if (actor_stats == nullptr) {
    WarnNullRecord("RebuildArmorClassAffinity");
    return;
  }
  if (limb_index < 0 ||
      static_cast<std::size_t>(limb_index) >= actor_stats->limbs.size()) {
    WarnRefusal("RebuildArmorClassAffinity", ItemsStatus::kBodyPartOutOfRange);
    return;
  }
  auto& limb_armor = actor_stats->limbs[limb_index].armor;
  auto armor = limb_armor;
  RebuildArmorClassAffinity(armor);
  limb_armor = armor;
}

// decomp: BATTLE.PRG calculateShieldClassAffinity
// (src/BATTLE/BATTLE.PRG/146C.c:9590; was _calculateShieldClassAffinity)
void RebuildLiveShieldClassAffinity(VS::Battle::ActorStats* actor_stats) {
  if (actor_stats == nullptr) {
    WarnNullRecord("RebuildShieldClassAffinity");
    return;
  }
  auto shield = actor_stats->shield;
  RebuildShieldClassAffinity(shield);
  actor_stats->shield = shield;
}

// decomp: BATTLE.PRG calculateWeaponClassAffinity
// (src/BATTLE/BATTLE.PRG/146C.c:9612; was _calculateWeaponClassAffinity)
void RebuildLiveWeaponClassAffinity(VS::Battle::ActorStats* actor_stats) {
  if (actor_stats == nullptr) {
    WarnNullRecord("RebuildWeaponClassAffinity");
    return;
  }
  auto weapon = actor_stats->weapon;
  RebuildWeaponClassAffinity(weapon);
  actor_stats->weapon = weapon;
}

// decomp: BATTLE.PRG adjustDpPp (src/BATTLE/BATTLE.PRG/146C.c:10624; was
// _adjustDpPp) The attacker's weapon and the defender's shield and armour are
// disjoint, so an actor hitting itself commits both sides.
void ConsumeLiveHitEquipmentDp(const VS::Content::ActionRule* action,
                               VS::Battle::ActorStats* source,
                               VS::Battle::ActorStats* target, int amount,
                               const Battle::ResolutionContext& resolution) {
  if (action == nullptr || source == nullptr || target == nullptr) {
    WarnNullRecord("ConsumeHitEquipmentDp");
    return;
  }
  auto weapon = source->weapon;
  auto defender = Live::ToDefender(*target);
  if (resolution.limb_armor_dp_loss.size() < defender.limbs.size()) {
    WarnRefusal("ConsumeHitEquipmentDp", ItemsStatus::kHitLimbOutOfRange);
    return;
  }
  const auto loss =
      std::span(resolution.limb_armor_dp_loss).first(defender.limbs.size());
  const auto status = ConsumeHitEquipmentDp(Live::ToItemAction(*action), weapon,
                                            defender, loss, amount);
  source->weapon = weapon;
  Live::CommitDefender(*target, defender);
  WarnRefusal("ConsumeHitEquipmentDp", status);
}

// decomp: BATTLE.PRG func_800803A4 (src/BATTLE/BATTLE.PRG/146C.c:10656)
void AccumulateLiveHitEquipmentPp(const VS::Content::ActionRule* action,
                                  VS::Battle::ActorStats* source_stats,
                                  VS::Battle::ActorStats* target_stats,
                                  int dp_amount) {
  if (action == nullptr || source_stats == nullptr || target_stats == nullptr) {
    WarnNullRecord("AccumulateHitEquipmentPp");
    return;
  }
  auto weapon = source_stats->weapon;
  auto defender = Live::ToDefender(*target_stats);
  const auto status = AccumulateHitEquipmentPp(Live::ToItemAction(*action),
                                               weapon, defender, dp_amount);
  source_stats->weapon = weapon;
  Live::CommitDefender(*target_stats, defender);
  WarnRefusal("AccumulateHitEquipmentPp", status);
}

// decomp: BATTLE.PRG func_80080C9C (src/BATTLE/BATTLE.PRG/146C.c:11090)
void GrowLiveDefenderEquipmentRatings(const VS::Content::ActionRule* action,
                                      VS::Battle::ActorStats* defender_stats,
                                      int attacker_class_id,
                                      int attacker_affinity_id,
                                      int hit_limb_index) {
  if (action == nullptr || defender_stats == nullptr) {
    WarnNullRecord("GrowDefenderEquipmentRatings");
    return;
  }
  auto defender = Live::ToDefender(*defender_stats);
  LiveGrowthHost host;
  const auto status = GrowDefenderEquipmentRatings(
      Live::ToItemAction(*action), defender,
      HitRatings{.class_id = attacker_class_id,
                 .affinity_id = attacker_affinity_id},
      hit_limb_index, host);
  Live::CommitDefender(*defender_stats, defender);
  WarnRefusal("GrowDefenderEquipmentRatings", status);
}

// decomp: BATTLE.PRG func_80080F78 (src/BATTLE/BATTLE.PRG/146C.c:11112)
void GrowLiveAttackerWeaponRatings(const VS::Content::ActionRule* action,
                                   VS::Battle::ActorStats* attacker_stats,
                                   int defender_class_id,
                                   int defender_affinity_id) {
  if (action == nullptr || attacker_stats == nullptr) {
    WarnNullRecord("GrowAttackerWeaponRatings");
    return;
  }
  auto weapon = attacker_stats->weapon;
  LiveGrowthHost host;
  const auto status = GrowAttackerWeaponRatings(
      Live::ToItemAction(*action), weapon, attacker_stats->actor_id == 0,
      HitRatings{.class_id = defender_class_id,
                 .affinity_id = defender_affinity_id},
      host);
  attacker_stats->weapon = weapon;
  WarnRefusal("GrowAttackerWeaponRatings", status);
}

// decomp: BATTLE.PRG itemRecovery (src/BATTLE/BATTLE.PRG/146C.c:12032; was
// _itemRecovery)
VS::Battle::StatValue CalculateLiveItemRecovery(
    const VS::Content::ActionRule* action,
    VS::Battle::HitResult* /*attacker_result*/,
    VS::Battle::HitResult* /*target_result*/, int hit_index,
    int add_random_variation, VS::Battle::ResolutionContext&) {
  if (action == nullptr) {
    WarnNullRecord("CalculateItemRecovery");
    return 0;
  }
  Live::LiveItemRandom random;
  const auto recovery = CalculateItemRecovery(
      *action, hit_index, add_random_variation != 0, random);
  if (!recovery.has_value()) {
    WarnRefusal("CalculateItemRecovery", ItemsStatus::kHitIndexOutOfRange);
    return 0;
  }
  return *recovery;
}
}  // namespace VS::Items
