#pragma once
// Hand-maintained (tools/port/owned.csv).

#include "Actors/AnimationPose.hpp"
#include "Actors/SequencePlayback.hpp"

namespace VS::Actors {
struct ActorRecord;
}
namespace VS::Actors {
struct AnimationPose;
}

// Bindings from actor records to the typed skeletal playback
// (SequencePlayback.cpp) over their native SEQ banks (#205).
namespace VS::Actors {
struct ShadowBlendRecord;

// The pose's keys as the typed PoseKeys and SkeletalPose, and their stores.
[[nodiscard]] PoseKeys LoadLivePoseKeys(const VS::Actors::AnimationPose& pose);
void StoreLivePoseKeys(const PoseKeys& keys, VS::Actors::AnimationPose& pose);
[[nodiscard]] SkeletalPose LoadLiveSkeletalPose(
    const VS::Actors::AnimationPose& pose);
void StoreLiveSkeletalPose(const SkeletalPose& typed,
                           VS::Actors::AnimationPose& pose);

void AdvanceLiveSkeletalAnimation(VS::Actors::ActorRecord& actor, int mode);
void BlendLiveActorPose(VS::Actors::AnimationPose& destination,
                        VS::Actors::AnimationPose& source, int bones, int frame,
                        int frames, VS::Actors::ActorRecord* actor = nullptr);
// The actor record's shadow blend as the typed ShadowBlend, and its store.
[[nodiscard]] ShadowBlend LoadLiveShadowBlend(const ShadowBlendRecord& live);
void StoreLiveShadowBlend(const ShadowBlend& shadow, ShadowBlendRecord& live);
}  // namespace VS::Actors
