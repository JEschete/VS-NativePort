#pragma once

#include "Battle/ResolutionContext.hpp"
// Hand-maintained (tools/port/owned.csv).

namespace VS::Battle {

struct ActionDefinition;
struct HitResult;
}  // namespace VS::Battle

namespace VS::Battle {
void QueueLiveDarkAffinityRecovery(VS::Battle::ActionDefinition*,
                                   VS::Battle::HitResult*,
                                   VS::Battle::HitResult*, int, int,
                                   VS::Battle::ResolutionContext& resolution);
void QueueLiveDamageTriggeredRecovery(
    VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
void QueueLiveSpellTriggeredRecovery(VS::Battle::ActionDefinition*,
                                     VS::Battle::HitResult*,
                                     VS::Battle::HitResult*, int, int,
                                     VS::Battle::ResolutionContext& resolution);
void QueueLiveNonSpellTriggeredRecovery(
    VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
void QueueLivePhysicalAffinityRecovery(
    VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
void QueueLiveAirAffinityRecovery(VS::Battle::ActionDefinition*,
                                  VS::Battle::HitResult*,
                                  VS::Battle::HitResult*, int, int,
                                  VS::Battle::ResolutionContext& resolution);
void QueueLiveFireAffinityRecovery(VS::Battle::ActionDefinition*,
                                   VS::Battle::HitResult*,
                                   VS::Battle::HitResult*, int, int,
                                   VS::Battle::ResolutionContext& resolution);
void QueueLiveEarthAffinityRecovery(VS::Battle::ActionDefinition*,
                                    VS::Battle::HitResult*,
                                    VS::Battle::HitResult*, int, int,
                                    VS::Battle::ResolutionContext& resolution);
void QueueLiveWaterAffinityRecovery(VS::Battle::ActionDefinition*,
                                    VS::Battle::HitResult*,
                                    VS::Battle::HitResult*, int, int,
                                    VS::Battle::ResolutionContext& resolution);
void QueueLiveLightAffinityRecovery(VS::Battle::ActionDefinition*,
                                    VS::Battle::HitResult*,
                                    VS::Battle::HitResult*, int, int,
                                    VS::Battle::ResolutionContext& resolution);
void QueueLiveRandomStrengthIncrease(VS::Battle::ActionDefinition*,
                                     VS::Battle::HitResult*,
                                     VS::Battle::HitResult*, int, int,
                                     VS::Battle::ResolutionContext& resolution);
void QueueLiveRandomIntelligenceIncrease(
    VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
void QueueLiveRandomAgilityIncrease(VS::Battle::ActionDefinition*,
                                    VS::Battle::HitResult*,
                                    VS::Battle::HitResult*, int, int,
                                    VS::Battle::ResolutionContext& resolution);
void QueueLiveRandomMaxHpIncrease(VS::Battle::ActionDefinition*,
                                  VS::Battle::HitResult*,
                                  VS::Battle::HitResult*, int, int,
                                  VS::Battle::ResolutionContext& resolution);
void QueueLiveRandomMaxMpIncrease(VS::Battle::ActionDefinition*,
                                  VS::Battle::HitResult*,
                                  VS::Battle::HitResult*, int, int,
                                  VS::Battle::ResolutionContext& resolution);
void QueueLiveRandomStrengthDecrease(VS::Battle::ActionDefinition*,
                                     VS::Battle::HitResult*,
                                     VS::Battle::HitResult*, int, int,
                                     VS::Battle::ResolutionContext& resolution);
void QueueLiveRandomIntelligenceDecrease(
    VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
void QueueLiveRandomAgilityDecrease(VS::Battle::ActionDefinition*,
                                    VS::Battle::HitResult*,
                                    VS::Battle::HitResult*, int, int,
                                    VS::Battle::ResolutionContext& resolution);
void MarkLiveSourceActionSuccess(VS::Battle::ActionDefinition*,
                                 VS::Battle::HitResult*, VS::Battle::HitResult*,
                                 int, int,
                                 VS::Battle::ResolutionContext& resolution);
void QueueLiveInstantDeath(VS::Battle::ActionDefinition*,
                           VS::Battle::HitResult*, VS::Battle::HitResult*, int,
                           int, VS::Battle::ResolutionContext& resolution);
void QueueLiveDamageBasedArmorWear(VS::Battle::ActionDefinition*,
                                   VS::Battle::HitResult*,
                                   VS::Battle::HitResult*, int, int,
                                   VS::Battle::ResolutionContext& resolution);
void SetLiveActionFlag64(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                         VS::Battle::HitResult*, int, int,
                         VS::Battle::ResolutionContext& resolution);
void SetLiveActionFlag32(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                         VS::Battle::HitResult*, int, int,
                         VS::Battle::ResolutionContext& resolution);
}  // namespace VS::Battle
