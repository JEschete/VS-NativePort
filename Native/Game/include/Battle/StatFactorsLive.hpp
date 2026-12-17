#pragma once

#include "Battle/ResolutionContext.hpp"
#include "Battle/StatValues.hpp"

namespace VS::Battle {

struct ActionDefinition;
struct HitResult;
}  // namespace VS::Battle

namespace VS::Battle {
StatValue LiveScalePreviousTargetHit(VS::Battle::ActionDefinition*,
                                     VS::Battle::HitResult*,
                                     VS::Battle::HitResult*, int, int,
                                     VS::Battle::ResolutionContext& resolution);
StatValue LiveScaleSourceMissingHp(VS::Battle::ActionDefinition*,
                                   VS::Battle::HitResult*,
                                   VS::Battle::HitResult*, int, int,
                                   VS::Battle::ResolutionContext& resolution);
StatValue LiveScaleTargetCurrentHp(VS::Battle::ActionDefinition*,
                                   VS::Battle::HitResult*,
                                   VS::Battle::HitResult*, int, int,
                                   VS::Battle::ResolutionContext& resolution);
StatValue LiveWeaponPpWithChainOffset(
    VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
StatValue LiveScaleIncomingSpellDamage(
    VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
StatValue LiveScaleSourceMissingMp(VS::Battle::ActionDefinition*,
                                   VS::Battle::HitResult*,
                                   VS::Battle::HitResult*, int, int,
                                   VS::Battle::ResolutionContext& resolution);
StatValue LiveScaleIncomingPhysicalDamage(
    VS::Battle::ActionDefinition*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
StatValue LiveTargetMissingHp(VS::Battle::ActionDefinition*,
                              VS::Battle::HitResult*, VS::Battle::HitResult*,
                              int, int,
                              VS::Battle::ResolutionContext& resolution);
StatValue LiveTargetMissingMp(VS::Battle::ActionDefinition*,
                              VS::Battle::HitResult*, VS::Battle::HitResult*,
                              int, int,
                              VS::Battle::ResolutionContext& resolution);
StatValue LiveScaleIncomingSpellCost(VS::Battle::ActionDefinition*,
                                     VS::Battle::HitResult*,
                                     VS::Battle::HitResult*, int, int,
                                     VS::Battle::ResolutionContext& resolution);
StatValue LiveScaleIncomingDamage(VS::Battle::ActionDefinition*,
                                  VS::Battle::HitResult*,
                                  VS::Battle::HitResult*, int, int,
                                  VS::Battle::ResolutionContext& resolution);
StatValue LiveSourceShieldPp(VS::Battle::ActionDefinition*,
                             VS::Battle::HitResult*, VS::Battle::HitResult*,
                             int, int,
                             VS::Battle::ResolutionContext& resolution);
}  // namespace VS::Battle
