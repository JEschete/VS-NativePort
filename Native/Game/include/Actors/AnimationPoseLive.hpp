#pragma once
// Hand-maintained (tools/port/owned.csv).

#include "Actors/AnimationPose.hpp"
#include "Core/Math/Records.hpp"

namespace VS::Actors {
struct ActorRecord;
}
namespace VS::Actors {
struct AnimationPose;
}

// Bindings from actor records to the typed animation pose (AnimationPose.cpp)
// and event script (AnimationEvents.cpp) over the actor's native SEQ banks
// (NativeAnimationLive.hpp); the packed bank path is retired (#205).
// Generated callers keep the original call shapes (copy_fixups.py
// OWNED_CALL_BINDINGS).
namespace VS::Actors {
// The actor record fields that select and size its animation banks.
[[nodiscard]] AnimationBankLimits LiveAnimationBankLimits(
    const VS::Actors::ActorRecord& actor);
// decomp: BATTLE.PRG func_800AD714. Runs `pose`'s due events in `mode`
// (AnimationEventMode); returns the impact frame for kFindImpact, else 0. A
// mode outside AnimationEventMode is refused.
int RunLiveAnimationEvents(VS::Actors::ActorRecord& actor,
                           VS::Actors::AnimationPose& pose, int mode);
// decomp: BATTLE.PRG func_800AE47C. Reverts the native pose's vertex events
// on the displayed pose; -1 when they cannot be reverted, else 0.
int RestartLiveAnimationEvents(VS::Actors::ActorRecord& actor);

// decomp: BATTLE.PRG func_800AD008. Starts `pose` at the actor's animation:
// its native clip, else frame 0 without root motion.
void InitializeLiveActorAnimationPose(VS::Actors::ActorRecord* actor,
                                      VS::Actors::AnimationPose* pose);
// decomp: BATTLE.PRG func_800AF6E8.
void UpdateLiveActorAnimationBlend(VS::Actors::ActorRecord* actor);
// decomp: BATTLE.PRG func_800B002C.
void UpdateLiveMotionAndLookAt(VS::Actors::ActorRecord* actor, int skip_tweens);
// decomp: BATTLE.PRG func_800B26B8. Stores the transform of `bone`, locked to
// saved matrix `saved` (1 or 2), in the skeleton pose and the actor.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
void ApplyLiveLockedBoneTransform(VS::Actors::ActorRecord* actor,
                                  const VS::Core::Math::MATRIX* parent,
                                  int bone, int saved);
}  // namespace VS::Actors
