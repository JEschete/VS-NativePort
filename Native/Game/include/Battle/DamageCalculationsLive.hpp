#pragma once

#include <cstdint>
#include <optional>

#include "Battle/DamageCalculations.hpp"
#include "Battle/ResolutionContext.hpp"

namespace VS::Battle {

struct ActionDefinition;
struct ActorStats;
struct HitResult;
}  // namespace VS::Battle
namespace VS::Battle {
[[nodiscard]] DamageStats ReadLiveDamageStats(const ActorStats& stats);
[[nodiscard]] std::optional<DamageLimb> ReadLiveDamageLimb(
    const ActorStats& stats, int limb);

std::int16_t LiveCalculatePhysicalHitDamage(
    VS::Battle::ActionDefinition* action, VS::Battle::HitResult* source,
    VS::Battle::HitResult* target, int hit, int random, int apply_statuses,
    VS::Battle::ResolutionContext& resolution);
std::int16_t LivePhysicalDamageWithoutDebuffs(
    VS::Battle::ActionDefinition* action, VS::Battle::HitResult* source,
    VS::Battle::HitResult* target, int hit, int random,
    VS::Battle::ResolutionContext& resolution);
std::int16_t LiveCalculateSpellHitDamage(
    VS::Battle::ActionDefinition* action, VS::Battle::HitResult* source,
    VS::Battle::HitResult* target, int hit, int random,
    VS::Battle::ResolutionContext& resolution);
std::int16_t LiveCalculateSpellHealing(
    VS::Battle::ActionDefinition* action, VS::Battle::HitResult* source,
    VS::Battle::HitResult* target, int hit, int random,
    VS::Battle::ResolutionContext& resolution);
std::int16_t LivePhysicalDamageWithDebuffs(
    VS::Battle::ActionDefinition* action, VS::Battle::HitResult* source,
    VS::Battle::HitResult* target, int hit, int random,
    VS::Battle::ResolutionContext& resolution);
}  // namespace VS::Battle
