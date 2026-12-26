#pragma once

#include "Battle/ResolutionContext.hpp"
#include "Content/ActionCatalog.hpp"
// Hand-maintained (tools/port/owned.csv).
namespace VS::Battle {

struct HitResult;
}  // namespace VS::Battle

namespace VS::Battle {
void DeriveLiveLimbInjuryStatuses(VS::Battle::HitResult* hit,
                                  ResolutionContext& resolution);
void ApplyLiveActionHitEffect(const VS::Content::ActionRule* action,
                              VS::Battle::HitResult* source,
                              VS::Battle::HitResult* target, int execute,
                              int hit,
                              VS::Battle::ResolutionContext& resolution);
}  // namespace VS::Battle
