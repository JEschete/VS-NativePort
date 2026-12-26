// Hand-maintained (tools/port/owned.csv).
#include "Battle/DamagePoliciesLive.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <iterator>
#include <type_traits>
#include <vector>

#include "Battle/Action.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Damage.hpp"
#include "Battle/DamagePolicies.hpp"
#include "Battle/Hit.hpp"
#include "Content/ActionCatalog.hpp"
#include "Core/Diagnostics.hpp"
#include "Items/ItemRecords.hpp"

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
  std::vector<StatValue> result(hit.limbs.size());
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
  std::vector<StatFactorVital> result(stats.limbs.size());
  for (std::size_t i = 0; i < result.size(); ++i) {
    result[i] = {stats.limbs[i].hp, stats.limbs[i].max_hp};
  }
  return result;
}
}  // namespace

// decomp: func_8007FE5C (src/BATTLE/BATTLE.PRG/146C.c:10469).
StatValue LiveApplyDamageGemMultiplier(const VS::Content::ActionRule* action,
                                       StatValue damage,
                                       VS::Battle::ActorStats* source,
                                       VS::Battle::ActorStats* target) {
  Require(action != nullptr && source != nullptr && target != nullptr);
  std::array<Items::EquipmentPart, Items::kWeaponGemCount> weapon{}, shield{};
  for (std::size_t i = 0; i < weapon.size(); ++i) {
    weapon[i] = source->weapon.gems[i];
    shield[i] = target->shield.gems[i];
  }
  return ApplyDamageGemMultiplier(action->kind, damage, weapon, shield);
}

// decomp: func_80080000 (src/BATTLE/BATTLE.PRG/146C.c:10547).
void LiveDistributeHitLimbDamage(const VS::Content::ActionRule* action,
                                 VS::Battle::HitResult* hit, StatValue amount,
                                 ResolutionContext& resolution) {
  // The original clears before resolving any required actor/action input.
  auto& armor_loss = resolution.limb_armor_dp_loss;
  const auto count = hit != nullptr ? hit->limbs.size() : Items::kLimbCount;
  ClearHitLimbArmorLoss(
      std::span(armor_loss).first(std::min(count, armor_loss.size())));
  Require(action != nullptr);
  const auto* stats = StatsOf(hit, resolution);
  if (stats != nullptr) hit->limbs.resize(stats->limbs.size());
  if (armor_loss.size() < hit->limbs.size()) {
    armor_loss.resize(hit->limbs.size());
  }
  const auto category = action->category.policy;
  const auto kind = DamageDistribution(category);
  std::vector<StatFactorVital> vitals;
  std::vector<std::uint8_t> splash;
  std::span<const StatFactorVital> used_vitals;
  std::span<const std::uint8_t> used_splash;
  if (kind == LimbDistribution::kEven) {
    Require(stats != nullptr);
    vitals = Vitals(*stats);
    used_vitals = vitals;
  } else if (kind == LimbDistribution::kSplash) {
    Require(stats != nullptr);
    const auto limb = hit->target.target_limb;
    Require(limb >= 0 &&
            static_cast<std::size_t>(limb) < stats->dp_splash.size());
    const auto& row = stats->dp_splash[limb];
    splash.reserve(row.size());
    for (const auto value : row) {
      splash.push_back(static_cast<std::uint8_t>(value));
    }
    used_splash = splash;
  }
  auto amounts = HitAmounts(*hit);
  Require(DistributeHitLimbDamage(category, hit->target.target_limb, amount,
                                  used_vitals, used_splash, amounts,
                                  armor_loss));
  CommitAmounts(*hit, amounts);
}

// decomp: func_800801E0 (src/BATTLE/BATTLE.PRG/146C.c:10599).
void LiveDistributeLimbRecovery(const VS::Content::ActionRule*,
                                VS::Battle::HitResult* hit, StatValue amount,
                                ResolutionContext& resolution) {
  const auto* stats = StatsOf(hit, resolution);
  Require(stats != nullptr);
  hit->limbs.resize(stats->limbs.size());
  auto& armor_loss = resolution.limb_armor_dp_loss;
  if (armor_loss.size() < hit->limbs.size()) {
    armor_loss.resize(hit->limbs.size());
  }
  const auto vitals = Vitals(*stats);
  auto amounts = HitAmounts(*hit);
  Require(DistributeLimbRecovery(amount, vitals, amounts, armor_loss));
  CommitAmounts(*hit, amounts);
}
// decomp: getLastValue (src/BATTLE/BATTLE.PRG/146C.c:11170; was _getLastValue).
StatValue LiveLastActionStatValue(const VS::Content::ActionRule*,
                                  VS::Battle::HitResult*,
                                  VS::Battle::HitResult*, int, int,
                                  VS::Battle::ResolutionContext& resolution) {
  return LastActionStatValue(resolution.last_value);
}
// decomp: factorLastValue (src/BATTLE/BATTLE.PRG/146C.c:12144; was
// _factorLastValue).
StatValue LiveScaleLastActionStatValue(
    const VS::Content::ActionRule* action, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int hit, int,
    VS::Battle::ResolutionContext& resolution) {
  Require(action != nullptr && hit >= 0 &&
          static_cast<std::size_t>(hit) < std::size(action->hits));
  return ScaleLastActionStatValue(
      resolution.last_value,
      static_cast<std::uint8_t>(
          VS::Content::HitAt(*action, static_cast<std::size_t>(hit))
              .stat_factor));
}
// decomp: getRisk (src/BATTLE/BATTLE.PRG/146C.c:12156; was _getRisk).
StatValue LiveTargetRisk(const VS::Content::ActionRule*, VS::Battle::HitResult*,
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
