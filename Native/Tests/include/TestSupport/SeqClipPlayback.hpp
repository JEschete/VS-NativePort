#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Actors/NativeAnimationLive.hpp"
#include "Actors/NativeSequencePlayback.hpp"
#include "Actors/SequencePlayback.hpp"
#include "Content/SeqFile.hpp"
#include "TestSupport/ModelFixtures.hpp"

// What a native pose plays of one clip. The shared animation set and SEQ bank
// cold reads compare it before and after an edit
// (AnimationSetColdReadTests.cpp, SeqColdReadTests.cpp).
namespace VS::test_support {

// Its keys at the start and after each frame, and the event script
// production gives it.
struct PlayedClip {
  std::vector<int> keys;
  std::optional<Content::SeqEvents> events;
  bool operator==(const PlayedClip&) const = default;
};

inline void AppendPoseKeys(const Actors::SkeletalPose& pose,
                           std::vector<int>& keys) {
  for (const auto* array : {&pose.keys.rotations, &pose.keys.scales}) {
    for (const Actors::PoseVector& key : *array) {
      keys.insert(keys.end(), {key.x, key.y, key.z});
    }
  }
}

// Plays every frame of `clip` with StartNativePoseTracks and
// ApplyNativePoseTracks; no track may overrun.
[[nodiscard]] inline PlayedClip PlayClip(
    const std::shared_ptr<const Content::SeqBank>& bank, std::size_t clip,
    std::size_t bones) {
  REQUIRE(bank != nullptr);
  REQUIRE(clip < bank->clips.size());
  PlayedClip played;
  Actors::SkeletalPose pose;
  auto cursors = Actors::StartNativePoseTracks(*bank, clip, bones, pose);
  INFO(ErrorOf(cursors));
  REQUIRE(cursors.has_value());
  if (!cursors) return played;
  AppendPoseKeys(pose, played.keys);
  for (int frame = 1; frame < bank->clips[clip].length; ++frame) {
    const auto result = Actors::ApplyNativePoseTracks(
        *bank, clip, bones, {.first = frame, .last = frame}, pose, *cursors);
    CHECK_FALSE(result.overrun);
    AppendPoseKeys(pose, played.keys);
  }
  const Actors::NativePosePlayback playback{
      .bank = bank, .clip = clip, .tracks = {}, .events = std::nullopt};
  if (const auto events = Actors::NativePoseEvents(playback)) {
    played.events = *events->events;
  }
  return played;
}

}  // namespace VS::test_support
