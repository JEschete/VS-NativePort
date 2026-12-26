#pragma once

#include "Battle/ResolutionContext.hpp"
#include "Content/ActionCatalog.hpp"
// Hand-maintained (tools/port/owned.csv).

namespace VS::Battle {

struct HitResult;
}  // namespace VS::Battle

namespace VS::Battle {
int QueueLiveApplicableStatusChanges(int status_id, VS::Battle::HitResult* hit,
                                     ResolutionContext& resolution);
int QueueLiveStatusRemovalMask(int status_id, VS::Battle::HitResult* hit,
                               ResolutionContext& resolution);
// Action-effect mediators are void callbacks; incidental MIPS v0 values
// belong only to the differential projection, not this production contract.
void QueueLiveStrengthDown(const VS::Content::ActionRule*,
                           VS::Battle::HitResult*,
                           VS::Battle::HitResult* target, int, int,
                           VS::Battle::ResolutionContext& resolution);
void QueueLiveIntelligenceDown(const VS::Content::ActionRule*,
                               VS::Battle::HitResult*,
                               VS::Battle::HitResult* target, int, int,
                               VS::Battle::ResolutionContext& resolution);
void QueueLiveAgilityDown(const VS::Content::ActionRule*,
                          VS::Battle::HitResult*, VS::Battle::HitResult* target,
                          int, int, VS::Battle::ResolutionContext& resolution);
void QueueLiveEquipmentDown(const VS::Content::ActionRule*,
                            VS::Battle::HitResult*,
                            VS::Battle::HitResult* target, int, int,
                            VS::Battle::ResolutionContext& resolution);
void QueueLiveHalfMovement(const VS::Content::ActionRule*,
                           VS::Battle::HitResult*,
                           VS::Battle::HitResult* target, int, int,
                           VS::Battle::ResolutionContext& resolution);
void QueueLiveStrengthUp(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                         VS::Battle::HitResult* target, int, int,
                         VS::Battle::ResolutionContext& resolution);
void QueueLiveIntelligenceUp(const VS::Content::ActionRule*,
                             VS::Battle::HitResult*,
                             VS::Battle::HitResult* target, int, int,
                             VS::Battle::ResolutionContext& resolution);
void QueueLiveAgilityUp(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                        VS::Battle::HitResult* target, int, int,
                        VS::Battle::ResolutionContext& resolution);
void QueueLiveEquipmentUp(const VS::Content::ActionRule*,
                          VS::Battle::HitResult*, VS::Battle::HitResult* target,
                          int, int, VS::Battle::ResolutionContext& resolution);
void QueueLiveQuicken(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                      VS::Battle::HitResult* target, int, int,
                      VS::Battle::ResolutionContext& resolution);
void QueueLiveSilence(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                      VS::Battle::HitResult* target, int, int,
                      VS::Battle::ResolutionContext& resolution);
void QueueLiveMagicWard(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                        VS::Battle::HitResult* target, int, int,
                        VS::Battle::ResolutionContext& resolution);
void QueueLiveRegeneration(const VS::Content::ActionRule*,
                           VS::Battle::HitResult*,
                           VS::Battle::HitResult* target, int, int,
                           VS::Battle::ResolutionContext& resolution);
void QueueLiveBanish(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                     VS::Battle::HitResult* target, int, int execute_action,
                     VS::Battle::ResolutionContext& resolution);
void QueueLiveParalysis(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                        VS::Battle::HitResult* target, int, int,
                        VS::Battle::ResolutionContext& resolution);
void QueueLivePoison(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                     VS::Battle::HitResult* target, int, int,
                     VS::Battle::ResolutionContext& resolution);
void QueueLiveNumbness(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                       VS::Battle::HitResult* target, int, int,
                       VS::Battle::ResolutionContext& resolution);
void QueueLiveCurse(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                    VS::Battle::HitResult* target, int, int,
                    VS::Battle::ResolutionContext& resolution);
void QueueLiveAirAttackUp(const VS::Content::ActionRule*,
                          VS::Battle::HitResult*, VS::Battle::HitResult* target,
                          int, int, VS::Battle::ResolutionContext& resolution);
void QueueLiveFireAttackUp(const VS::Content::ActionRule*,
                           VS::Battle::HitResult*,
                           VS::Battle::HitResult* target, int, int,
                           VS::Battle::ResolutionContext& resolution);
void QueueLiveEarthAttackUp(const VS::Content::ActionRule*,
                            VS::Battle::HitResult*,
                            VS::Battle::HitResult* target, int, int,
                            VS::Battle::ResolutionContext& resolution);
void QueueLiveWaterAttackUp(const VS::Content::ActionRule*,
                            VS::Battle::HitResult*,
                            VS::Battle::HitResult* target, int, int,
                            VS::Battle::ResolutionContext& resolution);
void QueueLiveAirDefenseUp(const VS::Content::ActionRule*,
                           VS::Battle::HitResult*,
                           VS::Battle::HitResult* target, int, int,
                           VS::Battle::ResolutionContext& resolution);
void QueueLiveFireDefenseUp(const VS::Content::ActionRule*,
                            VS::Battle::HitResult*,
                            VS::Battle::HitResult* target, int, int,
                            VS::Battle::ResolutionContext& resolution);
void QueueLiveEarthDefenseUp(const VS::Content::ActionRule*,
                             VS::Battle::HitResult*,
                             VS::Battle::HitResult* target, int, int,
                             VS::Battle::ResolutionContext& resolution);
void QueueLiveWaterDefenseUp(const VS::Content::ActionRule*,
                             VS::Battle::HitResult*,
                             VS::Battle::HitResult* target, int, int,
                             VS::Battle::ResolutionContext& resolution);
void QueueLiveParalysisCure(const VS::Content::ActionRule*,
                            VS::Battle::HitResult*,
                            VS::Battle::HitResult* target, int, int,
                            VS::Battle::ResolutionContext& resolution);
void QueueLivePoisonCure(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                         VS::Battle::HitResult* target, int, int,
                         VS::Battle::ResolutionContext& resolution);
void QueueLiveCurseCure(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                        VS::Battle::HitResult* target, int, int,
                        VS::Battle::ResolutionContext& resolution);
void QueueLiveNumbnessCure(const VS::Content::ActionRule*,
                           VS::Battle::HitResult*,
                           VS::Battle::HitResult* target, int, int,
                           VS::Battle::ResolutionContext& resolution);
void QueueLiveDispel(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                     VS::Battle::HitResult* target, int, int,
                     VS::Battle::ResolutionContext& resolution);
void QueueLiveNegativeStatusCure(const VS::Content::ActionRule*,
                                 VS::Battle::HitResult*,
                                 VS::Battle::HitResult* target, int, int,
                                 VS::Battle::ResolutionContext& resolution);
}  // namespace VS::Battle
