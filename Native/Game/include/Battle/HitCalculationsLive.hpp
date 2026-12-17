#pragma once

#include "Battle/ResolutionContext.hpp"
#include "Battle/StatValues.hpp"

namespace VS::Battle {

struct ActionDefinition;
struct HitResult;
}  // namespace VS::Battle

namespace VS::Battle {
int LiveAgilityHitChance(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                         VS::Battle::HitResult*, int, int,
                         VS::Battle::ResolutionContext& resolution);
int LiveIntelligenceHitChance(VS::Battle::ActionDefinition*,
                              VS::Battle::HitResult*, VS::Battle::HitResult*,
                              int, int,
                              VS::Battle::ResolutionContext& resolution);
int LiveCostAdjustedAgilityHitChance(VS::Battle::ActionDefinition*,
                                     VS::Battle::HitResult*,
                                     VS::Battle::HitResult*, int, int,
                                     VS::Battle::ResolutionContext& resolution);
int LiveRollActionHit(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                      VS::Battle::HitResult*, int, int,
                      VS::Battle::ResolutionContext& resolution);
StatValue LiveCalculateActionStatChange(
    VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);

// Typed relocation guards for retired, unreachable original table sentinels.
// These reject invalid content; they do not implement a placeholder return.
[[noreturn]] int RejectLiveHitSelector(
    VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
[[noreturn]] StatValue RejectLiveStatSelector(
    VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
[[noreturn]] void RejectLiveEffectSelector(
    VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
}  // namespace VS::Battle
