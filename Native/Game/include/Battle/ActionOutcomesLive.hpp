#pragma once
// Hand-maintained (tools/port/owned.csv).

#include "State/Progress.hpp"

namespace VS::Core::Math {
struct SVECTOR;
}  // namespace VS::Core::Math

namespace VS::Battle {
void ResolveLiveEnemyDefeat(int source_actor, int target_actor, int count_kill);
int PlayLiveWeaponHitSounds(int source_actor);
// The original module ABI retains its unread position argument.
void ApplyLiveActionSourceEffects(int source_actor,
                                  VS::Core::Math::SVECTOR* unused);
int BeginLiveActorDefeatAnimation(int actor);
void ApplyLearnedActionUnlocks(State::ActionUnlocks learned);
}  // namespace VS::Battle
