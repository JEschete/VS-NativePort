#pragma once

#include "Battle/ResolutionContext.hpp"
#include "Content/ActionCatalog.hpp"
// Hand-maintained (tools/port/owned.csv).

namespace VS::Battle {

struct HitResult;
}  // namespace VS::Battle

namespace VS::Battle {
void QueueLiveWeaponPpRecovery(const VS::Content::ActionRule*,
                               VS::Battle::HitResult*, VS::Battle::HitResult*,
                               int, int,
                               VS::Battle::ResolutionContext& resolution);
void QueueLiveWeaponDpRecovery(const VS::Content::ActionRule*,
                               VS::Battle::HitResult*, VS::Battle::HitResult*,
                               int, int,
                               VS::Battle::ResolutionContext& resolution);
void QueueLiveRiskRecovery(const VS::Content::ActionRule*,
                           VS::Battle::HitResult*, VS::Battle::HitResult*, int,
                           int, VS::Battle::ResolutionContext& resolution);
void QueueLiveHitDamageAndEquipmentWear(
    const VS::Content::ActionRule*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
void QueueLiveMpDrain(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                      VS::Battle::HitResult*, int, int,
                      VS::Battle::ResolutionContext& resolution);
void QueueLiveWeaponPpDrain(const VS::Content::ActionRule*,
                            VS::Battle::HitResult*, VS::Battle::HitResult*, int,
                            int, VS::Battle::ResolutionContext& resolution);
void QueueLiveShieldPpDrain(const VS::Content::ActionRule*,
                            VS::Battle::HitResult*, VS::Battle::HitResult*, int,
                            int, VS::Battle::ResolutionContext& resolution);
void QueueLiveHpRecovery(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                         VS::Battle::HitResult*, int, int,
                         VS::Battle::ResolutionContext& resolution);
void QueueLiveMpRecovery(const VS::Content::ActionRule*, VS::Battle::HitResult*,
                         VS::Battle::HitResult*, int, int,
                         VS::Battle::ResolutionContext& resolution);
}  // namespace VS::Battle
