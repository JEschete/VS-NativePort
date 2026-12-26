// Hand-maintained (tools/port/owned.csv).
#include "Battle/StatFactorsLive.hpp"

#include <cstdlib>
#include <iterator>
#include <type_traits>

#include "Battle/Action.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Damage.hpp"
#include "Battle/Hit.hpp"
#include "Battle/StatFactors.hpp"
#include "Content/ActionCatalog.hpp"
#include "Core/Diagnostics.hpp"

namespace VS::Battle {
namespace {
StatValue Checked(std::optional<StatValue> result) {
  if (!result) {
    VS::Core::Errorf("battle",
                     "Stat factor refused missing required state, actor, "
                     "stats, action or used index");
    std::abort();
  }
  return result.value();
}
const VS::Battle::ActorStats* StatsOf(const VS::Battle::HitResult* hit,
                                      ResolutionContext& resolution) {
  return hit != nullptr ? resolution.StatsAt(hit->target.target_actor)
                        : nullptr;
}
class LiveStatFactorWorld final : public StatFactorWorld {
 public:
  LiveStatFactorWorld(const VS::Content::ActionRule* action,
                      const VS::Battle::HitResult* source,
                      const VS::Battle::HitResult* target,
                      ResolutionContext& resolution)
      : action_(action),
        source_(source),
        target_(target),
        resolution_(resolution) {}
  std::optional<std::uint16_t> QueueIndex() override {
    if (!resolution_.action_queue) return std::nullopt;
    return static_cast<std::uint16_t>(resolution_.action_queue->queue_index);
  }
  std::optional<std::uint8_t> Factor(int hit) override {
    if (action_ == nullptr || hit < 0 ||
        static_cast<std::size_t>(hit) >= std::size(action_->hits)) {
      return std::nullopt;
    }
    return static_cast<std::uint8_t>(
        VS::Content::HitAt(*action_, static_cast<std::size_t>(hit))
            .stat_factor);
  }
  std::optional<StatFactorHit> PreviousTarget() override {
    const auto* selected = resolution_.Selection();
    return selected ? std::optional{selected->previous} : std::nullopt;
  }
  std::optional<StatFactorVital> SourceVital(
      StatFactorResource resource) override {
    const auto* stats = StatsOf(source_, resolution_);
    if (stats == nullptr) return std::nullopt;
    if (resource == StatFactorResource::kHp) {
      return StatFactorVital{stats->current_hp, stats->max_hp};
    }
    return StatFactorVital{stats->current_mp, stats->max_mp};
  }
  std::optional<StatValue> TargetHp() override {
    const auto* stats = StatsOf(target_, resolution_);
    return stats ? std::optional{stats->current_hp} : std::nullopt;
  }
  std::optional<StatFactorVital> TargetVital(
      StatFactorResource resource) override {
    const auto* stats = StatsOf(target_, resolution_);
    if (stats == nullptr) return std::nullopt;
    if (resource == StatFactorResource::kHp) {
      return StatFactorVital{stats->current_hp, stats->max_hp};
    }
    return StatFactorVital{stats->current_mp, stats->max_mp};
  }
  std::optional<std::uint16_t> WeaponPp() override {
    const auto* stats = StatsOf(source_, resolution_);
    return stats ? std::optional{stats->weapon.current_pp} : std::nullopt;
  }
  std::optional<std::uint16_t> ShieldPp() override {
    const auto* stats = StatsOf(source_, resolution_);
    return stats ? std::optional{stats->shield.current_pp} : std::nullopt;
  }
  std::optional<std::uint32_t> SelectedActionCost() override {
    const auto* selected = resolution_.Selection();
    return selected && selected->definition
               ? std::optional{selected->definition->cost}
               : std::nullopt;
  }
  std::optional<std::uint8_t> SelectedActionType() override {
    const auto* selected = resolution_.Selection();
    return selected && selected->definition
               ? std::optional{selected->definition->type}
               : std::nullopt;
  }
  std::optional<std::uint8_t> PrimaryHpEffect() override {
    const auto* selected = resolution_.Selection();
    return selected ? std::optional{selected->primary_hp_effect} : std::nullopt;
  }
  std::optional<StatFactorHit> PrimaryHit() override {
    const auto* selected = resolution_.Selection();
    return selected ? std::optional{selected->primary} : std::nullopt;
  }

 private:
  const VS::Content::ActionRule* action_;
  const VS::Battle::HitResult* source_;
  const VS::Battle::HitResult* target_;
  ResolutionContext& resolution_;
};
}  // namespace

// decomp: previousHitFactor0 (src/BATTLE/BATTLE.PRG/146C.c:11571; was
// _previousHitFactor0), _previousHitFactor1 (:11659), _previousHitFactor2
// (:12146).
StatValue LiveScalePreviousTargetHit(
    const VS::Content::ActionRule* action, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int hit, int,
    VS::Battle::ResolutionContext& resolution) {
  LiveStatFactorWorld world(action, nullptr, nullptr, resolution);
  return Checked(ScalePreviousTargetHit(hit, world));
}
// decomp: hpLostFactor (src/BATTLE/BATTLE.PRG/146C.c:11581; was _hpLostFactor).
StatValue LiveScaleSourceMissingHp(const VS::Content::ActionRule* action,
                                   VS::Battle::HitResult* source,
                                   VS::Battle::HitResult*, int hit, int,
                                   VS::Battle::ResolutionContext& resolution) {
  LiveStatFactorWorld world(action, source, nullptr, resolution);
  return Checked(ScaleSourceMissingHp(hit, world));
}
// decomp: factorCurrentHp (src/BATTLE/BATTLE.PRG/146C.c:11599; was
// _factorCurrentHp).
StatValue LiveScaleTargetCurrentHp(const VS::Content::ActionRule* action,
                                   VS::Battle::HitResult*,
                                   VS::Battle::HitResult* target, int hit, int,
                                   VS::Battle::ResolutionContext& resolution) {
  LiveStatFactorWorld world(action, nullptr, target, resolution);
  return Checked(ScaleTargetCurrentHp(hit, world));
}
// decomp: getWeaponPp (src/BATTLE/BATTLE.PRG/146C.c:11607; was _getWeaponPp).
StatValue LiveWeaponPpWithChainOffset(
    const VS::Content::ActionRule*, VS::Battle::HitResult* source,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution) {
  LiveStatFactorWorld world(nullptr, source, nullptr, resolution);
  return Checked(WeaponPpWithChainOffset(world));
}
// decomp: factorMagicDamageReceived (src/BATTLE/BATTLE.PRG/146C.c:11614; was
// _factorMagicDamageReceived), _factorMagicDamageReceivedOfType (:12156);
// F00417/F00427 share this binding.
StatValue LiveScaleIncomingSpellDamage(
    const VS::Content::ActionRule* action, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int hit, int,
    VS::Battle::ResolutionContext& resolution) {
  LiveStatFactorWorld world(action, nullptr, nullptr, resolution);
  return Checked(ScaleIncomingSpellDamage(hit, world));
}
// decomp: mpLostFactor (src/BATTLE/BATTLE.PRG/146C.c:11646; was _mpLostFactor).
StatValue LiveScaleSourceMissingMp(const VS::Content::ActionRule* action,
                                   VS::Battle::HitResult* source,
                                   VS::Battle::HitResult*, int hit, int,
                                   VS::Battle::ResolutionContext& resolution) {
  LiveStatFactorWorld world(action, source, nullptr, resolution);
  return Checked(ScaleSourceMissingMp(hit, world));
}
// decomp: factorPhysicalDamageReceived0 (src/BATTLE/BATTLE.PRG/146C.c:11630;
// was _factorPhysicalDamageReceived0), _factorPhysicalDamageReceived1 (:12174);
// F00418/F00428 share this binding.
StatValue LiveScaleIncomingPhysicalDamage(
    const VS::Content::ActionRule* action, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int hit, int,
    VS::Battle::ResolutionContext& resolution) {
  LiveStatFactorWorld world(action, nullptr, nullptr, resolution);
  return Checked(ScaleIncomingPhysicalDamage(hit, world));
}
// decomp: getRecoverableHp (src/BATTLE/BATTLE.PRG/146C.c:12053; was
// _getRecoverableHp).
StatValue LiveTargetMissingHp(const VS::Content::ActionRule*,
                              VS::Battle::HitResult*,
                              VS::Battle::HitResult* target, int, int,
                              VS::Battle::ResolutionContext& resolution) {
  LiveStatFactorWorld world(nullptr, nullptr, target, resolution);
  return Checked(TargetMissingHp(world));
}
// decomp: getRecoverableMp (src/BATTLE/BATTLE.PRG/146C.c:12060; was
// _getRecoverableMp).
StatValue LiveTargetMissingMp(const VS::Content::ActionRule*,
                              VS::Battle::HitResult*,
                              VS::Battle::HitResult* target, int, int,
                              VS::Battle::ResolutionContext& resolution) {
  LiveStatFactorWorld world(nullptr, nullptr, target, resolution);
  return Checked(TargetMissingMp(world));
}
// decomp: factorSpellCost (src/BATTLE/BATTLE.PRG/146C.c:12110; was
// _factorSpellCost).
StatValue LiveScaleIncomingSpellCost(
    const VS::Content::ActionRule* action, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int hit, int,
    VS::Battle::ResolutionContext& resolution) {
  LiveStatFactorWorld world(action, nullptr, nullptr, resolution);
  return Checked(ScaleIncomingSpellCost(hit, world));
}
// decomp: factorDamageReceived (src/BATTLE/BATTLE.PRG/146C.c:12126; was
// _factorDamageReceived).
StatValue LiveScaleIncomingDamage(const VS::Content::ActionRule* action,
                                  VS::Battle::HitResult*,
                                  VS::Battle::HitResult*, int hit, int,
                                  VS::Battle::ResolutionContext& resolution) {
  LiveStatFactorWorld world(action, nullptr, nullptr, resolution);
  return Checked(ScaleIncomingDamage(hit, world));
}
// decomp: getEquippedShieldDp (src/BATTLE/BATTLE.PRG/146C.c:12138; was
// _getEquippedShieldDp).
StatValue LiveSourceShieldPp(const VS::Content::ActionRule*,
                             VS::Battle::HitResult* source,
                             VS::Battle::HitResult*, int, int,
                             VS::Battle::ResolutionContext& resolution) {
  LiveStatFactorWorld world(nullptr, source, nullptr, resolution);
  return Checked(SourceShieldPp(world));
}
static_assert(std::is_same_v<decltype(VS::Battle::statCalculators[0]),
                             decltype(&LiveScalePreviousTargetHit)&>);
static_assert(std::is_same_v<decltype(VS::Battle::statCalculators[0]),
                             decltype(&LiveScaleSourceMissingHp)&>);
static_assert(std::is_same_v<decltype(VS::Battle::statCalculators[0]),
                             decltype(&LiveScaleTargetCurrentHp)&>);
static_assert(std::is_same_v<decltype(VS::Battle::statCalculators[0]),
                             decltype(&LiveWeaponPpWithChainOffset)&>);
static_assert(std::is_same_v<decltype(VS::Battle::statCalculators[0]),
                             decltype(&LiveScaleIncomingSpellDamage)&>);
static_assert(std::is_same_v<decltype(VS::Battle::statCalculators[0]),
                             decltype(&LiveScaleSourceMissingMp)&>);
static_assert(std::is_same_v<decltype(VS::Battle::statCalculators[0]),
                             decltype(&LiveScaleIncomingPhysicalDamage)&>);
static_assert(std::is_same_v<decltype(VS::Battle::statCalculators[0]),
                             decltype(&LiveTargetMissingHp)&>);
static_assert(std::is_same_v<decltype(VS::Battle::statCalculators[0]),
                             decltype(&LiveTargetMissingMp)&>);
static_assert(std::is_same_v<decltype(VS::Battle::statCalculators[0]),
                             decltype(&LiveScaleIncomingSpellCost)&>);
static_assert(std::is_same_v<decltype(VS::Battle::statCalculators[0]),
                             decltype(&LiveScaleIncomingDamage)&>);
static_assert(std::is_same_v<decltype(VS::Battle::statCalculators[0]),
                             decltype(&LiveSourceShieldPp)&>);
}  // namespace VS::Battle
