#pragma once

// Hand-maintained (tools/port/owned.csv).
#include <cstdint>
#include <optional>

#include "Battle/ResolutionContext.hpp"
#include "Battle/StatValues.hpp"
#include "Content/ActionCatalog.hpp"
#include "Items/ItemRecords.hpp"

namespace VS::Battle {

struct ActorStats;
struct HitResult;
}  // namespace VS::Battle

// Bindings from the battle actor records, Ashley's battle actor and the
// owned native inventory to the typed equipment statistics,
// growth, wear and recovery rules (EquipmentStats.hpp, EquipmentAffinity.hpp,
// EquipmentWear.hpp, Recovery.hpp), in the shapes the copied callers use.
// Each reports a refusal of the typed rule with a diagnostic; a null record,
// a missing Ashley or an actor id past the battle actor table changes nothing.
namespace VS::Items {
struct BladeItem;
struct GripItem;
struct ArmorItem;
struct GemItem;
void BuildLiveWeaponStatsFromParts(VS::Items::WeaponLoadout* target,
                                   const VS::Items::WeaponSpawnLoadout* source);
void BuildLiveShieldStatsFromParts(VS::Items::ShieldLoadout* target,
                                   const VS::Items::ShieldSpawnLoadout* source);
void BuildLiveAccessoryStatsFromPart(VS::Items::AccessorySpawnLoadout* target,
                                     const VS::Items::AccessoryInit* source);
void BuildLiveArmorStatsFromPart(VS::Items::ArmorLoadout* target,
                                 const VS::Items::ArmorInit* source);

void ReadLiveInventoryBladeStats(VS::Items::EquipmentPart* target,
                                 const BladeItem* source);
void ReadLiveInventoryGripStats(VS::Items::EquipmentPart* target,
                                const GripItem* source);
void ReadLiveInventoryArmorStats(VS::Items::EquipmentPart* target,
                                 const ArmorItem* source);
void ReadLiveInventoryGemStats(VS::Items::EquipmentPart* target,
                               const GemItem* source);

// The part references name slots of Ashley's inventory.
void LoadLiveInventoryWeaponStats(VS::Items::WeaponLoadout* target,
                                  std::optional<ItemHandle> source);
void LoadLiveInventoryShieldStats(VS::Items::ShieldLoadout* target,
                                  std::optional<ItemHandle> source);
void LoadLiveInventoryArmorStats(VS::Items::ArmorLoadout* target,
                                 std::optional<ItemHandle> source);
void LoadLiveInventoryAccessoryStats(VS::Items::AccessorySpawnLoadout* target,
                                     std::optional<ItemHandle> source);

// Equip Ashley (VS::Battle::characterState) from her inventory.
void EquipLiveAshleyWeapon(std::optional<ItemHandle> weapon);
void EquipLiveAshleyShield(std::optional<ItemHandle> shield);
void EquipLiveAshleyArmor(int body_part, std::optional<ItemHandle> armor);
void EquipLiveAshleyAccessory(std::optional<ItemHandle> accessory);

void WriteLiveInventoryBladeStats(BladeItem* target,
                                  const VS::Items::EquipmentPart* source);
void WriteLiveInventoryGripStats(GripItem* target,
                                 const VS::Items::EquipmentPart* source);
void WriteLiveInventoryGemStats(GemItem* target,
                                const VS::Items::EquipmentPart* source);
void WriteLiveInventoryArmorStats(ArmorItem* target,
                                  const VS::Items::EquipmentPart* source);

// Store a loadout back into `target` and the parts it references in
// Ashley's inventory.
void StoreLiveInventoryWeaponStats(ItemHandle target,
                                   VS::Items::WeaponLoadout* source);
void StoreLiveInventoryAccessoryStats(
    ItemHandle target, const VS::Items::AccessorySpawnLoadout* source);

void RebuildLiveArmorClassAffinity(VS::Battle::ActorStats* actor_stats,
                                   int limb_index);
void RebuildLiveShieldClassAffinity(VS::Battle::ActorStats* actor_stats);
void RebuildLiveWeaponClassAffinity(VS::Battle::ActorStats* actor_stats);

// The defender's weapon-drawn state comes from VS::Battle::actors and each
// limb's armour loss from the current resolution.
void ConsumeLiveHitEquipmentDp(const VS::Content::ActionRule* action,
                               VS::Battle::ActorStats* source,
                               VS::Battle::ActorStats* target, int amount,
                               const Battle::ResolutionContext& resolution);
void AccumulateLiveHitEquipmentPp(const VS::Content::ActionRule* action,
                                  VS::Battle::ActorStats* source_stats,
                                  VS::Battle::ActorStats* target_stats,
                                  int dp_amount);
void GrowLiveDefenderEquipmentRatings(const VS::Content::ActionRule* action,
                                      VS::Battle::ActorStats* defender_stats,
                                      int attacker_class_id,
                                      int attacker_affinity_id,
                                      int hit_limb_index);
void GrowLiveAttackerWeaponRatings(const VS::Content::ActionRule* action,
                                   VS::Battle::ActorStats* attacker_stats,
                                   int defender_class_id,
                                   int defender_affinity_id);

// BATTLE.PRG stores this address in its stat calculator table
// (VS::Battle::statCalculators[15]), so it keeps the table's signature. A hit
// index outside the action's hits recovers nothing.
VS::Battle::StatValue CalculateLiveItemRecovery(
    const VS::Content::ActionRule* action,
    VS::Battle::HitResult* attacker_result,
    VS::Battle::HitResult* target_result, int hit_index,
    int add_random_variation, VS::Battle::ResolutionContext& resolution);
}  // namespace VS::Items
