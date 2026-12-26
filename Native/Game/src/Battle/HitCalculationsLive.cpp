// Hand-maintained (tools/port/owned.csv).
#include "Battle/HitCalculationsLive.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <type_traits>

#include "Battle/Action.hpp"
#include "Battle/ActionResolution.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Damage.hpp"
#include "Battle/Hit.hpp"
#include "Battle/HitCalculations.hpp"
#include "Battle/HitChance.hpp"
#include "Battle/HitModifiersLive.hpp"
#include "Content/ActionCatalog.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/RandomLive.hpp"

namespace VS::Battle {
namespace {
[[noreturn]] void Refuse() {
  VS::Core::Errorf("battle",
                   "Action calculation refused missing state, used index or "
                   "retired hit/stat/effect selector");
  std::abort();
}
template <typename T>
T Checked(std::optional<T> result) {
  if (!result) Refuse();
  return result.value();
}
class LiveAttributeAccess final : public HitAttributeAccess {
 public:
  LiveAttributeAccess(VS::Battle::ActorStats& owner,
                      const VS::Content::ActionRule* action,
                      ResolutionContext& resolution)
      : owner_(owner), action_(action), resolution_(resolution) {}
  HitAttributeStats Read() override {
    HitAttributeStats result;
    result.actor_id = owner_.actor_id;
    result.risk = owner_.risk;
    result.hp = owner_.current_hp;
    result.max_hp = owner_.max_hp;
    result.agility = {owner_.agility,
                      owner_.accessory.current_agility,
                      owner_.weapon.attributes.current_agility,
                      owner_.shield.attributes.current_agility,
                      {}};
    result.intelligence = {owner_.intelligence,
                           owner_.accessory.current_intelligence,
                           owner_.weapon.attributes.current_intelligence,
                           owner_.shield.attributes.current_intelligence,
                           {}};
    result.defense.resize(owner_.limbs.size());
    result.agility.armor.resize(owner_.limbs.size());
    result.intelligence.armor.resize(owner_.limbs.size());
    for (std::size_t i = 0; i < result.defense.size(); ++i) {
      result.agility.armor.at(i) =
          owner_.limbs[i].armor.attributes.current_agility;
      result.intelligence.armor.at(i) =
          owner_.limbs[i].armor.attributes.current_intelligence;
      result.defense.at(i) = owner_.limbs[i].agility_defense_bonus;
    }
    return result;
  }
  std::optional<std::int16_t> AttackBonus() override {
    return AttackLiveGemHitBonus(action_, &owner_, resolution_);
  }
  std::optional<std::int16_t> DefenseBonus(int hit) override {
    return DefenseLiveGemHitBonus(action_, &owner_, hit, resolution_);
  }

 private:
  VS::Battle::ActorStats& owner_;
  const VS::Content::ActionRule* action_;
  ResolutionContext& resolution_;
};
class LiveAttributeWorld final : public HitAttributeWorld {
 public:
  LiveAttributeWorld(const VS::Content::ActionRule* action,
                     ResolutionContext& resolution)
      : action_(action), resolution_(resolution) {}
  HitAttributeAccess* Stats(std::uint8_t slot) override {
    auto* owner = resolution_.StatsAt(slot);
    if (owner == nullptr || count_ >= stats_.size()) return nullptr;
    return &stats_.at(count_++).emplace(*owner, action_, resolution_);
  }
  std::optional<std::uint32_t> WeaponDrawn(std::uint8_t slot) override {
    const auto* actor = resolution_.ActorAt(slot);
    return actor ? std::optional{std::bit_cast<std::uint32_t>(
                       actor->weapon_drawn)}
                 : std::nullopt;
  }
  std::optional<std::uint8_t> Cost() override {
    return action_ ? std::optional{action_->cost} : std::nullopt;
  }
  std::int32_t RandomAveraged(int bound) override {
    return Core::NextLiveRandomAveraged(bound);
  }

 private:
  const VS::Content::ActionRule* action_;
  ResolutionContext& resolution_;
  std::array<std::optional<LiveAttributeAccess>, 2> stats_{};
  std::size_t count_{};
};
std::optional<HitModifierTarget> AttributeHit(
    const VS::Battle::HitResult* hit) {
  if (hit == nullptr) return std::nullopt;
  return HitModifierTarget{hit->target.target_actor,
                           std::bit_cast<std::int8_t>(static_cast<std::uint8_t>(
                               hit->target.target_limb)),
                           hit->targets_position};
}
using AttributeCalculator = decltype(&AgilityHitChance);
int CalculateAttributes(AttributeCalculator calculate,
                        const VS::Content::ActionRule* action,
                        VS::Battle::HitResult* source,
                        VS::Battle::HitResult* target, int hit, int variance,
                        ResolutionContext& resolution) {
  LiveAttributeWorld world(action, resolution);
  const auto from = AttributeHit(source);
  const auto to = AttributeHit(target);
  return Checked(calculate(from ? &from.value() : nullptr,
                           to ? &to.value() : nullptr, hit, variance, world));
}

std::optional<CalculationTarget> ReadTarget(const VS::Battle::HitResult* hit) {
  if (hit == nullptr) return std::nullopt;
  return CalculationTarget{hit->target.target_actor, hit->targets_position,
                           hit->target.hit_threshold};
}
class LiveCalculationWorld final : public ActionCalculationWorld {
 public:
  LiveCalculationWorld(const VS::Content::ActionRule* action,
                       VS::Battle::HitResult* source,
                       VS::Battle::HitResult* target,
                       ResolutionContext& resolution)
      : action_(action),
        source_(source),
        target_(target),
        resolution_(resolution) {}
  std::optional<CalculationTarget> Target() override {
    return ReadTarget(target_);
  }
  std::optional<CalculationTarget> Source() override {
    return ReadTarget(source_);
  }
  std::optional<CalculationActor> Actor(std::uint8_t slot) override {
    const auto* stats = resolution_.StatsAt(slot);
    if (stats == nullptr) return std::nullopt;
    return CalculationActor{stats->actor_id, stats->statuses};
  }
  std::optional<std::uint8_t> ActionType() override {
    return action_ ? std::optional{action_->kind} : std::nullopt;
  }
  std::optional<int> HitCalculator(int hit, int execute) override {
    if (!HasHit(hit)) return std::nullopt;
    const auto selector =
        VS::Content::HitAt(*action_, static_cast<std::size_t>(hit))
            .hit_function;
    if (selector == 0 || selector >= std::size(hitFunctions) ||
        hitFunctions[selector] == nullptr) {
      return std::nullopt;
    }
    return hitFunctions[selector](action_, source_, target_, hit, execute,
                                  resolution_);
  }
  std::optional<StatValue> StatCalculator(int hit, int execute) override {
    if (!HasHit(hit)) return std::nullopt;
    const auto selector =
        VS::Content::HitAt(*action_, static_cast<std::size_t>(hit))
            .stat_calculator;
    if (selector == 0 || selector >= std::size(VS::Battle::statCalculators) ||
        VS::Battle::statCalculators[selector] == nullptr) {
      return std::nullopt;
    }
    return VS::Battle::statCalculators[selector](action_, source_, target_, hit,
                                                 execute, resolution_);
  }
  std::uint32_t Prerequisite() override { return resolution_.prerequisite; }
  void StoreThreshold(std::uint8_t threshold) override {
    target_->target.hit_threshold = threshold;
  }
  void StoreLastValue(std::uint32_t value) override {
    resolution_.last_value = value;
  }
  std::int32_t RandomBounded(int bound) override {
    return Core::NextLiveRandomBounded(bound);
  }

 private:
  bool HasHit(int hit) const {
    return action_ != nullptr && hit >= 0 &&
           static_cast<std::size_t>(hit) < std::size(action_->hits);
  }
  const VS::Content::ActionRule* action_;
  VS::Battle::HitResult* source_;
  VS::Battle::HitResult* target_;
  ResolutionContext& resolution_;
};
}  // namespace

// decomp: getAgilityDifference (src/BATTLE/BATTLE.PRG/146C.c:9876; was
// _getAgilityDifference).
int LiveAgilityHitChance(const VS::Content::ActionRule* action,
                         VS::Battle::HitResult* source,
                         VS::Battle::HitResult* target, int hit, int variance,
                         VS::Battle::ResolutionContext& resolution) {
  return CalculateAttributes(AgilityHitChance, action, source, target, hit,
                             variance, resolution);
}
// decomp: getIntelligenceDifference (src/BATTLE/BATTLE.PRG/146C.c:9927; was
// _getIntelligenceDifference).
int LiveIntelligenceHitChance(const VS::Content::ActionRule* action,
                              VS::Battle::HitResult* source,
                              VS::Battle::HitResult* target, int hit,
                              int variance,
                              VS::Battle::ResolutionContext& resolution) {
  return CalculateAttributes(IntelligenceHitChance, action, source, target, hit,
                             variance, resolution);
}
// decomp: getAgilityDifference2 (src/BATTLE/BATTLE.PRG/146C.c:9978; was
// _getAgilityDifference2).
int LiveCostAdjustedAgilityHitChance(
    const VS::Content::ActionRule* action, VS::Battle::HitResult* source,
    VS::Battle::HitResult* target, int hit, int variance,
    VS::Battle::ResolutionContext& resolution) {
  return CalculateAttributes(CostAdjustedAgilityHitChance, action, source,
                             target, hit, variance, resolution);
}
// decomp: doesAttackHit (src/BATTLE/BATTLE.PRG/146C.c:10059; was
// _doesAttackHit).
int LiveRollActionHit(const VS::Content::ActionRule* action,
                      VS::Battle::HitResult* source,
                      VS::Battle::HitResult* target, int hit, int execute,
                      VS::Battle::ResolutionContext& resolution) {
  LiveCalculationWorld world(action, source, target, resolution);
  return Checked(RollActionHit(hit, execute, world));
}
// decomp: calculateStatChange (src/BATTLE/BATTLE.PRG/146C.c:12162; was
// _calculateStatChange).
StatValue LiveCalculateActionStatChange(
    const VS::Content::ActionRule* action, VS::Battle::HitResult* source,
    VS::Battle::HitResult* target, int hit, int execute,
    VS::Battle::ResolutionContext& resolution) {
  LiveCalculationWorld world(action, source, target, resolution);
  return Checked(CalculateActionStatChange(hit, execute, world));
}
// Retired _invalidHitFunction (146C.c:9860); see #350 routing evidence.
int RejectLiveHitSelector(const VS::Content::ActionRule*,
                          VS::Battle::HitResult*, VS::Battle::HitResult*, int,
                          int, VS::Battle::ResolutionContext&) {
  Refuse();
}
// Retired _statCalculatorNop (146C.c:11230); see #350 routing evidence.
StatValue RejectLiveStatSelector(const VS::Content::ActionRule*,
                                 VS::Battle::HitResult*, VS::Battle::HitResult*,
                                 int, int, VS::Battle::ResolutionContext&) {
  Refuse();
}
// Retired func_80083990 (146C.c:12265); effect table has a void contract.
void RejectLiveEffectSelector(const VS::Content::ActionRule*,
                              VS::Battle::HitResult*, VS::Battle::HitResult*,
                              int, int, VS::Battle::ResolutionContext&) {
  Refuse();
}
static_assert(std::is_same_v<decltype(hitFunctions[0]),
                             decltype(&LiveAgilityHitChance)&>);
static_assert(std::is_same_v<decltype(hitFunctions[0]),
                             decltype(&LiveIntelligenceHitChance)&>);
static_assert(std::is_same_v<decltype(hitFunctions[0]),
                             decltype(&LiveCostAdjustedAgilityHitChance)&>);
static_assert(std::is_same_v<decltype(hitFunctions[0]),
                             decltype(&RejectLiveHitSelector)&>);
static_assert(std::is_same_v<decltype(VS::Battle::statCalculators[0]),
                             decltype(&RejectLiveStatSelector)&>);
static_assert(std::is_same_v<decltype(VS::Battle::statCalculators[0]),
                             decltype(&LiveCalculateActionStatChange)&>);
static_assert(std::is_same_v<decltype(VS::Battle::actionEffectMediators[0]),
                             decltype(&RejectLiveEffectSelector)&>);
}  // namespace VS::Battle
