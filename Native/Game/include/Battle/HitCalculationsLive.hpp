#pragma once

#include "Battle/ResolutionContext.hpp"
#include "Battle/StatValues.hpp"
#include "Content/ActionCatalog.hpp"

namespace VS::Battle {

struct HitResult;
}  // namespace VS::Battle

namespace VS::Battle {
int LiveAgilityHitChance(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                         VS::Battle::HitResult*, int, int,
                         VS::Battle::ResolutionContext& resolution);
int LiveIntelligenceHitChance(const VS::Content::ActionRule*,
                              VS::Battle::HitResult*, VS::Battle::HitResult*,
                              int, int,
                              VS::Battle::ResolutionContext& resolution);
int LiveCostAdjustedAgilityHitChance(const VS::Content::ActionRule*,
                                     VS::Battle::HitResult*,
                                     VS::Battle::HitResult*, int, int,
                                     VS::Battle::ResolutionContext& resolution);
int LiveRollActionHit(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                      VS::Battle::HitResult*, int, int,
                      VS::Battle::ResolutionContext& resolution);
StatValue LiveCalculateActionStatChange(
    const VS::Content::ActionRule*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);

// Typed relocation guards for retired, unreachable original table sentinels.
// These reject invalid content; they do not implement a placeholder return.
[[noreturn]] int RejectLiveHitSelector(
    const VS::Content::ActionRule*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
[[noreturn]] StatValue RejectLiveStatSelector(
    const VS::Content::ActionRule*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
[[noreturn]] void RejectLiveEffectSelector(
    const VS::Content::ActionRule*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
}  // namespace VS::Battle
