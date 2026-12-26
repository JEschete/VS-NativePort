// Hand-maintained (tools/port/owned.csv).
#include "Battle/BasicActionEffectsLive.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <type_traits>

#include "Battle/ActionResolution.hpp"
#include "Battle/Actor.hpp"
#include "Battle/BasicActionEffects.hpp"
#include "Battle/Damage.hpp"
#include "Battle/DamagePoliciesLive.hpp"
#include "Battle/Hit.hpp"
#include "Battle/HitCalculationsLive.hpp"
#include "Battle/StatValues.hpp"
#include "Battle/StatusQueueLive.hpp"
#include "Content/ActionCatalog.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/RandomLive.hpp"
#include "State/ScriptFlagsLive.hpp"

namespace VS::Battle {
namespace {
void Require(bool valid, const char* message) {
  if (!valid) {
    VS::Core::Errorf("battle", "%s", message);
    std::abort();
  }
}

VS::Battle::HitResult& HitOf(VS::Battle::HitResult* hit) {
  Require(hit != nullptr, "Basic action effect requires its used hit result");
  return *hit;
}

class LiveTriggeredRecoveryQueue final : public TriggeredRecoveryQueue {
 public:
  LiveTriggeredRecoveryQueue(const VS::Content::ActionRule* action,
                             VS::Battle::HitResult* source,
                             VS::Battle::HitResult* target, int hit,
                             int execute, ResolutionContext& resolution)
      : action_(action),
        source_(source),
        target_(target),
        hit_(hit),
        execute_(execute),
        resolution_(resolution) {}
  std::uint8_t SelectedActionType() override {
    const auto& definition = Selection().definition;
    if (!definition) {
      Core::Errorf("battle",
                   "Triggered recovery requires captured selected definition");
      std::abort();
    }
    return definition->type;
  }
  std::uint8_t SelectedAffinity() override { return Selection().affinity; }
  std::uint8_t SelectedPrimaryHpMode() const {
    return Selection().primary_hp_effect;
  }
  StatValue Calculate() override {
    return LiveCalculateActionStatChange(action_, source_, target_, hit_,
                                         execute_, resolution_);
  }
  ActionResultChange ReadHp() override {
    const auto& target = HitOf(target_);
    return {target.target.hp, static_cast<std::uint8_t>(target.hp_effect)};
  }
  void WriteHp(ActionResultChange change) override {
    auto& target = HitOf(target_);
    target.hp_effect = change.mode;
    target.target.hp = change.amount;
  }
  void RecoverLimbs(StatValue amount) override {
    LiveDistributeLimbRecovery(action_, target_, amount, resolution_);
  }

 private:
  const ActionSelectionInputs& Selection() const {
    const auto* selected = resolution_.Selection();
    Require(selected != nullptr,
            "Triggered recovery requires captured selected action state");
    return *selected;
  }
  const VS::Content::ActionRule* action_;
  VS::Battle::HitResult* source_;
  VS::Battle::HitResult* target_;
  int hit_;
  int execute_;
  ResolutionContext& resolution_;
};

class LiveInstantDeathQueue final : public InstantDeathQueue {
 public:
  LiveInstantDeathQueue(VS::Battle::HitResult& hit,
                        ResolutionContext& resolution)
      : hit_(hit), resolution_(resolution) {}
  void RemoveStatuses(StatusRuleId rule) override {
    QueueLiveStatusRemovalMask(static_cast<int>(rule), &hit_, resolution_);
  }
  StatValue CurrentHp() override {
    const auto* stats = resolution_.StatsAt(hit_.target.target_actor);
    Require(stats != nullptr,
            "Instant death requires the target actor's stats");
    return stats->current_hp;
  }
  void QueueHp(ActionResultChange change) override {
    hit_.hp_effect = change.mode;
    hit_.target.hp = change.amount;
  }

 private:
  VS::Battle::HitResult& hit_;
  ResolutionContext& resolution_;
};

class LiveActionScriptFlags final : public ActionScriptFlags {
 public:
  void Set(ActionScriptFlag flag, std::uint8_t value) override {
    State::SetLiveScriptFlag(static_cast<int>(flag), value);
  }
};

class LiveRandomStatQueue final : public RandomStatQueue {
 public:
  explicit LiveRandomStatQueue(VS::Battle::HitResult& hit) : hit_(hit) {}
  std::int32_t DrawBounded(std::int32_t bound) override {
    return Core::NextLiveRandomBounded(bound);
  }
  ActionResultChange ReadChange(ActionResultField field) override {
    switch (field) {
      case ActionResultField::kStrength:
        return {hit_.strength_change,
                static_cast<std::uint8_t>(hit_.strength_effect)};
      case ActionResultField::kIntelligence:
        return {hit_.intelligence_change,
                static_cast<std::uint8_t>(hit_.intelligence_effect)};
      case ActionResultField::kAgility:
        return {hit_.agility_change,
                static_cast<std::uint8_t>(hit_.agility_effect)};
      case ActionResultField::kMaxHp:
        return {hit_.max_hp_change,
                static_cast<std::uint8_t>(hit_.max_hp_effect)};
      case ActionResultField::kMaxMp:
        return {hit_.max_mp_change,
                static_cast<std::uint8_t>(hit_.max_mp_effect)};
      default:
        Require(false, "Random stat queue requires a supported stat field");
        return {};
    }
  }
  void WriteChange(ActionResultField field,
                   ActionResultChange change) override {
    switch (field) {
      case ActionResultField::kStrength:
        hit_.strength_effect = change.mode;
        hit_.strength_change = change.amount;
        break;
      case ActionResultField::kIntelligence:
        hit_.intelligence_effect = change.mode;
        hit_.intelligence_change = change.amount;
        break;
      case ActionResultField::kAgility:
        hit_.agility_effect = change.mode;
        hit_.agility_change = change.amount;
        break;
      case ActionResultField::kMaxHp:
        hit_.max_hp_effect = change.mode;
        hit_.max_hp_change = change.amount;
        break;
      case ActionResultField::kMaxMp:
        hit_.max_mp_effect = change.mode;
        hit_.max_mp_change = change.amount;
        break;
      default:
        Require(false, "Random stat queue requires a supported stat field");
    }
  }

 private:
  VS::Battle::HitResult& hit_;
};

using Mediator = VS::Battle::ActionEffectMediator;
static_assert(
    std::is_same_v<decltype(&QueueLiveDarkAffinityRecovery), Mediator>);
static_assert(
    std::is_same_v<decltype(&QueueLiveDamageTriggeredRecovery), Mediator>);
static_assert(
    std::is_same_v<decltype(&QueueLiveSpellTriggeredRecovery), Mediator>);
static_assert(
    std::is_same_v<decltype(&QueueLiveNonSpellTriggeredRecovery), Mediator>);
static_assert(
    std::is_same_v<decltype(&QueueLivePhysicalAffinityRecovery), Mediator>);
static_assert(
    std::is_same_v<decltype(&QueueLiveAirAffinityRecovery), Mediator>);
static_assert(
    std::is_same_v<decltype(&QueueLiveFireAffinityRecovery), Mediator>);
static_assert(
    std::is_same_v<decltype(&QueueLiveEarthAffinityRecovery), Mediator>);
static_assert(
    std::is_same_v<decltype(&QueueLiveWaterAffinityRecovery), Mediator>);
static_assert(
    std::is_same_v<decltype(&QueueLiveLightAffinityRecovery), Mediator>);
static_assert(
    std::is_same_v<decltype(&QueueLiveRandomStrengthIncrease), Mediator>);
static_assert(
    std::is_same_v<decltype(&QueueLiveRandomIntelligenceIncrease), Mediator>);
static_assert(
    std::is_same_v<decltype(&QueueLiveRandomAgilityIncrease), Mediator>);
static_assert(
    std::is_same_v<decltype(&QueueLiveRandomMaxHpIncrease), Mediator>);
static_assert(
    std::is_same_v<decltype(&QueueLiveRandomMaxMpIncrease), Mediator>);
static_assert(
    std::is_same_v<decltype(&QueueLiveRandomStrengthDecrease), Mediator>);
static_assert(
    std::is_same_v<decltype(&QueueLiveRandomIntelligenceDecrease), Mediator>);
static_assert(
    std::is_same_v<decltype(&QueueLiveRandomAgilityDecrease), Mediator>);
static_assert(std::is_same_v<decltype(&MarkLiveSourceActionSuccess), Mediator>);
static_assert(std::is_same_v<decltype(&QueueLiveInstantDeath), Mediator>);
static_assert(
    std::is_same_v<decltype(&QueueLiveDamageBasedArmorWear), Mediator>);
static_assert(std::is_same_v<decltype(&SetLiveActionFlag64), Mediator>);
static_assert(std::is_same_v<decltype(&SetLiveActionFlag32), Mediator>);
}  // namespace

// decomp: func_800847F0 (src/BATTLE/BATTLE.PRG/146C.c:12556).
void QueueLiveDarkAffinityRecovery(const VS::Content::ActionRule* action,
                                   VS::Battle::HitResult* source,
                                   VS::Battle::HitResult* target, int hit,
                                   int execute,
                                   VS::Battle::ResolutionContext& resolution) {
  LiveTriggeredRecoveryQueue queue(action, source, target, hit, execute,
                                   resolution);
  QueueDarkAffinityRecovery(queue);
}
// decomp: func_80084870 (src/BATTLE/BATTLE.PRG/146C.c:12566).
void QueueLiveDamageTriggeredRecovery(
    const VS::Content::ActionRule* action, VS::Battle::HitResult* source,
    VS::Battle::HitResult* target, int hit, int execute,
    VS::Battle::ResolutionContext& resolution) {
  LiveTriggeredRecoveryQueue queue(action, source, target, hit, execute,
                                   resolution);
  QueueDamageTriggeredRecovery(queue.SelectedPrimaryHpMode(), queue);
}

// decomp: func_80084390 (src/BATTLE/BATTLE.PRG/146C.c:12476).
void QueueLiveSpellTriggeredRecovery(
    const VS::Content::ActionRule* action, VS::Battle::HitResult* source,
    VS::Battle::HitResult* target, int hit, int execute,
    VS::Battle::ResolutionContext& resolution) {
  LiveTriggeredRecoveryQueue queue(action, source, target, hit, execute,
                                   resolution);
  QueueSpellTriggeredRecovery(queue);
}
// decomp: func_80084440 (src/BATTLE/BATTLE.PRG/146C.c:12486).
void QueueLiveNonSpellTriggeredRecovery(
    const VS::Content::ActionRule* action, VS::Battle::HitResult* source,
    VS::Battle::HitResult* target, int hit, int execute,
    VS::Battle::ResolutionContext& resolution) {
  LiveTriggeredRecoveryQueue queue(action, source, target, hit, execute,
                                   resolution);
  QueueNonSpellTriggeredRecovery(queue);
}
// decomp: func_800844F0 (src/BATTLE/BATTLE.PRG/146C.c:12496).
void QueueLivePhysicalAffinityRecovery(
    const VS::Content::ActionRule* action, VS::Battle::HitResult* source,
    VS::Battle::HitResult* target, int hit, int execute,
    VS::Battle::ResolutionContext& resolution) {
  LiveTriggeredRecoveryQueue queue(action, source, target, hit, execute,
                                   resolution);
  QueuePhysicalAffinityRecovery(queue);
}
// decomp: func_80084570 (src/BATTLE/BATTLE.PRG/146C.c:12506).
void QueueLiveAirAffinityRecovery(const VS::Content::ActionRule* action,
                                  VS::Battle::HitResult* source,
                                  VS::Battle::HitResult* target, int hit,
                                  int execute,
                                  VS::Battle::ResolutionContext& resolution) {
  LiveTriggeredRecoveryQueue queue(action, source, target, hit, execute,
                                   resolution);
  QueueAirAffinityRecovery(queue);
}
// decomp: func_800845F0 (src/BATTLE/BATTLE.PRG/146C.c:12516).
void QueueLiveFireAffinityRecovery(const VS::Content::ActionRule* action,
                                   VS::Battle::HitResult* source,
                                   VS::Battle::HitResult* target, int hit,
                                   int execute,
                                   VS::Battle::ResolutionContext& resolution) {
  LiveTriggeredRecoveryQueue queue(action, source, target, hit, execute,
                                   resolution);
  QueueFireAffinityRecovery(queue);
}
// decomp: func_80084670 (src/BATTLE/BATTLE.PRG/146C.c:12526).
void QueueLiveEarthAffinityRecovery(const VS::Content::ActionRule* action,
                                    VS::Battle::HitResult* source,
                                    VS::Battle::HitResult* target, int hit,
                                    int execute,
                                    VS::Battle::ResolutionContext& resolution) {
  LiveTriggeredRecoveryQueue queue(action, source, target, hit, execute,
                                   resolution);
  QueueEarthAffinityRecovery(queue);
}
// decomp: func_800846F0 (src/BATTLE/BATTLE.PRG/146C.c:12536).
void QueueLiveWaterAffinityRecovery(const VS::Content::ActionRule* action,
                                    VS::Battle::HitResult* source,
                                    VS::Battle::HitResult* target, int hit,
                                    int execute,
                                    VS::Battle::ResolutionContext& resolution) {
  LiveTriggeredRecoveryQueue queue(action, source, target, hit, execute,
                                   resolution);
  QueueWaterAffinityRecovery(queue);
}
// decomp: func_80084770 (src/BATTLE/BATTLE.PRG/146C.c:12546).
void QueueLiveLightAffinityRecovery(const VS::Content::ActionRule* action,
                                    VS::Battle::HitResult* source,
                                    VS::Battle::HitResult* target, int hit,
                                    int execute,
                                    VS::Battle::ResolutionContext& resolution) {
  LiveTriggeredRecoveryQueue queue(action, source, target, hit, execute,
                                   resolution);
  QueueLightAffinityRecovery(queue);
}

// decomp: increaseStrengthRand (src/BATTLE/BATTLE.PRG/146C.c:12577; was
// _increaseStrengthRand).
void QueueLiveRandomStrengthIncrease(const VS::Content::ActionRule*,
                                     VS::Battle::HitResult*,
                                     VS::Battle::HitResult* target, int, int,
                                     VS::Battle::ResolutionContext&) {
  LiveRandomStatQueue queue(HitOf(target));
  QueueRandomStrengthIncrease(queue);
}

// decomp: increaseIntelligenceRand (src/BATTLE/BATTLE.PRG/146C.c:12585; was
// _increaseIntelligenceRand).
void QueueLiveRandomIntelligenceIncrease(const VS::Content::ActionRule*,
                                         VS::Battle::HitResult*,
                                         VS::Battle::HitResult* target, int,
                                         int, VS::Battle::ResolutionContext&) {
  LiveRandomStatQueue queue(HitOf(target));
  QueueRandomIntelligenceIncrease(queue);
}

// decomp: increaseAgilityRand (src/BATTLE/BATTLE.PRG/146C.c:12593; was
// _increaseAgilityRand).
void QueueLiveRandomAgilityIncrease(const VS::Content::ActionRule*,
                                    VS::Battle::HitResult*,
                                    VS::Battle::HitResult* target, int, int,
                                    VS::Battle::ResolutionContext&) {
  LiveRandomStatQueue queue(HitOf(target));
  QueueRandomAgilityIncrease(queue);
}

// decomp: increaseMaxHpRand (src/BATTLE/BATTLE.PRG/146C.c:12601; was
// _increaseMaxHpRand).
void QueueLiveRandomMaxHpIncrease(const VS::Content::ActionRule*,
                                  VS::Battle::HitResult*,
                                  VS::Battle::HitResult* target, int, int,
                                  VS::Battle::ResolutionContext&) {
  LiveRandomStatQueue queue(HitOf(target));
  QueueRandomMaxHpIncrease(queue);
}

// decomp: increaseMaxMpRand (src/BATTLE/BATTLE.PRG/146C.c:12609; was
// _increaseMaxMpRand).
void QueueLiveRandomMaxMpIncrease(const VS::Content::ActionRule*,
                                  VS::Battle::HitResult*,
                                  VS::Battle::HitResult* target, int, int,
                                  VS::Battle::ResolutionContext&) {
  LiveRandomStatQueue queue(HitOf(target));
  QueueRandomMaxMpIncrease(queue);
}

// decomp: decreaseStrengthRand (src/BATTLE/BATTLE.PRG/146C.c:12617; was
// _decreaseStrengthRand).
void QueueLiveRandomStrengthDecrease(const VS::Content::ActionRule*,
                                     VS::Battle::HitResult*,
                                     VS::Battle::HitResult* target, int, int,
                                     VS::Battle::ResolutionContext&) {
  LiveRandomStatQueue queue(HitOf(target));
  QueueRandomStrengthDecrease(queue);
}

// decomp: decreaseIntelligenceRand (src/BATTLE/BATTLE.PRG/146C.c:12625; was
// _decreaseIntelligenceRand).
void QueueLiveRandomIntelligenceDecrease(const VS::Content::ActionRule*,
                                         VS::Battle::HitResult*,
                                         VS::Battle::HitResult* target, int,
                                         int, VS::Battle::ResolutionContext&) {
  LiveRandomStatQueue queue(HitOf(target));
  QueueRandomIntelligenceDecrease(queue);
}

// decomp: decreaseAglityRand (src/BATTLE/BATTLE.PRG/146C.c:12633; was
// _decreaseAglityRand).
void QueueLiveRandomAgilityDecrease(const VS::Content::ActionRule*,
                                    VS::Battle::HitResult*,
                                    VS::Battle::HitResult* target, int, int,
                                    VS::Battle::ResolutionContext&) {
  LiveRandomStatQueue queue(HitOf(target));
  QueueRandomAgilityDecrease(queue);
}

// decomp: func_80084228 / func_800842F0 / func_80084370
// (src/BATTLE/BATTLE.PRG/146C.c:12470:12547/12572/12599).
void MarkLiveSourceActionSuccess(const VS::Content::ActionRule*,
                                 VS::Battle::HitResult* source,
                                 VS::Battle::HitResult*, int, int,
                                 VS::Battle::ResolutionContext&) {
  auto& hit = HitOf(source);
  auto outcome = static_cast<SourceActionOutcome>(hit.source_result);
  MarkSourceActionSuccess(outcome);
  hit.source_result = static_cast<std::uint8_t>(outcome);
}

// decomp: func_80084248 (src/BATTLE/BATTLE.PRG/146C.c:12432).
void QueueLiveInstantDeath(const VS::Content::ActionRule*,
                           VS::Battle::HitResult*,
                           VS::Battle::HitResult* target, int, int,
                           VS::Battle::ResolutionContext& resolution) {
  LiveInstantDeathQueue queue(HitOf(target), resolution);
  QueueInstantDeath(queue);
}

// decomp: func_800842AC (src/BATTLE/BATTLE.PRG/146C.c:12440).
void QueueLiveDamageBasedArmorWear(const VS::Content::ActionRule*,
                                   VS::Battle::HitResult*,
                                   VS::Battle::HitResult* target, int, int,
                                   VS::Battle::ResolutionContext&) {
  auto& hit = HitOf(target);
  ActorActionResult queued{};
  queued.limb = hit.target.target_limb;
  queued.limbs.resize(hit.limbs.size());
  queued.changes.at(static_cast<std::size_t>(ActionResultField::kHp)).amount =
      hit.target.hp;
  Require(QueueDamageBasedArmorWear(queued),
          "Armor wear requires a limb in the target body plan");
  const auto& armor =
      queued.changes.at(static_cast<std::size_t>(ActionResultField::kArmorDp));
  hit.armor_dp_change = ClampHalfword(armor.amount);
  hit.limbs[queued.limb].effects.armor_dp_change =
      queued.limbs.at(static_cast<std::size_t>(queued.limb)).armor_dp;
  hit.armor_dp_effect = armor.mode;
}

// decomp: func_80084310 (src/BATTLE/BATTLE.PRG/146C.c:12454).
void SetLiveActionFlag64(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                         VS::Battle::HitResult*, int, int execute,
                         VS::Battle::ResolutionContext&) {
  LiveActionScriptFlags flags;
  SetActionFlag64(execute != 0, flags);
}

// decomp: func_80084340 (src/BATTLE/BATTLE.PRG/146C.c:12462).
void SetLiveActionFlag32(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                         VS::Battle::HitResult*, int, int execute,
                         VS::Battle::ResolutionContext&) {
  LiveActionScriptFlags flags;
  SetActionFlag32(execute != 0, flags);
}
}  // namespace VS::Battle
