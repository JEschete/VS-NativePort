// Hand-maintained (tools/port/owned.csv).
// Live binding for skeletal SEQ playback (SequencePlayback.cpp): actor records,
// their poses and the native SEQ banks they play.
#include "Actors/SequencePlaybackLive.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

#include "Actors/ActorRecord.hpp"
#include "Actors/Animation.hpp"
#include "Actors/AnimationControlLive.hpp"
#include "Actors/AnimationPoseLive.hpp"
#include "Actors/NativeAnimationLive.hpp"
#include "Actors/Shadow.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Math/Records.hpp"
#include "Core/Math/ScalarMath.hpp"

using VS::Core::Math::SVECTOR;

namespace VS::Actors {
namespace {
using VS::Core::Math::WrapSigned16;

static_assert(std::extent_v<decltype(VS::Actors::AnimationPose::bone_keys)> ==
              kPoseKeyCount);
static_assert(std::extent_v<decltype(VS::Actors::AnimationPose::scale_keys)> ==
              kPoseKeyCount);
static_assert(
    std::extent_v<decltype(VS::Actors::AnimationPose::rotation_deltas)> ==
    kPoseKeyCount);
static_assert(
    std::extent_v<decltype(VS::Actors::AnimationPose::scale_deltas)> ==
    kPoseKeyCount);

constexpr const char* kChannel = "actors.sequence";

// Reports a track overrun once until a different bank or animation overruns,
// since playback hits the same problem every frame.
void ReportTrackOverrun(const void* bank, int animation) {
  struct Last {
    const void* bank = nullptr;
    int animation = -1;
  };
  static Last last;
  if (last.bank == bank && last.animation == animation) {
    return;
  }
  last = {bank, animation};
  VS::Core::Errorf(kChannel,
                   "SEQ bank %p animation %d has a track that runs past its "
                   "commands; skipped",
                   bank, animation);
}

PoseVector FromLive(const SVECTOR& vector) {
  return {vector.vx, vector.vy, vector.vz,
          static_cast<std::uint16_t>(vector.pad)};
}

void ToLive(const PoseVector& vector, SVECTOR& live) {
  live.vx = vector.x;
  live.vy = vector.y;
  live.vz = vector.z;
  live.pad = static_cast<std::int16_t>(vector.word);
}

void LoadKeys(std::span<const SVECTOR, kPoseKeyCount> live,
              PoseKeyArray& keys) {
  std::ranges::transform(live, keys.begin(), FromLive);
}

void StoreKeys(const PoseKeyArray& keys,
               std::span<SVECTOR, kPoseKeyCount> live) {
  for (std::size_t index = 0; index < kPoseKeyCount; ++index) {
    ToLive(keys[index], live[index]);
  }
}

void ApplyLivePoseTracks(VS::Actors::ActorRecord& actor,
                         VS::Actors::AnimationPose& pose, TrackFrames frames) {
  auto* native = LiveNativePose(actor, pose);
  if (native == nullptr || !native->bank) return;
  const void* bank = native->bank.get();
  SkeletalPose typed = LoadLiveSkeletalPose(pose);
  const PoseTrackResult result = ApplyNativePoseTracks(
      *native->bank, native->clip, actor.instance.bone_count, frames, typed,
      native->tracks);
  StoreLiveSkeletalPose(typed, pose);
  if (result.moved) {
    SVECTOR& position = actor.instance.position;
    position.vx = WrapSigned16(static_cast<std::uint32_t>(position.vx) +
                               static_cast<std::uint32_t>(result.step.x));
    position.vy = WrapSigned16(static_cast<std::uint32_t>(position.vy) +
                               static_cast<std::uint32_t>(result.step.y));
    position.vz = WrapSigned16(static_cast<std::uint32_t>(position.vz) +
                               static_cast<std::uint32_t>(result.step.z));
  }
  if (result.overrun) {
    ReportTrackOverrun(bank, actor.animation_id);
  }
}

class LiveSkeletalAnimation final : public SkeletalAnimationHost {
 public:
  LiveSkeletalAnimation(VS::Actors::ActorRecord& actor, int mode)
      : actor_(actor), mode_(mode) {}

  int FramesPerStep() const override { return actor_.frames_per_step; }
  int Frame() const override { return actor_.pose.frame; }
  void SetFrame(int frame) override {
    actor_.pose.frame = WrapSigned16(static_cast<std::uint32_t>(frame));
  }
  int AnimationLength() const override {
    return static_cast<std::uint16_t>(actor_.animation_length);
  }
  void AdvanceShadow() override {
    ShadowBlend shadow = LoadLiveShadowBlend(actor_.shadow_blend);
    AdvanceShadowBlend(shadow);
    StoreLiveShadowBlend(shadow, actor_.shadow_blend);
  }
  void SetReachedEnd(bool reached) override {
    actor_.pose.reached_end = reached ? -1 : 0;
  }
  bool PlayQueuedAnimation() override {
    if (actor_.queued_animation == 0) {
      return false;
    }
    PlayLiveActorAnimationAtFrame(actor_.instance.slot, actor_.queued_animation,
                                  actor_.queued_blend_frames,
                                  actor_.queued_start_frame);
    actor_.queued_animation = 0;
    return true;
  }
  bool EventsDue() const override {
    return actor_.instance.is_frozen &&
           actor_.pose.next_event_frame == actor_.pose.frame;
  }
  void RunEvents() override {
    static_cast<void>(RunLiveAnimationEvents(actor_, actor_.pose, mode_));
  }
  bool HoldingLastFrame() const override {
    return actor_.pose.holding_last_frame != 0;
  }
  void HoldLastFrame() override { actor_.pose.holding_last_frame = -1; }
  bool WaitingForEvent() const override { return actor_.pose.event_wait != 0; }
  void ApplyPoseTracks(TrackFrames frames) override {
    ApplyLivePoseTracks(actor_, actor_.pose, frames);
  }

 private:
  VS::Actors::ActorRecord& actor_;
  int mode_;
};
}  // namespace

PoseKeys LoadLivePoseKeys(const VS::Actors::AnimationPose& pose) {
  PoseKeys keys;
  LoadKeys(pose.bone_keys, keys.rotations);
  LoadKeys(pose.scale_keys, keys.scales);
  return keys;
}

void StoreLivePoseKeys(const PoseKeys& keys, VS::Actors::AnimationPose& pose) {
  StoreKeys(keys.rotations, pose.bone_keys);
  StoreKeys(keys.scales, pose.scale_keys);
}

SkeletalPose LoadLiveSkeletalPose(const VS::Actors::AnimationPose& pose) {
  SkeletalPose typed;
  typed.keys = LoadLivePoseKeys(pose);
  LoadKeys(pose.rotation_deltas, typed.rotation_deltas);
  LoadKeys(pose.scale_deltas, typed.scale_deltas);
  return typed;
}

void StoreLiveSkeletalPose(const SkeletalPose& typed,
                           VS::Actors::AnimationPose& pose) {
  StoreLivePoseKeys(typed.keys, pose);
  StoreKeys(typed.rotation_deltas, pose.rotation_deltas);
  StoreKeys(typed.scale_deltas, pose.scale_deltas);
}

ShadowBlend LoadLiveShadowBlend(const ShadowBlendRecord& live) {
  return {.level_frames = live.level_frames,
          .radius_frames = live.radius_frames,
          .level = live.level,
          .level_delta = live.level_delta,
          .radius_expand_rate = live.radius_expand_rate,
          .radius_shrink_rate = live.radius_shrink_rate,
          .radius_expand_delta = live.radius_expand_delta,
          .radius_shrink_delta = live.radius_shrink_delta};
}

void StoreLiveShadowBlend(const ShadowBlend& shadow, ShadowBlendRecord& live) {
  live.level_frames = shadow.level_frames;
  live.radius_frames = shadow.radius_frames;
  live.level = shadow.level;
  live.level_delta = shadow.level_delta;
  live.radius_expand_rate = shadow.radius_expand_rate;
  live.radius_shrink_rate = shadow.radius_shrink_rate;
  live.radius_expand_delta = shadow.radius_expand_delta;
  live.radius_shrink_delta = shadow.radius_shrink_delta;
}

void AdvanceLiveSkeletalAnimation(VS::Actors::ActorRecord& actor, int mode) {
  LiveSkeletalAnimation host(actor, mode);
  AdvanceSkeletalAnimation(host);
}

void BlendLiveActorPose(VS::Actors::AnimationPose& destination,
                        VS::Actors::AnimationPose& source, int bones, int frame,
                        int frames, VS::Actors::ActorRecord* actor) {
  PoseKeys keys = LoadLivePoseKeys(destination);
  const PoseKeys from = LoadLivePoseKeys(source);
  switch (BlendActorPose(keys, from, bones, frame, frames)) {
    case PoseBlend::kCopySource:
      if (actor != nullptr) {
        CopyLiveActorPose(*actor, destination, source);
      } else {
        destination = source;
      }
      return;
    case PoseBlend::kHalfway:
      keys = LoadLivePoseKeys(destination);
      BlendActorPoseHalfway(keys, from, bones);
      StoreLivePoseKeys(keys, destination);
      return;
    case PoseBlend::kWeighted:
      StoreLivePoseKeys(keys, destination);
      return;
    case PoseBlend::kSkipped:
      VS::Core::Errorf(kChannel,
                       "Pose blend at frame %d of zero frames skipped (#261)",
                       frame);
      return;
  }
}
}  // namespace VS::Actors
