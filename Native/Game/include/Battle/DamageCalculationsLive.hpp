#pragma once

#include <cstdint>
#include <optional>

#include "Battle/DamageCalculations.hpp"
#include "Battle/ResolutionContext.hpp"
#include "Content/ActionCatalog.hpp"

namespace VS::Battle {

struct ActorStats;
struct HitResult;
}  // namespace VS::Battle
namespace VS::Battle {
[[nodiscard]] DamageStats ReadLiveDamageStats(const ActorStats& stats);
[[nodiscard]] std::optional<DamageLimb> ReadLiveDamageLimb(
    const ActorStats& stats, int limb);

StatValue LiveCalculatePhysicalHitDamage(
    const VS::Content::ActionRule* action, VS::Battle::HitResult* source,
    VS::Battle::HitResult* target, int hit, int random, int apply_statuses,
    VS::Battle::ResolutionContext& resolution);
StatValue LivePhysicalDamageWithoutDebuffs(
    const VS::Content::ActionRule* action, VS::Battle::HitResult* source,
    VS::Battle::HitResult* target, int hit, int random,
    VS::Battle::ResolutionContext& resolution);
StatValue LiveCalculateSpellHitDamage(
    const VS::Content::ActionRule* action, VS::Battle::HitResult* source,
    VS::Battle::HitResult* target, int hit, int random,
    VS::Battle::ResolutionContext& resolution);
StatValue LiveCalculateSpellHealing(const VS::Content::ActionRule* action,
                                    VS::Battle::HitResult* source,
                                    VS::Battle::HitResult* target, int hit,
                                    int random,
                                    VS::Battle::ResolutionContext& resolution);
StatValue LivePhysicalDamageWithDebuffs(
    const VS::Content::ActionRule* action, VS::Battle::HitResult* source,
    VS::Battle::HitResult* target, int hit, int random,
    VS::Battle::ResolutionContext& resolution);
}  // namespace VS::Battle
