#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

#include "Actors/AnimationControl.hpp"
#include "Actors/AnimationEvents.hpp"
#include "Actors/NativeSequencePlayback.hpp"
#include "Content/ActorAssetResources.hpp"

namespace VS::Actors {
struct ActorRecord;
struct AnimationPose;

struct NativePosePlayback {
  std::shared_ptr<const Content::SeqBank> bank;
  std::size_t clip = 0;
  NativePoseTracks tracks;
  std::optional<NativeEventCursor> events;
};

// Owned by the asset binding for the exact actor record, not by raw record
// storage. Replacing a bank does not replace the snapshot a pose must unwind.
struct NativeAnimationInstance {
  std::array<std::shared_ptr<const Content::SeqBank>,
             Content::kActorSequenceKindCount>
      banks;
  std::array<std::shared_ptr<const Content::SeqBank>,
             Content::kActorSequenceRefs>
      shared_banks;
  std::array<std::shared_ptr<const Content::AnimationSetTextureSource>,
             Content::kActorSequenceRefs>
      shared_textures;
  std::shared_ptr<const Content::SeqBank> selected;
  NativePosePlayback pose;
  NativePosePlayback blend_pose;
};

[[nodiscard]] NativeAnimationInstance* LiveNativeAnimation(
    const ActorRecord& actor);
[[nodiscard]] NativePosePlayback* LiveNativePose(const ActorRecord& actor,
                                                 const AnimationPose& pose);
[[nodiscard]] bool BindLiveNativeSequence(
    int slot, Content::ActorSequenceKind kind,
    std::shared_ptr<const Content::SeqBank> bank);
[[nodiscard]] std::shared_ptr<const Content::SeqBank>
LiveNativeMaterialSequence();

[[nodiscard]] AnimationLookup LookupLiveActorAnimation(const ActorRecord& actor,
                                                       int animation);
void CopyLiveActorPose(ActorRecord& actor, AnimationPose& destination,
                       const AnimationPose& source);

[[nodiscard]] std::optional<NativeEventCursor> NativePoseEvents(
    const NativePosePlayback& pose);
[[nodiscard]] bool InitializeLiveNativePose(ActorRecord& actor,
                                            AnimationPose& pose);
}  // namespace VS::Actors
