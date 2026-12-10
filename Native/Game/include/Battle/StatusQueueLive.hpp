#pragma once

#include "Battle/ResolutionContext.hpp"
// Hand-maintained (tools/port/owned.csv).

namespace VS::Battle {

struct ActionDefinition;
struct HitResult;
}  // namespace VS::Battle

namespace VS::Battle {
int QueueLiveApplicableStatusChanges(int status_id, VS::Battle::HitResult* hit,
                                     ResolutionContext& resolution);
int QueueLiveStatusRemovalMask(int status_id, VS::Battle::HitResult* hit,
                               ResolutionContext& resolution);
// Action-effect mediators are void callbacks; incidental MIPS v0 values
// belong only to the differential projection, not this production contract.
void QueueLiveStrengthDown(VS::Battle::ActionDefinition*,
                           VS::Battle::HitResult*,
                           VS::Battle::HitResult* target, int, int,
                           VS::Battle::ResolutionContext& resolution);
void QueueLiveIntelligenceDown(VS::Battle::ActionDefinition*,
                               VS::Battle::HitResult*,
                               VS::Battle::HitResult* target, int, int,
                               VS::Battle::ResolutionContext& resolution);
void QueueLiveAgilityDown(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                          VS::Battle::HitResult* target, int, int,
                          VS::Battle::ResolutionContext& resolution);
void QueueLiveEquipmentDown(VS::Battle::ActionDefinition*,
                            VS::Battle::HitResult*,
                            VS::Battle::HitResult* target, int, int,
                            VS::Battle::ResolutionContext& resolution);
void QueueLiveHalfMovement(VS::Battle::ActionDefinition*,
                           VS::Battle::HitResult*,
                           VS::Battle::HitResult* target, int, int,
                           VS::Battle::ResolutionContext& resolution);
void QueueLiveStrengthUp(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                         VS::Battle::HitResult* target, int, int,
                         VS::Battle::ResolutionContext& resolution);
void QueueLiveIntelligenceUp(VS::Battle::ActionDefinition*,
                             VS::Battle::HitResult*,
                             VS::Battle::HitResult* target, int, int,
                             VS::Battle::ResolutionContext& resolution);
void QueueLiveAgilityUp(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                        VS::Battle::HitResult* target, int, int,
                        VS::Battle::ResolutionContext& resolution);
void QueueLiveEquipmentUp(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                          VS::Battle::HitResult* target, int, int,
                          VS::Battle::ResolutionContext& resolution);
void QueueLiveQuicken(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                      VS::Battle::HitResult* target, int, int,
                      VS::Battle::ResolutionContext& resolution);
void QueueLiveSilence(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                      VS::Battle::HitResult* target, int, int,
                      VS::Battle::ResolutionContext& resolution);
void QueueLiveMagicWard(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                        VS::Battle::HitResult* target, int, int,
                        VS::Battle::ResolutionContext& resolution);
void QueueLiveRegeneration(VS::Battle::ActionDefinition*,
                           VS::Battle::HitResult*,
                           VS::Battle::HitResult* target, int, int,
                           VS::Battle::ResolutionContext& resolution);
void QueueLiveBanish(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                     VS::Battle::HitResult* target, int, int execute_action,
                     VS::Battle::ResolutionContext& resolution);
void QueueLiveParalysis(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                        VS::Battle::HitResult* target, int, int,
                        VS::Battle::ResolutionContext& resolution);
void QueueLivePoison(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                     VS::Battle::HitResult* target, int, int,
                     VS::Battle::ResolutionContext& resolution);
void QueueLiveNumbness(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                       VS::Battle::HitResult* target, int, int,
                       VS::Battle::ResolutionContext& resolution);
void QueueLiveCurse(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                    VS::Battle::HitResult* target, int, int,
                    VS::Battle::ResolutionContext& resolution);
void QueueLiveAirAttackUp(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                          VS::Battle::HitResult* target, int, int,
                          VS::Battle::ResolutionContext& resolution);
void QueueLiveFireAttackUp(VS::Battle::ActionDefinition*,
                           VS::Battle::HitResult*,
                           VS::Battle::HitResult* target, int, int,
                           VS::Battle::ResolutionContext& resolution);
void QueueLiveEarthAttackUp(VS::Battle::ActionDefinition*,
                            VS::Battle::HitResult*,
                            VS::Battle::HitResult* target, int, int,
                            VS::Battle::ResolutionContext& resolution);
void QueueLiveWaterAttackUp(VS::Battle::ActionDefinition*,
                            VS::Battle::HitResult*,
                            VS::Battle::HitResult* target, int, int,
                            VS::Battle::ResolutionContext& resolution);
void QueueLiveAirDefenseUp(VS::Battle::ActionDefinition*,
                           VS::Battle::HitResult*,
                           VS::Battle::HitResult* target, int, int,
                           VS::Battle::ResolutionContext& resolution);
void QueueLiveFireDefenseUp(VS::Battle::ActionDefinition*,
                            VS::Battle::HitResult*,
                            VS::Battle::HitResult* target, int, int,
                            VS::Battle::ResolutionContext& resolution);
void QueueLiveEarthDefenseUp(VS::Battle::ActionDefinition*,
                             VS::Battle::HitResult*,
                             VS::Battle::HitResult* target, int, int,
                             VS::Battle::ResolutionContext& resolution);
void QueueLiveWaterDefenseUp(VS::Battle::ActionDefinition*,
                             VS::Battle::HitResult*,
                             VS::Battle::HitResult* target, int, int,
                             VS::Battle::ResolutionContext& resolution);
void QueueLiveParalysisCure(VS::Battle::ActionDefinition*,
                            VS::Battle::HitResult*,
                            VS::Battle::HitResult* target, int, int,
                            VS::Battle::ResolutionContext& resolution);
void QueueLivePoisonCure(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                         VS::Battle::HitResult* target, int, int,
                         VS::Battle::ResolutionContext& resolution);
void QueueLiveCurseCure(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                        VS::Battle::HitResult* target, int, int,
                        VS::Battle::ResolutionContext& resolution);
void QueueLiveNumbnessCure(VS::Battle::ActionDefinition*,
                           VS::Battle::HitResult*,
                           VS::Battle::HitResult* target, int, int,
                           VS::Battle::ResolutionContext& resolution);
void QueueLiveDispel(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                     VS::Battle::HitResult* target, int, int,
                     VS::Battle::ResolutionContext& resolution);
void QueueLiveNegativeStatusCure(VS::Battle::ActionDefinition*,
                                 VS::Battle::HitResult*,
                                 VS::Battle::HitResult* target, int, int,
                                 VS::Battle::ResolutionContext& resolution);
}  // namespace VS::Battle
