#pragma once
// The queued outcome of an action on one target: the stat changes, statuses,
// per-stat effect directions, limb results and equipment wear that the action
// sequence applies when the hit lands.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "Battle/ActionResolution.hpp"
#include "Battle/BattleTypes.hpp"

namespace VS::Battle {

inline constexpr int kHitLimbCount = 6;

// One limb's hit result.
// decomp: the limbs union of HitEntity (src/BATTLE/BATTLE.PRG/hitEntity.h:47)
struct HitLimbResult {
  VS::Battle::LimbEffects effects;
  friend bool operator==(const HitLimbResult&, const HitLimbResult&) = default;
};

// A native record: the HP, MP and attribute changes are 32-bit (#593), so it
// keeps no PS1 layout. ActionHit mirrors it field for field.
// decomp: _hitEntity_t, upstream HitEntity
// (src/BATTLE/BATTLE.PRG/hitEntity.h:56)
struct HitResult {
  HitTargetWord target;
  std::int32_t risk_change;
  std::int32_t strength_change;
  std::int32_t intelligence_change;
  std::int32_t agility_change;
  std::int32_t max_hp_change;
  std::int32_t max_mp_change;
  std::int32_t remove_statuses;
  std::int32_t inflict_statuses;
  std::uint32_t hp_effect : 2;
  std::uint32_t mp_effect : 2;
  std::uint32_t risk_effect : 2;
  std::uint32_t strength_effect : 2;
  std::uint32_t intelligence_effect : 2;
  std::uint32_t agility_effect : 2;
  std::uint32_t max_hp_effect : 2;
  std::uint32_t max_mp_effect : 2;
  std::uint32_t stat_status_effect : 2;
  std::uint32_t weapon_dp_effect : 2;
  std::uint32_t weapon_pp_effect : 2;
  std::uint32_t armor_dp_effect : 2;
  std::uint32_t shield_pp_effect : 2;
  std::uint32_t source_result : 2;
  std::uint32_t reserved_bits28 : 4;
  std::vector<HitLimbResult> limbs = std::vector<HitLimbResult>(kHitLimbCount);
  std::int32_t weapon_dp_change;
  std::int32_t weapon_pp_change;
  std::int32_t armor_dp_change;
  std::int32_t shield_pp_change;
  std::int32_t targets_position;
  friend bool operator==(const HitResult&, const HitResult&) = default;
};

}  // namespace VS::Battle
