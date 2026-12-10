#pragma once

#include <cstdint>

#include "Battle/ResolutionContext.hpp"

namespace VS::Battle {

struct ActionDefinition;
struct ActorStats;
struct HitResult;
}  // namespace VS::Battle

namespace VS::Battle {
std::int16_t AttackLiveGemHitBonus(VS::Battle::ActionDefinition* action,
                                   VS::Battle::ActorStats* stats,
                                   ResolutionContext& resolution);
std::int16_t DefenseLiveGemHitBonus(VS::Battle::ActionDefinition* action,
                                    VS::Battle::ActorStats* stats, int hit,
                                    ResolutionContext& resolution);
int PreviousLiveHitSuccessThreshold(VS::Battle::ActionDefinition*,
                                    VS::Battle::HitResult*,
                                    VS::Battle::HitResult*, int, int,
                                    VS::Battle::ResolutionContext& resolution);
int LiveGemHitChance(VS::Battle::ActionDefinition* action,
                     VS::Battle::HitResult* source,
                     VS::Battle::HitResult* target, int hit, int execute,
                     VS::Battle::ResolutionContext& resolution);
int LiveRiskHitChance(VS::Battle::ActionDefinition*,
                      VS::Battle::HitResult* source, VS::Battle::HitResult*,
                      int, int, VS::Battle::ResolutionContext& resolution);
int LiveChainHitChance(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                       VS::Battle::HitResult* target, int, int,
                       VS::Battle::ResolutionContext& resolution);
}  // namespace VS::Battle
