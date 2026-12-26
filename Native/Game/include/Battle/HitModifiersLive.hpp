#pragma once

#include <cstdint>

#include "Battle/ResolutionContext.hpp"
#include "Content/ActionCatalog.hpp"

namespace VS::Battle {

struct ActorStats;
struct HitResult;
}  // namespace VS::Battle

namespace VS::Battle {
std::int16_t AttackLiveGemHitBonus(const VS::Content::ActionRule* action,
                                   VS::Battle::ActorStats* stats,
                                   ResolutionContext& resolution);
std::int16_t DefenseLiveGemHitBonus(const VS::Content::ActionRule* action,
                                    VS::Battle::ActorStats* stats, int hit,
                                    ResolutionContext& resolution);
int PreviousLiveHitSuccessThreshold(const VS::Content::ActionRule*,
                                    VS::Battle::HitResult*,
                                    VS::Battle::HitResult*, int, int,
                                    VS::Battle::ResolutionContext& resolution);
int LiveGemHitChance(const VS::Content::ActionRule* action,
                     VS::Battle::HitResult* source,
                     VS::Battle::HitResult* target, int hit, int execute,
                     VS::Battle::ResolutionContext& resolution);
int LiveRiskHitChance(const VS::Content::ActionRule*,
                      VS::Battle::HitResult* source, VS::Battle::HitResult*,
                      int, int, VS::Battle::ResolutionContext& resolution);
int LiveChainHitChance(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                       VS::Battle::HitResult* target, int, int,
                       VS::Battle::ResolutionContext& resolution);
}  // namespace VS::Battle
