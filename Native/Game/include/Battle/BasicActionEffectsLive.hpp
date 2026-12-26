#pragma once

#include "Battle/ResolutionContext.hpp"
#include "Content/ActionCatalog.hpp"
// Hand-maintained (tools/port/owned.csv).

namespace VS::Battle {

struct HitResult;
}  // namespace VS::Battle

namespace VS::Battle {
void QueueLiveDarkAffinityRecovery(const VS::Content::ActionRule*,
                                   VS::Battle::HitResult*,
                                   VS::Battle::HitResult*, int, int,
                                   VS::Battle::ResolutionContext& resolution);
void QueueLiveDamageTriggeredRecovery(
    const VS::Content::ActionRule*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
void QueueLiveSpellTriggeredRecovery(const VS::Content::ActionRule*,
                                     VS::Battle::HitResult*,
                                     VS::Battle::HitResult*, int, int,
                                     VS::Battle::ResolutionContext& resolution);
void QueueLiveNonSpellTriggeredRecovery(
    const VS::Content::ActionRule*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
void QueueLivePhysicalAffinityRecovery(
    const VS::Content::ActionRule*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
void QueueLiveAirAffinityRecovery(const VS::Content::ActionRule*,
                                  VS::Battle::HitResult*,
                                  VS::Battle::HitResult*, int, int,
                                  VS::Battle::ResolutionContext& resolution);
void QueueLiveFireAffinityRecovery(const VS::Content::ActionRule*,
                                   VS::Battle::HitResult*,
                                   VS::Battle::HitResult*, int, int,
                                   VS::Battle::ResolutionContext& resolution);
void QueueLiveEarthAffinityRecovery(const VS::Content::ActionRule*,
                                    VS::Battle::HitResult*,
                                    VS::Battle::HitResult*, int, int,
                                    VS::Battle::ResolutionContext& resolution);
void QueueLiveWaterAffinityRecovery(const VS::Content::ActionRule*,
                                    VS::Battle::HitResult*,
                                    VS::Battle::HitResult*, int, int,
                                    VS::Battle::ResolutionContext& resolution);
void QueueLiveLightAffinityRecovery(const VS::Content::ActionRule*,
                                    VS::Battle::HitResult*,
                                    VS::Battle::HitResult*, int, int,
                                    VS::Battle::ResolutionContext& resolution);
void QueueLiveRandomStrengthIncrease(const VS::Content::ActionRule*,
                                     VS::Battle::HitResult*,
                                     VS::Battle::HitResult*, int, int,
                                     VS::Battle::ResolutionContext& resolution);
void QueueLiveRandomIntelligenceIncrease(
    const VS::Content::ActionRule*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
void QueueLiveRandomAgilityIncrease(const VS::Content::ActionRule*,
                                    VS::Battle::HitResult*,
                                    VS::Battle::HitResult*, int, int,
                                    VS::Battle::ResolutionContext& resolution);
void QueueLiveRandomMaxHpIncrease(const VS::Content::ActionRule*,
                                  VS::Battle::HitResult*,
                                  VS::Battle::HitResult*, int, int,
                                  VS::Battle::ResolutionContext& resolution);
void QueueLiveRandomMaxMpIncrease(const VS::Content::ActionRule*,
                                  VS::Battle::HitResult*,
                                  VS::Battle::HitResult*, int, int,
                                  VS::Battle::ResolutionContext& resolution);
void QueueLiveRandomStrengthDecrease(const VS::Content::ActionRule*,
                                     VS::Battle::HitResult*,
                                     VS::Battle::HitResult*, int, int,
                                     VS::Battle::ResolutionContext& resolution);
void QueueLiveRandomIntelligenceDecrease(
    const VS::Content::ActionRule*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
void QueueLiveRandomAgilityDecrease(const VS::Content::ActionRule*,
                                    VS::Battle::HitResult*,
                                    VS::Battle::HitResult*, int, int,
                                    VS::Battle::ResolutionContext& resolution);
void MarkLiveSourceActionSuccess(const VS::Content::ActionRule*,
                                 VS::Battle::HitResult*, VS::Battle::HitResult*,
                                 int, int,
                                 VS::Battle::ResolutionContext& resolution);
void QueueLiveInstantDeath(const VS::Content::ActionRule*,
                           VS::Battle::HitResult*, VS::Battle::HitResult*, int,
                           int, VS::Battle::ResolutionContext& resolution);
void QueueLiveDamageBasedArmorWear(const VS::Content::ActionRule*,
                                   VS::Battle::HitResult*,
                                   VS::Battle::HitResult*, int, int,
                                   VS::Battle::ResolutionContext& resolution);
void SetLiveActionFlag64(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                         VS::Battle::HitResult*, int, int,
                         VS::Battle::ResolutionContext& resolution);
void SetLiveActionFlag32(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                         VS::Battle::HitResult*, int, int,
                         VS::Battle::ResolutionContext& resolution);
}  // namespace VS::Battle
