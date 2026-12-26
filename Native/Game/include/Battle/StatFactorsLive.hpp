#pragma once

#include "Battle/ResolutionContext.hpp"
#include "Battle/StatValues.hpp"
#include "Content/ActionCatalog.hpp"

namespace VS::Battle {

struct HitResult;
}  // namespace VS::Battle

namespace VS::Battle {
StatValue LiveScalePreviousTargetHit(const VS::Content::ActionRule*,
                                     VS::Battle::HitResult*,
                                     VS::Battle::HitResult*, int, int,
                                     VS::Battle::ResolutionContext& resolution);
StatValue LiveScaleSourceMissingHp(const VS::Content::ActionRule*,
                                   VS::Battle::HitResult*,
                                   VS::Battle::HitResult*, int, int,
                                   VS::Battle::ResolutionContext& resolution);
StatValue LiveScaleTargetCurrentHp(const VS::Content::ActionRule*,
                                   VS::Battle::HitResult*,
                                   VS::Battle::HitResult*, int, int,
                                   VS::Battle::ResolutionContext& resolution);
StatValue LiveWeaponPpWithChainOffset(
    const VS::Content::ActionRule*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
StatValue LiveScaleIncomingSpellDamage(
    const VS::Content::ActionRule*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
StatValue LiveScaleSourceMissingMp(const VS::Content::ActionRule*,
                                   VS::Battle::HitResult*,
                                   VS::Battle::HitResult*, int, int,
                                   VS::Battle::ResolutionContext& resolution);
StatValue LiveScaleIncomingPhysicalDamage(
    const VS::Content::ActionRule*, VS::Battle::HitResult*,
    VS::Battle::HitResult*, int, int,
    VS::Battle::ResolutionContext& resolution);
StatValue LiveTargetMissingHp(const VS::Content::ActionRule*,
                              VS::Battle::HitResult*, VS::Battle::HitResult*,
                              int, int,
                              VS::Battle::ResolutionContext& resolution);
StatValue LiveTargetMissingMp(const VS::Content::ActionRule*,
                              VS::Battle::HitResult*, VS::Battle::HitResult*,
                              int, int,
                              VS::Battle::ResolutionContext& resolution);
StatValue LiveScaleIncomingSpellCost(const VS::Content::ActionRule*,
                                     VS::Battle::HitResult*,
                                     VS::Battle::HitResult*, int, int,
                                     VS::Battle::ResolutionContext& resolution);
StatValue LiveScaleIncomingDamage(const VS::Content::ActionRule*,
                                  VS::Battle::HitResult*,
                                  VS::Battle::HitResult*, int, int,
                                  VS::Battle::ResolutionContext& resolution);
StatValue LiveSourceShieldPp(const VS::Content::ActionRule*,
                             VS::Battle::HitResult*, VS::Battle::HitResult*,
                             int, int,
                             VS::Battle::ResolutionContext& resolution);
}  // namespace VS::Battle
