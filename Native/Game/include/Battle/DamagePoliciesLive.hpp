#pragma once

#include "Battle/ResolutionContext.hpp"
#include "Battle/StatValues.hpp"
#include "Content/ActionCatalog.hpp"

namespace VS::Battle {

struct ActorStats;
struct HitResult;
}  // namespace VS::Battle

namespace VS::Battle {
StatValue LiveApplyDamageGemMultiplier(const VS::Content::ActionRule* action,
                                       StatValue damage,
                                       VS::Battle::ActorStats* source,
                                       VS::Battle::ActorStats* target);
void LiveDistributeHitLimbDamage(const VS::Content::ActionRule* action,
                                 VS::Battle::HitResult* hit, StatValue amount,
                                 ResolutionContext& resolution);
void LiveDistributeLimbRecovery(const VS::Content::ActionRule* action,
                                VS::Battle::HitResult* hit, StatValue amount,
                                ResolutionContext& resolution);
StatValue LiveLastActionStatValue(const VS::Content::ActionRule*,
                                  VS::Battle::HitResult*,
                                  VS::Battle::HitResult*, int, int,
                                  VS::Battle::ResolutionContext& resolution);
StatValue LiveScaleLastActionStatValue(
    const VS::Content::ActionRule*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
StatValue LiveTargetRisk(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                         VS::Battle::HitResult*, int, int,
                         VS::Battle::ResolutionContext& resolution);
}  // namespace VS::Battle
