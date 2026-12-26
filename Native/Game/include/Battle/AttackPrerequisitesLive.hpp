#pragma once
// Hand-maintained (tools/port/owned.csv).

#include "Battle/AttackPrerequisites.hpp"
#include "Content/ActionCatalog.hpp"

namespace VS::Battle {
struct ResolutionContext;
}  // namespace VS::Battle

// Binds hit resolution to typed prerequisites using its owned stats. A null
// action or target, a hit past the action's two hits, a rule past the table and
// an absent target actor are refused with a warning on the "battle.targeting"
// channel.
namespace VS::Battle {
// decomp: canPerformAttack (src/BATTLE/BATTLE.PRG/146C.c:10458; was
// _canPerformAttack): 1 when the hit's prerequisite lets it apply, else 0.
int LiveCheckActionHitPrerequisite(const VS::Content::ActionRule* action,
                                   unsigned char* target_result_bytes,
                                   int hit_number,
                                   ResolutionContext& resolution);

// The attackPrerequisiteFunctions slots of the typed rules; each runs
// its rule on the target actor named by the hit's target result bytes.
int RejectAttackPrerequisiteSlot(const VS::Content::ActionRule* action,
                                 unsigned char* target_result_bytes);
int AcceptAttackPrerequisiteSlot(const VS::Content::ActionRule* action,
                                 unsigned char* target_result_bytes);
int IsAttackTargetUndeadSlot(const VS::Content::ActionRule* action,
                             unsigned char* target_result_bytes);
int IsAttackTargetLivingSlot(const VS::Content::ActionRule* action,
                             unsigned char* target_result_bytes);
int CanApplyStrengthDownSlot(const VS::Content::ActionRule* action,
                             unsigned char* target_result_bytes);
int CanApplyIntelligenceDownSlot(const VS::Content::ActionRule* action,
                                 unsigned char* target_result_bytes);
int CanApplyAgilityDownSlot(const VS::Content::ActionRule* action,
                            unsigned char* target_result_bytes);
int CanApplyEquipmentDownSlot(const VS::Content::ActionRule* action,
                              unsigned char* target_result_bytes);
int CanApplyHalfMovementSlot(const VS::Content::ActionRule* action,
                             unsigned char* target_result_bytes);
int CanApplyStrengthUpSlot(const VS::Content::ActionRule* action,
                           unsigned char* target_result_bytes);
int CanApplyIntelligenceUpSlot(const VS::Content::ActionRule* action,
                               unsigned char* target_result_bytes);
int CanApplyAgilityUpSlot(const VS::Content::ActionRule* action,
                          unsigned char* target_result_bytes);
int CanApplyEquipmentUpSlot(const VS::Content::ActionRule* action,
                            unsigned char* target_result_bytes);
int CanApplyQuickenSlot(const VS::Content::ActionRule* action,
                        unsigned char* target_result_bytes);
int CanApplySilenceSlot(const VS::Content::ActionRule* action,
                        unsigned char* target_result_bytes);
int CanApplyMagicWardSlot(const VS::Content::ActionRule* action,
                          unsigned char* target_result_bytes);
int CanApplyRegenerationSlot(const VS::Content::ActionRule* action,
                             unsigned char* target_result_bytes);
int CanApplyParalysisSlot(const VS::Content::ActionRule* action,
                          unsigned char* target_result_bytes);
int CanApplyPoisonSlot(const VS::Content::ActionRule* action,
                       unsigned char* target_result_bytes);
int CanApplyNumbnessSlot(const VS::Content::ActionRule* action,
                         unsigned char* target_result_bytes);
int CanApplyCurseSlot(const VS::Content::ActionRule* action,
                      unsigned char* target_result_bytes);
int CanApplyAirAttackUpSlot(const VS::Content::ActionRule* action,
                            unsigned char* target_result_bytes);
int CanApplyFireAttackUpSlot(const VS::Content::ActionRule* action,
                             unsigned char* target_result_bytes);
int CanApplyEarthAttackUpSlot(const VS::Content::ActionRule* action,
                              unsigned char* target_result_bytes);
int CanApplyWaterAttackUpSlot(const VS::Content::ActionRule* action,
                              unsigned char* target_result_bytes);
int CanApplyAirDefenseUpSlot(const VS::Content::ActionRule* action,
                             unsigned char* target_result_bytes);
int CanApplyFireDefenseUpSlot(const VS::Content::ActionRule* action,
                              unsigned char* target_result_bytes);
int CanApplyEarthDefenseUpSlot(const VS::Content::ActionRule* action,
                               unsigned char* target_result_bytes);
int CanApplyWaterDefenseUpSlot(const VS::Content::ActionRule* action,
                               unsigned char* target_result_bytes);
int CanApplyBanishSlot(const VS::Content::ActionRule* action,
                       unsigned char* target_result_bytes);
int CanApplyExorciseSlot(const VS::Content::ActionRule* action,
                         unsigned char* target_result_bytes);
int CanApplyDrainSlot(const VS::Content::ActionRule* action,
                      unsigned char* target_result_bytes);
int IgnoreAttackPrerequisiteSlot(const VS::Content::ActionRule* action,
                                 unsigned char* target_result_bytes);
}  // namespace VS::Battle
