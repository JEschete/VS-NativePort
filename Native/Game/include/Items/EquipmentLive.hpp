#pragma once

// Hand-maintained (tools/port/owned.csv).
#include <cstdint>

#include "Battle/ResolutionContext.hpp"
#include "Battle/StatValues.hpp"
#include "Items/ItemRecords.hpp"

namespace VS::Battle {

struct ActionDefinition;
struct ActorStats;
struct HitResult;
}  // namespace VS::Battle

// Bindings from the battle actor records, Ashley's battle actor and the
// inventory (VS::Items::inventory) to the typed equipment statistics,
// growth, wear and recovery rules (EquipmentStats.hpp, EquipmentAffinity.hpp,
// EquipmentWear.hpp, Recovery.hpp), in the shapes the copied callers use.
// Each reports a refusal of the typed rule with a diagnostic; a null record,
// a missing Ashley or an actor id past the battle actor table changes nothing.
namespace VS::Items {
void BuildLiveWeaponStatsFromParts(VS::Items::WeaponLoadout* target,
                                   const VS::Items::WeaponSpawnLoadout* source);
void BuildLiveShieldStatsFromParts(VS::Items::ShieldLoadout* target,
                                   const VS::Items::ShieldSpawnLoadout* source);
void BuildLiveAccessoryStatsFromPart(VS::Items::AccessorySpawnLoadout* target,
                                     const VS::Items::AccessoryInit* source);
void BuildLiveArmorStatsFromPart(VS::Items::ArmorLoadout* target,
                                 const VS::Items::ArmorInit* source);

void ReadLiveInventoryBladeStats(VS::Items::EquipmentPart* target,
                                 const VS::Items::InventoryBlade* source);
void ReadLiveInventoryGripStats(VS::Items::EquipmentPart* target,
                                const VS::Items::InventoryGrip* source);
void ReadLiveInventoryArmorStats(VS::Items::EquipmentPart* target,
                                 const VS::Items::InventoryArmor* source);
void ReadLiveInventoryGemStats(VS::Items::EquipmentPart* target,
                               const VS::Items::InventoryGem* source);

// The part references name slots of Ashley's inventory.
void LoadLiveInventoryWeaponStats(VS::Items::WeaponLoadout* target,
                                  const VS::Items::InventoryWeapon* source);
void LoadLiveInventoryShieldStats(VS::Items::ShieldLoadout* target,
                                  const VS::Items::InventoryShield* source);
void LoadLiveInventoryArmorStats(VS::Items::ArmorLoadout* target,
                                 const VS::Items::InventoryArmor* source);
void LoadLiveInventoryAccessoryStats(VS::Items::AccessorySpawnLoadout* target,
                                     const VS::Items::InventoryArmor* source);

// Equip Ashley (VS::Battle::characterState) from her inventory.
void EquipLiveAshleyWeapon(const VS::Items::InventoryWeapon* weapon);
void EquipLiveAshleyShield(const VS::Items::InventoryShield* shield);
void EquipLiveAshleyArmor(int body_part,
                          const VS::Items::InventoryArmor* armor);
void EquipLiveAshleyAccessory(const VS::Items::InventoryArmor* accessory);

void WriteLiveInventoryBladeStats(VS::Items::InventoryBlade* target,
                                  const VS::Items::EquipmentPart* source);
void WriteLiveInventoryGripStats(VS::Items::InventoryGrip* target,
                                 const VS::Items::EquipmentPart* source);
void WriteLiveInventoryGemStats(VS::Items::InventoryGem* target,
                                const VS::Items::EquipmentPart* source);
void WriteLiveInventoryArmorStats(VS::Items::InventoryArmor* target,
                                  const VS::Items::EquipmentPart* source);

// Store a loadout back into `target` and the parts it references in
// Ashley's inventory.
void StoreLiveInventoryWeaponStats(VS::Items::InventoryWeapon* target,
                                   VS::Items::WeaponLoadout* source);
void StoreLiveInventoryAccessoryStats(
    VS::Items::InventoryArmor* target,
    const VS::Items::AccessorySpawnLoadout* source);

void RebuildLiveArmorClassAffinity(VS::Battle::ActorStats* actor_stats,
                                   int limb_index);
void RebuildLiveShieldClassAffinity(VS::Battle::ActorStats* actor_stats);
void RebuildLiveWeaponClassAffinity(VS::Battle::ActorStats* actor_stats);

// The defender's weapon-drawn state comes from VS::Battle::actors and each
// limb's armour loss from the current resolution.
void ConsumeLiveHitEquipmentDp(const VS::Battle::ActionDefinition* action,
                               VS::Battle::ActorStats* source,
                               VS::Battle::ActorStats* target, int amount,
                               const Battle::ResolutionContext& resolution);
void AccumulateLiveHitEquipmentPp(const VS::Battle::ActionDefinition* action,
                                  VS::Battle::ActorStats* source_stats,
                                  VS::Battle::ActorStats* target_stats,
                                  int dp_amount);
void GrowLiveDefenderEquipmentRatings(
    const VS::Battle::ActionDefinition* action,
    VS::Battle::ActorStats* defender_stats, int attacker_class_id,
    int attacker_affinity_id, int hit_limb_index);
void GrowLiveAttackerWeaponRatings(const VS::Battle::ActionDefinition* action,
                                   VS::Battle::ActorStats* attacker_stats,
                                   int defender_class_id,
                                   int defender_affinity_id);

// BATTLE.PRG stores this address in its stat calculator table
// (VS::Battle::statCalculators[15]), so it keeps the table's signature. A hit
// index outside the action's hits recovers nothing.
VS::Battle::StatValue CalculateLiveItemRecovery(
    VS::Battle::ActionDefinition* action,
    VS::Battle::HitResult* attacker_result,
    VS::Battle::HitResult* target_result, int hit_index,
    int add_random_variation, VS::Battle::ResolutionContext& resolution);
}  // namespace VS::Items
