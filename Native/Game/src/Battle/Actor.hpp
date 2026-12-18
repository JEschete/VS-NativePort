#pragma once
// Battle actors: the actor list node, its stats block (limbs, equipment,
// limb actions and statuses) and the per-limb records inside it.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "Items/ItemRecords.hpp"

namespace VS::Actors {
enum class SpawnedActor : std::uint64_t;
struct ActorRecord;
struct ActorModelSlot;
struct ModelInstance;
}  // namespace VS::Actors

namespace VS::Battle {

struct ActorStats;

inline constexpr std::size_t kActorArgumentBytes = sizeof(std::int32_t);

// Actor::command_arg1, read as bytes, halves or one word.
union ActorCommandArgument {
  std::array<std::uint8_t, kActorArgumentBytes> bytes;
  std::array<std::uint16_t, 2> halves;
  std::int32_t word;
};

// Actor::last_trigger_tile, read as bytes or one word.
union ActorTriggerTile {
  std::array<std::uint8_t, kActorArgumentBytes> bytes;
  std::int32_t word;
};

inline constexpr std::size_t kActorEquipmentModelCount = 2;

// One battle actor: the list link, the scripted command, the spawn and
// equipment state, the AI groups and the stats and model it owns.
// decomp: Actor (src/BATTLE/BATTLE.PRG/actor.h:104-150; formerly
// vs_battle_actor)
struct Actor {
  VS::Actors::SpawnedActor next;
  std::int32_t id;
  std::uint8_t command_state;
  std::uint8_t command_opcode;
  std::uint8_t command_target;
  std::uint8_t command_flags;
  std::int32_t command_arg0;
  ActorCommandArgument command_arg1;
  std::int32_t command_arg2;
  std::uint16_t model_id;
  std::uint16_t sub_type;
  std::uint16_t kind;
  std::uint8_t facing;
  std::uint8_t combat_pose;
  std::int32_t weapon_drawn;
  std::uint8_t interaction_flags;
  std::uint8_t equipped_weapon_category;
  std::uint8_t retain_after_defeat;
  std::uint8_t room_spawn_index;
  std::uint8_t defeated;
  std::uint8_t kill_counted;
  std::uint8_t blade_id;
  std::uint8_t shield_id;
  ActorTriggerTile last_trigger_tile;
  std::uint32_t ai_group : 4;
  std::uint32_t reserved30_bit4 : 5;
  std::uint32_t ai_linked_group : 5;
  std::uint32_t reserved31_bit6 : 18;
  std::int32_t spawn_ai_settings;
  std::int32_t ai_settings;
  ActorStats* stats;
  std::int32_t allocation_kind;
  VS::Actors::ModelInstance* model;
  std::array<VS::Actors::ActorModelSlot*, kActorEquipmentModelCount>
      equipment_models;
  VS::Actors::ActorRecord* second_body;
};

// One limb action slot: the action and its effect model.
// decomp: Actor_unk8C0 (src/BATTLE/BATTLE.PRG/actor.h:12-17; formerly
// vs_battle_actor_unk8C0)
struct ActionSlot {
  std::uint16_t action_id;
  std::int8_t index : 4;
  std::int8_t effect_model_id : 4;
  std::int8_t opaque3;
  friend bool operator==(const ActionSlot&, const ActionSlot&) = default;
};
inline constexpr std::size_t kActionSlotBytes = 0x4;
static_assert(sizeof(ActionSlot) == kActionSlotBytes,
              "ActionSlot must keep its PS1 layout");

inline constexpr std::size_t kLimbTypeCount = 4;
inline constexpr std::size_t kLimbAffinityCount = 8;

// One limb of an actor: its HP, bone, name, types, affinities and armor.
// A native record: HP is 32-bit (#593), so it keeps no PS1 layout.
// decomp: vs_UiEquipment_limb (src/BATTLE/BATTLE.PRG/uiEquipment.h:121-132;
// formerly vs_battle_uiEquipment_limb)
struct LimbStats {
  std::int32_t hp;
  std::int32_t max_hp;
  std::int8_t agility_defense_bonus;
  std::uint32_t anchor_bone;
  std::uint8_t name_index;
  std::int8_t chain_evasion;
  std::array<std::int16_t, kLimbTypeCount> types;
  std::array<std::int16_t, kLimbAffinityCount> affinities;
  VS::Items::ArmorLoadout armor;
  std::string display_name;
  bool authored_anchor = false;
  std::string compact_name;

  friend bool operator==(const LimbStats&, const LimbStats&) = default;
};

inline constexpr std::size_t kActorNameBytes = 24;
inline constexpr std::size_t kActorLimbCount = 6;
inline constexpr std::size_t kLimbActionCount = 4;
inline constexpr std::size_t kDpSplashCount = 6;
inline constexpr std::size_t kActorStatusTimerCount = 8;

// An actor's stats: name, HP/MP and attributes, movement, reach, equipment,
// limbs and their actions, statuses and drops. A native record: HP, MP and
// the attributes are 32-bit (#593), so it keeps no PS1 layout.
// decomp: vs_ActorStats (src/BATTLE/BATTLE.PRG/actor.h:56-102; formerly
// vs_battle_actor2)
struct ActorStats {
  std::array<char, kActorNameBytes> name;
  std::int32_t current_hp;
  std::int32_t max_hp;
  std::int32_t current_mp;
  std::int32_t max_mp;
  std::uint16_t risk;
  std::int32_t strength;
  std::int32_t total_strength;
  std::int32_t intelligence;
  std::int32_t total_intelligence;
  std::int32_t agility;
  std::int32_t total_agility;
  std::uint32_t base_walk_speed;
  std::uint32_t base_run_speed;
  std::uint32_t walk_speed;
  std::uint32_t run_speed;
  std::int8_t movement_class;
  std::int8_t gait_class;
  std::uint32_t mobility_limb0;
  std::uint32_t mobility_limb1;
  std::uint32_t default_target_limb;
  std::uint32_t enemy_class : 3;
  std::uint32_t reach : 5;
  std::uint32_t current_range : 8;
  std::uint32_t current_range_y : 8;
  std::uint32_t current_range_z : 8;
  std::uint32_t current_attack_shape : 3;
  std::uint32_t current_attack_shape_angle : 5;
  VS::Items::WeaponLoadout weapon;
  VS::Items::ShieldLoadout shield;
  VS::Items::AccessorySpawnLoadout accessory;
  std::vector<LimbStats> limbs = std::vector<LimbStats>(kActorLimbCount);
  std::vector<std::array<ActionSlot, kLimbActionCount>> limb_actions =
      std::vector<std::array<ActionSlot, kLimbActionCount>>(kActorLimbCount);
  std::vector<std::vector<std::int8_t>> dp_splash =
      std::vector<std::vector<std::int8_t>>(
          kActorLimbCount, std::vector<std::int8_t>(kActorLimbCount));
  std::int32_t status_immunities;
  std::int32_t statuses;
  std::array<std::uint8_t, kActorStatusTimerCount> status_timers;
  std::uint16_t action_recovery_timer;
  std::uint8_t cancels_hit_results : 1;
  std::uint8_t is_analyzed : 1;
  std::uint8_t recovery_delay_bonus : 6;
  std::uint8_t actor_id;
  VS::Items::MiscItemStack drop_item;
  VS::Items::MiscItemStack second_drop_item;
  VS::Items::MiscItemDrop random_drop_item;

  void ResizeBodyParts(std::size_t count) {
    limbs.resize(count);
    limb_actions.resize(count);
    dp_splash.resize(count);
    for (auto& row : dp_splash) row.resize(count);
  }

  [[nodiscard]] std::optional<std::uint32_t> BodyPartAnchor(
      std::size_t part) const {
    if (part >= limbs.size()) return std::nullopt;
    const auto& limb = limbs[part];
    if (!limb.authored_anchor && limb.name_index == 0 &&
        limb.display_name.empty()) {
      return std::nullopt;
    }
    return limb.anchor_bone;
  }

  [[nodiscard]] bool HasBodyPartLabel(std::size_t part) const {
    return part < limbs.size() &&
           (limbs[part].name_index != 0 || !limbs[part].display_name.empty());
  }

  friend bool operator==(const ActorStats&, const ActorStats&) = default;
};

}  // namespace VS::Battle
