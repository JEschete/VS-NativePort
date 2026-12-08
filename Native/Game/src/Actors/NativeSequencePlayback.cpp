#include "Actors/NativeSequencePlayback.hpp"

#include <cstddef>
#include <expected>
#include <format>
#include <string>
#include <variant>

#include "Actors/AnimationPose.hpp"
#include "Content/SeqFile.hpp"

namespace VS::Actors {
namespace {
using Content::SeqBank;
using Content::SeqClip;
using Content::SeqEntry;
using Content::SeqOwn;
using Content::SeqRef;
using Content::SeqStart;
using Content::SeqTrack;

const SeqTrack* TrackAt(const SeqBank& bank, std::size_t index) {
  return index < bank.motion.size() ? std::get_if<SeqTrack>(&bank.motion[index])
                                    : nullptr;
}

bool FitsPose(const SeqClip& clip, std::size_t bones) {
  return bones <= kMaxPoseBones && clip.rotations.size() == bones &&
         (!clip.scales || clip.scales->size() == bones);
}

bool StartCursor(const SeqBank& bank, const SeqRef& ref,
                 NativeTrackCursor& cursor) {
  if (const auto* own = std::get_if<SeqOwn>(&ref)) {
    return TrackAt(bank, own->element) != nullptr;
  }
  if (const auto* entry = std::get_if<SeqEntry>(&ref)) {
    const SeqTrack* track = TrackAt(bank, entry->element);
    if (track == nullptr || entry->command > track->commands.size() ||
        (entry->command == track->commands.size() && !track->terminated)) {
      return false;
    }
    cursor.command = entry->command;
  }
  return true;
}

bool InitialKey(const SeqBank& bank, const SeqRef& ref, bool scale,
                PoseVector& value, PoseVector& delta) {
  const auto* own = std::get_if<SeqOwn>(&ref);
  const SeqTrack* track =
      own == nullptr ? nullptr : TrackAt(bank, own->element);
  if (track == nullptr || (scale ? track->start != SeqStart::kRawScale &&
                                       track->start != SeqStart::kPackedScale
                                 : track->start != SeqStart::kVector)) {
    return false;
  }
  value = {track->initial[0], track->initial[1], track->initial[2], 0};
  delta.word = 0;
  return true;
}

bool StartScale(const SeqBank& bank, const SeqClip& clip, const SeqClip& base,
                std::size_t bone, SkeletalPose& pose,
                NativePoseTracks& cursors) {
  if ((base.flags & Content::kSeqHasInitialScales) != 0) {
    if (!base.scales ||
        !InitialKey(bank, (*base.scales)[bone], true, pose.keys.scales[bone],
                    pose.scale_deltas[bone])) {
      return false;
    }
  } else {
    pose.keys.scales[bone] = {kUnitBoneScale, kUnitBoneScale, kUnitBoneScale,
                              0};
    pose.scale_deltas[bone].word = 0;
  }
  return (clip.flags & Content::kSeqHasScaleTracks) == 0 ||
         (clip.scales &&
          StartCursor(bank, (*clip.scales)[bone], cursors.scales[bone]));
}

bool StartKeys(const SeqBank& bank, const SeqClip& clip, const SeqClip& base,
               std::size_t bones, SkeletalPose& pose,
               NativePoseTracks& cursors) {
  pose.keys.scales[kRootPoseKey] = {};
  pose.scale_deltas[kRootPoseKey].word = 0;
  if (clip.travel && !InitialKey(bank, SeqOwn{*clip.travel}, false,
                                 pose.keys.scales[kRootPoseKey],
                                 pose.scale_deltas[kRootPoseKey])) {
    return false;
  }
  if (!InitialKey(bank, base.root, false, pose.keys.rotations[kRootPoseKey],
                  pose.rotation_deltas[kRootPoseKey]) ||
      !StartCursor(bank, clip.root, cursors.rotations[kRootPoseKey])) {
    return false;
  }
  for (std::size_t bone = 0; bone < bones; ++bone) {
    if (!InitialKey(bank, base.rotations[bone], false,
                    pose.keys.rotations[bone], pose.rotation_deltas[bone]) ||
        !StartCursor(bank, clip.rotations[bone], cursors.rotations[bone]) ||
        !StartScale(bank, clip, base, bone, pose, cursors)) {
      return false;
    }
  }
  return true;
}

TrackDecode StepTrack(const SeqBank& bank, const SeqRef& ref,
                      TrackFrames frames, PoseVector& value, PoseVector& delta,
                      NativeTrackCursor& cursor, TrackKind kind) {
  const SeqTrack* track = nullptr;
  if (const auto* own = std::get_if<SeqOwn>(&ref)) {
    track = TrackAt(bank, own->element);
  } else if (const auto* entry = std::get_if<SeqEntry>(&ref)) {
    track = TrackAt(bank, entry->element);
  } else {
    return AdvanceNativeAnimationTrack({}, frames, value, delta, cursor, kind);
  }
  return track == nullptr ? TrackDecode::kOverrun
                          : AdvanceNativeAnimationTrack(*track, frames, value,
                                                        delta, cursor, kind);
}
}  // namespace

std::expected<NativePoseTracks, std::string> StartNativePoseTracks(
    const Content::SeqBank& bank, std::size_t index, std::size_t bones,
    SkeletalPose& pose) {
  if (index >= bank.clips.size()) {
    return std::unexpected(std::format("native clip {} does not exist", index));
  }
  const SeqClip& clip = bank.clips[index];
  const std::size_t base_index = clip.base ? *clip.base : index;
  if (base_index >= bank.clips.size()) {
    return std::unexpected(
        std::format("native clip {} has no base {}", index, base_index));
  }
  const SeqClip& base = bank.clips[base_index];
  if (base.base || !FitsPose(clip, bones) || !FitsPose(base, bones)) {
    return std::unexpected(std::format(
        "native clip {} has incompatible base or bone counts", index));
  }
  SkeletalPose next = pose;
  NativePoseTracks cursors;
  if (!StartKeys(bank, clip, base, bones, next, cursors)) {
    return std::unexpected(
        std::format("native clip {} has an invalid initial track", index));
  }
  pose = next;
  return cursors;
}

PoseTrackResult ApplyNativePoseTracks(const Content::SeqBank& bank,
                                      std::size_t index, std::size_t bones,
                                      TrackFrames frames, SkeletalPose& pose,
                                      NativePoseTracks& cursors) {
  PoseTrackResult result;
  if (index >= bank.clips.size() || !FitsPose(bank.clips[index], bones)) {
    result.overrun = true;
    return result;
  }
  const SeqClip& clip = bank.clips[index];
  auto step = [&](const SeqRef& ref, PoseVector& value, PoseVector& delta,
                  NativeTrackCursor& cursor, TrackKind kind) {
    if (StepTrack(bank, ref, frames, value, delta, cursor, kind) ==
        TrackDecode::kOverrun) {
      result.overrun = true;
    }
  };
  if (clip.travel) {
    PoseVector& root = pose.keys.scales[kRootPoseKey];
    step(SeqOwn{*clip.travel}, root, pose.scale_deltas[kRootPoseKey],
         cursors.scales[kRootPoseKey], TrackKind::kLinear);
    result.moved = true;
    result.step = {root.x / kRootTranslationDivisor,
                   root.y / kRootTranslationDivisor,
                   root.z / kRootTranslationDivisor};
  }
  step(clip.root, pose.keys.rotations[kRootPoseKey],
       pose.rotation_deltas[kRootPoseKey], cursors.rotations[kRootPoseKey],
       TrackKind::kLinear);
  for (std::size_t bone = 0; bone < bones; ++bone) {
    step(clip.rotations[bone], pose.keys.rotations[bone],
         pose.rotation_deltas[bone], cursors.rotations[bone],
         TrackKind::kRotation);
    if ((clip.flags & Content::kSeqHasScaleTracks) != 0) {
      if (!clip.scales) {
        result.overrun = true;
        continue;
      }
      step((*clip.scales)[bone], pose.keys.scales[bone],
           pose.scale_deltas[bone], cursors.scales[bone], TrackKind::kLinear);
    }
  }
  return result;
}
}  // namespace VS::Actors
