#pragma once

#include <array>
#include <cstddef>
#include <expected>
#include <string>

#include "Actors/SequencePlayback.hpp"

namespace VS::Content {
struct SeqBank;
}

namespace VS::Actors {

struct NativePoseTracks {
  std::array<NativeTrackCursor, kPoseKeyCount> rotations{};
  std::array<NativeTrackCursor, kPoseKeyCount> scales{};
};

// The caller retains the validated immutable bank and one cursor set per pose.
// Initial keys use the base clip, but travel and command cursors use the
// playing clip. Failure leaves the pose unchanged.
[[nodiscard]] std::expected<NativePoseTracks, std::string>
StartNativePoseTracks(const Content::SeqBank& bank, std::size_t clip,
                      std::size_t bones, SkeletalPose& pose);

[[nodiscard]] PoseTrackResult ApplyNativePoseTracks(
    const Content::SeqBank& bank, std::size_t clip, std::size_t bones,
    TrackFrames frames, SkeletalPose& pose, NativePoseTracks& cursors);

}  // namespace VS::Actors
