// Hand-maintained (tools/port/owned.csv).
// Skeletal SEQ playback over typed poses and native SEQ tracks
// (BATTLE.PRG 44F14.c and 48C7C.s).
#include "Actors/SequencePlayback.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>

#include "Content/SeqFile.hpp"
#include "Core/Math/ScalarMath.hpp"

namespace VS::Actors {
namespace {
using VS::Core::Math::WrapSigned16;

constexpr int kOne = 4096;
constexpr int kFixedFractionBits = 12;
constexpr std::uint16_t kRotationMask = 0x1FFF;
constexpr std::uint16_t kShadowLevelMask = 0xFFF;

std::int16_t AddWrapped(std::int16_t value, std::int16_t delta) {
  return WrapSigned16(static_cast<std::uint32_t>(value) +
                      static_cast<std::uint32_t>(delta));
}

std::int16_t MaskRotation(std::int16_t value) {
  return static_cast<std::int16_t>(static_cast<std::uint16_t>(value) &
                                   kRotationMask);
}

void ApplyDelta(PoseVector& value, const PoseVector& delta, TrackKind kind) {
  value.x = AddWrapped(value.x, delta.x);
  value.y = AddWrapped(value.y, delta.y);
  value.z = AddWrapped(value.z, delta.z);
  if (kind == TrackKind::kRotation) {
    value.x = MaskRotation(value.x);
    value.y = MaskRotation(value.y);
    value.z = MaskRotation(value.z);
  }
}

std::int16_t BlendComponent(std::int16_t from, std::int16_t to, int weight,
                            TrackKind kind) {
  int delta = static_cast<int>(to) - from;
  if (kind == TrackKind::kRotation) {
    if (delta >= kOne) {
      delta -= kOne * 2;
    } else if (delta < -kOne) {
      delta += kOne * 2;
    }
  }
  // GPF loads a signed 16-bit IR component, then shifts its product
  // arithmetically by 12.
  return static_cast<std::int16_t>(
      from + ((static_cast<int>(static_cast<std::int16_t>(delta)) * weight) >>
              kFixedFractionBits));
}

void BlendVector(PoseVector& destination, const PoseVector& source, int weight,
                 TrackKind kind) {
  destination.x = BlendComponent(destination.x, source.x, weight, kind);
  destination.y = BlendComponent(destination.y, source.y, weight, kind);
  destination.z = BlendComponent(destination.z, source.z, weight, kind);
}

std::uint16_t AddRate(std::uint16_t rate, int step) {
  return static_cast<std::uint16_t>(rate + step);
}

std::int16_t SubtractStep(std::int16_t remaining, int step) {
  return WrapSigned16(static_cast<std::uint32_t>(remaining) -
                      static_cast<std::uint32_t>(step));
}
}  // namespace

std::size_t PoseBoneCount(int bones) {
  return static_cast<std::size_t>(
      std::clamp(bones, 0, static_cast<int>(kMaxPoseBones)));
}

// decomp: BATTLE.PRG func_800AFDE8 (src/BATTLE/BATTLE.PRG/44F14.c:1373)
// The original delta was value + 84 SVECTORs; callers now pass the matching
// pose key explicitly. The track is a native command list read by index, not
// packed bank bytes (#205).
TrackDecode AdvanceNativeAnimationTrack(const Content::SeqTrack& track,
                                        TrackFrames frames, PoseVector& value,
                                        PoseVector& delta,
                                        NativeTrackCursor& cursor,
                                        TrackKind kind) {
  if (frames.first < 0 || cursor.command > track.commands.size()) {
    return TrackDecode::kOverrun;
  }
  NativeTrackCursor next = cursor;
  for (std::int64_t frame = frames.first; frame <= frames.last; ++frame) {
    while (next.next_frame < static_cast<std::uint64_t>(frame)) {
      if (next.command == track.commands.size()) {
        return track.terminated ? TrackDecode::kEnded : TrackDecode::kOverrun;
      }
      const Content::SeqCommand& command = track.commands[next.command];
      if (command.frames == 0) {
        return TrackDecode::kOverrun;
      }
      if (command.axes[0]) delta.x = *command.axes[0];
      if (command.axes[1]) delta.y = *command.axes[1];
      if (command.axes[2]) delta.z = *command.axes[2];
      next.next_frame += command.frames;
      ++next.command;
    }
    ApplyDelta(value, delta, kind);
  }
  cursor = next;
  return TrackDecode::kComplete;
}

// decomp: BATTLE.PRG func_800AF960 (src/BATTLE/BATTLE.PRG/44F14.c:1150)
// The unused original; func_800AFA28 inlines the same shadow blend step.
void AdvanceShadowBlend(ShadowBlend& shadow) {
  if (shadow.level_frames != 0) {
    const int delta = shadow.level_delta / shadow.level_frames;
    shadow.level_delta = SubtractStep(shadow.level_delta, delta);
    shadow.level = AddRate(shadow.level, delta);
    --shadow.level_frames;
  }
  shadow.level &= kShadowLevelMask;
  if (shadow.radius_frames != 0) {
    const int expand = shadow.radius_expand_delta / shadow.radius_frames;
    shadow.radius_expand_delta =
        SubtractStep(shadow.radius_expand_delta, expand);
    shadow.radius_expand_rate = AddRate(shadow.radius_expand_rate, expand);
    const int shrink = shadow.radius_shrink_delta / shadow.radius_frames;
    shadow.radius_shrink_delta =
        SubtractStep(shadow.radius_shrink_delta, shrink);
    shadow.radius_shrink_rate = AddRate(shadow.radius_shrink_rate, shrink);
    --shadow.radius_frames;
  }
}

// decomp: BATTLE.PRG func_800AFA28 (src/BATTLE/BATTLE.PRG/44F14.c:1252)
// Native frame ranges are local; no pointer-bearing context is placed at the
// PS1 scratchpad's end.
void AdvanceSkeletalAnimation(SkeletalAnimationHost& host) {
  host.SetReachedEnd(false);
  int first_frame = host.Frame();
  for (int step = 0; step < host.FramesPerStep(); ++step) {
    host.AdvanceShadow();
    if (host.Frame() >= host.AnimationLength()) {
      host.SetReachedEnd(true);
      if (host.PlayQueuedAnimation()) {
        return;
      }
    }
    if (host.EventsDue()) {
      host.RunEvents();
    }
    if (host.Frame() >= host.AnimationLength()) {
      host.SetFrame(host.Frame() - 1);
      host.HoldLastFrame();
    }
    host.SetFrame(host.Frame() + 1);
  }
  if (host.Frame() == 1 || host.HoldingLastFrame() || host.WaitingForEvent()) {
    return;
  }
  const int last_frame = host.Frame() - 1;
  if (last_frame < first_frame || first_frame == 0) {
    first_frame = 1;
  }
  host.ApplyPoseTracks({.first = first_frame, .last = last_frame});
}

// decomp: BATTLE.PRG func_800B147C (src/BATTLE/BATTLE.PRG/48C7C.s:6).
// Full copies use the native pose extent, not the assembly's fixed byte count.
// A zero-length blend no longer divides by zero (#261).
PoseBlend BlendActorPose(PoseKeys& destination, const PoseKeys& source,
                         int bones, int frame, int frames) {
  if (frame == frames) {
    return PoseBlend::kCopySource;
  }
  if (frame == (frames >> 1)) {
    return PoseBlend::kHalfway;
  }
  if (frames == 0) {
    return PoseBlend::kSkipped;
  }
  const int weight = (frame * kOne) / frames;
  BlendVector(destination.rotations[kRootPoseKey],
              source.rotations[kRootPoseKey], weight, TrackKind::kLinear);
  const std::size_t count = PoseBoneCount(bones);
  for (std::size_t bone = 0; bone < count; ++bone) {
    BlendVector(destination.rotations[bone], source.rotations[bone], weight,
                TrackKind::kRotation);
    BlendVector(destination.scales[bone], source.scales[bone], weight,
                TrackKind::kLinear);
  }
  return PoseBlend::kWeighted;
}
}  // namespace VS::Actors
