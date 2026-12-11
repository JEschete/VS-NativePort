#pragma once

#include <cstddef>
#include <cstdint>

#include "Core/Math/Records.hpp"

namespace VS::Battle {
void PlayLiveMeleeAttackAnimation(int slot, VS::Core::Math::SVECTOR* target,
                                  int parameter);
void PlayLiveDefenseAnimation(int slot, VS::Core::Math::SVECTOR* target);
void SetLiveEnemyCombatPose(int slot, int mode);
void PlayLiveActorDamageReaction(int slot,
                                 VS::Core::Math::SVECTOR* source_position);
void PlayLiveTargetDamageReaction(int slot,
                                  VS::Core::Math::SVECTOR* source_position,
                                  std::size_t visited_hit_count);
void PlayLiveSpellCastAnimation(int slot, VS::Core::Math::SVECTOR* target,
                                int phase);
void PlayLiveChainAbilityAnimation(int slot, VS::Core::Math::SVECTOR* target,
                                   int ability, int sequence);
void PlayLiveDefenseAbilityAnimation(int slot, VS::Core::Math::SVECTOR* target,
                                     int unused);
void PlayLiveSpecialActionAnimation(int slot, VS::Core::Math::SVECTOR* target,
                                    int mode);
void PlayLiveBreakArtAnimation(int slot, VS::Core::Math::SVECTOR* target,
                               int mode);
void FinishLiveEnemyCombatPose(int slot, std::int16_t facing);
}  // namespace VS::Battle
