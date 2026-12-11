#pragma once

#include "Battle/ResolutionContext.hpp"
// Hand-maintained (tools/port/owned.csv).

namespace VS::Battle {

struct ActionDefinition;
struct HitResult;
}  // namespace VS::Battle

namespace VS::Battle {
void QueueLiveWeaponPpRecovery(VS::Battle::ActionDefinition*,
                               VS::Battle::HitResult*, VS::Battle::HitResult*,
                               int, int,
                               VS::Battle::ResolutionContext& resolution);
void QueueLiveWeaponDpRecovery(VS::Battle::ActionDefinition*,
                               VS::Battle::HitResult*, VS::Battle::HitResult*,
                               int, int,
                               VS::Battle::ResolutionContext& resolution);
void QueueLiveRiskRecovery(VS::Battle::ActionDefinition*,
                           VS::Battle::HitResult*, VS::Battle::HitResult*, int,
                           int, VS::Battle::ResolutionContext& resolution);
void QueueLiveHitDamageAndEquipmentWear(
    VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
void QueueLiveMpDrain(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                      VS::Battle::HitResult*, int, int,
                      VS::Battle::ResolutionContext& resolution);
void QueueLiveWeaponPpDrain(VS::Battle::ActionDefinition*,
                            VS::Battle::HitResult*, VS::Battle::HitResult*, int,
                            int, VS::Battle::ResolutionContext& resolution);
void QueueLiveShieldPpDrain(VS::Battle::ActionDefinition*,
                            VS::Battle::HitResult*, VS::Battle::HitResult*, int,
                            int, VS::Battle::ResolutionContext& resolution);
void QueueLiveHpRecovery(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                         VS::Battle::HitResult*, int, int,
                         VS::Battle::ResolutionContext& resolution);
void QueueLiveMpRecovery(VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
                         VS::Battle::HitResult*, int, int,
                         VS::Battle::ResolutionContext& resolution);
}  // namespace VS::Battle
