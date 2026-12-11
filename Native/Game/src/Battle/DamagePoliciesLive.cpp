// Hand-maintained (tools/port/owned.csv).
#include "Battle/DamagePoliciesLive.hpp"

#include <array>
#include <cstdlib>
#include <iterator>
#include <type_traits>

#include "Battle/Action.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Damage.hpp"
#include "Battle/DamagePolicies.hpp"
#include "Battle/Hit.hpp"
#include "Core/Diagnostics.hpp"
#include "Items/ItemRecords.hpp"

using VS::Battle::ActionDefinition;

namespace VS::Battle {
namespace {
void Require(bool valid) {
  if (!valid) {
    VS::Core::Errorf(
        "battle",
        "Damage policy refused missing required action, hit, actor, "
        "stats or used index");
    std::abort();
  }
}
const VS::Battle::ActorStats* StatsOf(const VS::Battle::HitResult* hit,
                                      ResolutionContext& resolution) {
  Require(hit != nullptr);
  const auto* actor = resolution.ActorAt(hit->target.target_actor);
  Require(actor != nullptr);
  return resolution.BindStats(actor->stats);
}
auto HitAmounts(const VS::Battle::HitResult& hit) {
  std::array<std::int16_t, Items::kLimbCount> result{};
  for (std::size_t i = 0; i < result.size(); ++i) {
    result[i] = hit.limbs[i].effects.hp_change;
  }
  return result;
}
void CommitAmounts(VS::Battle::HitResult& hit, HitLimbAmounts amounts) {
  for (std::size_t i = 0; i < amounts.size(); ++i) {
    hit.limbs[i].effects.hp_change = amounts[i];
  }
}
auto Vitals(const VS::Battle::ActorStats& stats) {
  std::array<StatFactorVital, Items::kLimbCount> result{};
  for (std::size_t i = 0; i < result.size(); ++i) {
    result[i] = {stats.limbs[i].hp, stats.limbs[i].max_hp};
  }
  return result;
}
}  // namespace

// decomp: func_8007FE5C (src/BATTLE/BATTLE.PRG/146C.c:10469).
std::int16_t LiveApplyDamageGemMultiplier(ActionDefinition* action,
                                          std::int16_t damage,
                                          VS::Battle::ActorStats* source,
                                          VS::Battle::ActorStats* target) {
  Require(action != nullptr && source != nullptr && target != nullptr);
  std::array<Items::EquipmentPart, Items::kWeaponGemCount> weapon{}, shield{};
  for (std::size_t i = 0; i < weapon.size(); ++i) {
    weapon[i] = source->weapon.gems[i];
    shield[i] = target->shield.gems[i];
  }
  return ApplyDamageGemMultiplier(static_cast<std::uint8_t>(action->type),
                                  damage, weapon, shield);
}

// decomp: func_80080000 (src/BATTLE/BATTLE.PRG/146C.c:10547).
void LiveDistributeHitLimbDamage(ActionDefinition* action,
                                 VS::Battle::HitResult* hit,
                                 std::int16_t amount,
                                 ResolutionContext& resolution) {
  // The original clears before resolving any required actor/action input.
  ClearHitLimbArmorLoss(VS::Battle::limbArmorDpLoss);
  Require(action != nullptr);
  const auto* stats = StatsOf(hit, resolution);
  const auto category = static_cast<std::uint8_t>(action->category);
  const auto kind = DamageDistribution(category);
  std::array<StatFactorVital, Items::kLimbCount> vitals{};
  std::array<std::uint8_t, Items::kLimbCount> splash{};
  std::span<const StatFactorVital> used_vitals;
  std::span<const std::uint8_t> used_splash;
  if (kind == LimbDistribution::kEven) {
    Require(stats != nullptr);
    for (std::size_t i = 0; i < vitals.size(); ++i) {
      vitals[i].maximum = stats->limbs[i].max_hp;
    }
    used_vitals = vitals;
  } else if (kind == LimbDistribution::kSplash) {
    Require(stats != nullptr);
    const auto limb = hit->target.target_limb;
    Require(limb >= 0 && static_cast<std::size_t>(limb) < splash.size());
    for (std::size_t i = 0; i < splash.size(); ++i) {
      splash[i] = static_cast<std::uint8_t>(stats->dp_splash[limb][i]);
    }
    used_splash = splash;
  }
  auto amounts = HitAmounts(*hit);
  Require(DistributeHitLimbDamage(category, hit->target.target_limb, amount,
                                  used_vitals, used_splash, amounts,
                                  VS::Battle::limbArmorDpLoss));
  CommitAmounts(*hit, amounts);
}

// decomp: func_800801E0 (src/BATTLE/BATTLE.PRG/146C.c:10599).
void LiveDistributeLimbRecovery(ActionDefinition*, VS::Battle::HitResult* hit,
                                std::int16_t amount,
                                ResolutionContext& resolution) {
  const auto* stats = StatsOf(hit, resolution);
  Require(stats != nullptr);
  const auto vitals = Vitals(*stats);
  auto amounts = HitAmounts(*hit);
  DistributeLimbRecovery(amount, vitals, amounts, VS::Battle::limbArmorDpLoss);
  CommitAmounts(*hit, amounts);
}
// decomp: getLastValue (src/BATTLE/BATTLE.PRG/146C.c:11170; was _getLastValue).
std::int16_t LiveLastActionStatValue(
    ActionDefinition*, VS::Battle::HitResult*, VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution) {
  return LastActionStatValue(resolution.last_value);
}
// decomp: factorLastValue (src/BATTLE/BATTLE.PRG/146C.c:12144; was
// _factorLastValue).
std::int16_t LiveScaleLastActionStatValue(
    ActionDefinition* action, VS::Battle::HitResult*, VS::Battle::HitResult*,
    int hit, int, VS::Battle::ResolutionContext& resolution) {
  Require(action != nullptr && hit >= 0 &&
          static_cast<std::size_t>(hit) < std::size(action->hits));
  return ScaleLastActionStatValue(
      resolution.last_value,
      static_cast<std::uint8_t>(action->hits[hit].stat_factor));
}
// decomp: getRisk (src/BATTLE/BATTLE.PRG/146C.c:12156; was _getRisk).
std::int16_t LiveTargetRisk(ActionDefinition*, VS::Battle::HitResult*,
                            VS::Battle::HitResult* target, int, int,
                            VS::Battle::ResolutionContext& resolution) {
  const auto* stats = StatsOf(target, resolution);
  Require(stats != nullptr);
  return TargetRisk(stats->risk);
}
static_assert(std::is_same_v<decltype(VS::Battle::statCalculators[0]),
                             decltype(&LiveLastActionStatValue)&>);
static_assert(std::is_same_v<decltype(VS::Battle::statCalculators[0]),
                             decltype(&LiveScaleLastActionStatValue)&>);
static_assert(std::is_same_v<decltype(VS::Battle::statCalculators[0]),
                             decltype(&LiveTargetRisk)&>);
}  // namespace VS::Battle
