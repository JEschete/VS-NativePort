#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorRecord.hpp"
#include "Actors/Animation.hpp"
#include "Actors/AnimationPose.hpp"
#include "Actors/NativeSequencePlayback.hpp"
#include "Actors/SequencePlayback.hpp"
#include "Actors/SequencePlaybackLive.hpp"
#include "Content/SeqFile.hpp"

namespace {

using VS::Actors::AnimationClip;
using VS::Actors::ApplyPoseTracks;
using VS::Actors::BlendActorPose;
using VS::Actors::DecodeAnimationTrack;
using VS::Actors::kMaxPoseBones;
using VS::Actors::kRootPoseKey;
using VS::Actors::PoseBlend;
using VS::Actors::PoseKeys;
using VS::Actors::PoseVector;
using VS::Actors::SkeletalPose;
using VS::Actors::TrackDecode;
using VS::Actors::TrackKind;

bool Same(const PoseVector& left, const PoseVector& right) {
  return left.x == right.x && left.y == right.y && left.z == right.z &&
         left.word == right.word;
}

// A clip header of little-endian words.
std::vector<std::uint8_t> Header(const std::vector<std::uint16_t>& words) {
  std::vector<std::uint8_t> bytes;
  for (const std::uint16_t word : words) {
    bytes.push_back(static_cast<std::uint8_t>(word & 0xFF));
    bytes.push_back(static_cast<std::uint8_t>(word >> 8));
  }
  return bytes;
}

}  // namespace

namespace {
const PoseVector kStartValue{5, 6, 7, 0};
const PoseVector kStartDelta{1, 1, 1, 0};

TrackDecode DecodeFirstFrame(std::span<const std::uint8_t> track,
                             PoseVector& value, PoseVector& delta) {
  return DecodeAnimationTrack(track, {.first = 1, .last = 1}, value, delta,
                              TrackKind::kLinear);
}
}  // namespace

TEST_CASE("SEQ commands cut short by the bank end are not applied",
          "[actors][sequence][bounds]") {
  const std::uint8_t track[] = {0xE0, 1};
  PoseVector value = kStartValue;
  PoseVector delta = kStartDelta;
  CHECK(DecodeFirstFrame(track, value, delta) == TrackDecode::kOverrun);
  CHECK(Same(value, kStartValue));
  CHECK(Same(delta, kStartDelta));
}

TEST_CASE("SEQ packed commands cut short by the bank end are not applied",
          "[actors][sequence][bounds]") {
  const std::uint8_t track[] = {0x07, 0x00, 0x0C, 0x00};
  PoseVector value = kStartValue;
  PoseVector delta = kStartDelta;
  CHECK(DecodeFirstFrame(track, value, delta) == TrackDecode::kOverrun);
  CHECK(Same(delta, kStartDelta));
}

TEST_CASE("SEQ track cursors past the bank end are not followed",
          "[actors][sequence][bounds]") {
  const std::uint8_t track[] = {0xE0, 1, 1, 1};
  PoseVector value{0, 0, 0, 200};
  PoseVector delta = kStartDelta;
  CHECK(DecodeFirstFrame(track, value, delta) == TrackDecode::kOverrun);
  CHECK(value.word == 200);
}

TEST_CASE("SEQ track terminators leave the cursors unchanged",
          "[actors][sequence]") {
  const std::uint8_t track[] = {0};
  PoseVector value = kStartValue;
  PoseVector delta = kStartDelta;
  CHECK(DecodeFirstFrame(track, value, delta) == TrackDecode::kEnded);
  CHECK(Same(value, kStartValue));
  CHECK(Same(delta, kStartDelta));
}

TEST_CASE("SEQ clips report header words and tracks outside their bank",
          "[actors][sequence][bounds]") {
  const std::uint8_t motion[] = {0xE0, 1, 2, 3};
  SkeletalPose pose;
  SECTION("a header too short for its track words") {
    const auto header = Header({0, 0, 0});
    const auto result = ApplyPoseTracks({.header = header, .motion = motion}, 1,
                                        {.first = 1, .last = 1}, pose);
    CHECK(result.overrun);
    CHECK_FALSE(result.moved);
  }
  SECTION("one track outside the motion data") {
    const auto header = Header({0, 0, 0, 0, 0, 90});
    const auto result = ApplyPoseTracks({.header = header, .motion = motion}, 1,
                                        {.first = 1, .last = 1}, pose);
    CHECK(result.overrun);
    CHECK(pose.keys.rotations[kRootPoseKey].x == 1);
    CHECK(pose.keys.rotations[kRootPoseKey].z == 3);
    CHECK(pose.keys.rotations[0].x == 0);
  }
}

TEST_CASE("SEQ root translation moves the actor by a quarter of its key",
          "[actors][sequence]") {
  const std::uint8_t motion[] = {0, 0xE0, 8, 12, 0xFC, 0};
  const auto header = Header({0, 0, 0, 0, 1});
  SkeletalPose pose;
  const auto result = ApplyPoseTracks({.header = header, .motion = motion}, 0,
                                      {.first = 1, .last = 1}, pose);
  CHECK_FALSE(result.overrun);
  CHECK(result.moved);
  CHECK(result.step.x == 2);
  CHECK(result.step.y == 3);
  CHECK(result.step.z == -1);
}

TEST_CASE("SEQ playback clamps header bone counts to the pose arrays",
          "[actors][sequence][bounds]") {
  constexpr int kHeaderBones = 200;
  std::vector<std::uint16_t> words(5 + kHeaderBones * 2, 0);
  const std::uint8_t motion[] = {0xE0, 1, 1, 1, 0};
  auto header = Header(words);
  header[3] = 2;
  SkeletalPose pose;
  const auto result =
      ApplyPoseTracks({.header = header, .motion = motion}, kHeaderBones,
                      {.first = 1, .last = 1}, pose);
  CHECK_FALSE(result.overrun);
  CHECK(pose.keys.rotations[kMaxPoseBones - 1].x == 1);
  CHECK(pose.keys.scales[kMaxPoseBones - 1].y == 1);
  CHECK(VS::Actors::PoseBoneCount(kHeaderBones) == kMaxPoseBones);
  CHECK(VS::Actors::PoseBoneCount(-3) == 0);
}

TEST_CASE("Pose blends never divide by a zero frame count",
          "[actors][sequence][bounds]") {
  PoseKeys destination;
  PoseKeys source;
  destination.rotations[0].x = 10;
  source.rotations[0].x = 50;
  CHECK(BlendActorPose(destination, source, 1, 0, 0) == PoseBlend::kCopySource);
  CHECK(BlendActorPose(destination, source, 1, 3, 0) == PoseBlend::kSkipped);
  CHECK(destination.rotations[0].x == 10);
  CHECK(BlendActorPose(destination, source, 1, 2, 4) == PoseBlend::kHalfway);
  CHECK(BlendActorPose(destination, source, 255, 1, 4) == PoseBlend::kWeighted);
  CHECK(destination.rotations[0].x == 20);
}

TEST_CASE("Shadow blends step their remaining deltas once per frame",
          "[actors][sequence]") {
  VS::Actors::ShadowBlend shadow{.level_frames = 2,
                                 .radius_frames = 1,
                                 .level = 0xFFE,
                                 .level_delta = 100,
                                 .radius_expand_rate = 10,
                                 .radius_shrink_rate = 20,
                                 .radius_expand_delta = 7,
                                 .radius_shrink_delta = -4};
  VS::Actors::AdvanceShadowBlend(shadow);
  CHECK(shadow.level_frames == 1);
  CHECK(shadow.level_delta == 50);
  CHECK(shadow.level == ((0xFFE + 50) & 0xFFF));
  CHECK(shadow.radius_frames == 0);
  CHECK(shadow.radius_expand_rate == 17);
  CHECK(shadow.radius_shrink_rate == 16);
  CHECK(shadow.radius_expand_delta == 0);
  CHECK(shadow.radius_shrink_delta == 0);
}

namespace {
// Memory a registry test registers banks in, forgotten when the test ends.
struct RegistryMemory {
  std::array<std::uint32_t, 64> words{};
  std::uint8_t* bytes = reinterpret_cast<std::uint8_t*>(words.data());

  RegistryMemory() = default;
  RegistryMemory(const RegistryMemory&) = delete;
  RegistryMemory& operator=(const RegistryMemory&) = delete;
  ~RegistryMemory() { VS::Actors::ForgetSequenceBanks(bytes, sizeof words); }
};
}  // namespace

TEST_CASE("Registered SEQ banks report their extent",
          "[actors][sequence][bounds]") {
  RegistryMemory memory;
  VS::Actors::RegisterSequenceBank(memory.bytes, 128);
  CHECK(VS::Actors::SequenceBankBytes(memory.bytes).size() == 128);
  CHECK(VS::Actors::SequenceBankBytes(memory.bytes + 4).empty());
  VS::Actors::ForgetSequenceBanks(memory.bytes, 4);
  CHECK(VS::Actors::SequenceBankBytes(memory.bytes).empty());
}

TEST_CASE("An overlapping SEQ bank registration replaces the older bank",
          "[actors][sequence][bounds]") {
  RegistryMemory memory;
  VS::Actors::RegisterSequenceBank(memory.bytes, 128);
  VS::Actors::RegisterSequenceBank(memory.bytes + 64, 64);
  CHECK(VS::Actors::SequenceBankBytes(memory.bytes).empty());
  CHECK(VS::Actors::SequenceBankBytes(memory.bytes + 64).size() == 64);
}

TEST_CASE("SEQ bank copies keep the source extent within their capacity",
          "[actors][sequence][bounds]") {
  RegistryMemory memory;
  std::uint8_t* copy = memory.bytes + 220;
  VS::Actors::RegisterSequenceBank(memory.bytes, 200);
  VS::Actors::RegisterSequenceBankCopy(copy, memory.bytes, 16);
  CHECK(VS::Actors::SequenceBankBytes(copy).size() == 16);
  VS::Actors::ForgetSequenceBanks(memory.bytes, 200);
  CHECK(VS::Actors::SequenceBankBytes(copy).size() == 16);
  VS::Actors::ForgetSequenceBanks(copy, 16);
  VS::Actors::RegisterSequenceBankCopy(copy, memory.bytes, 16);
  CHECK(VS::Actors::SequenceBankBytes(copy).empty());
}

TEST_CASE("Embedded SEQ files carry their bank extent at file+4",
          "[actors][sequence][bounds]") {
  RegistryMemory memory;
  memory.words[1] = 96;
  VS::Actors::RegisterEmbeddedSequenceBank(memory.bytes);
  CHECK(VS::Actors::SequenceBankBytes(memory.bytes + 8).size() == 96);
}

namespace {

// One actor playing animation 0 from a 256-byte bank whose root rotation and
// bone 0 tracks start at motion bytes 4 and 8.
struct LivePlayback {
  std::array<std::uint32_t, 64> file{};
  VS::Actors::ActorRecord actor{};
  char saved_resolved = VS::Actors::lastResolvedSequenceIndex;

  LivePlayback() {
    auto* bank = Bank();
    bank->animation_data = 64;
    bank->animation_map = 48;
    bank->headers[3] = 4;
    bank->headers[5] = 8;
    const std::uint8_t tracks[] = {0xE0, 1, 2, 3, 0xE0, 1, 1, 1};
    std::memcpy(reinterpret_cast<std::uint8_t*>(file.data()) + 68, tracks,
                sizeof tracks);
    actor.owned_sequence = bank;
    actor.instance.bone_count = 1;
    actor.frames_per_step = 1;
    actor.animation_length = 10;
    actor.pose.frame = 1;
  }
  LivePlayback(const LivePlayback&) = delete;
  LivePlayback& operator=(const LivePlayback&) = delete;

  ~LivePlayback() {
    VS::Actors::ForgetSequenceBanks(file.data(), sizeof file);
    VS::Actors::lastResolvedSequenceIndex = saved_resolved;
  }

  VS::Actors::SeqAnimationBank* Bank() {
    return reinterpret_cast<VS::Actors::SeqAnimationBank*>(file.data());
  }
};

}  // namespace

TEST_CASE("Live playback decodes registered banks",
          "[actors][sequence][bounds]") {
  LivePlayback playback;
  VS::Actors::RegisterSequenceBank(playback.Bank(), sizeof playback.file);
  VS::Actors::AdvanceLiveSkeletalAnimation(playback.actor, 0);
  CHECK(playback.actor.pose.frame == 2);
  CHECK(playback.actor.pose.bone_keys[kRootPoseKey].vx == 1);
  CHECK(playback.actor.pose.bone_keys[kRootPoseKey].vz == 3);
  CHECK(playback.actor.pose.bone_keys[0].vy == 1);
}

TEST_CASE("Live playback skips banks it cannot bound",
          "[actors][sequence][bounds]") {
  LivePlayback playback;
  SECTION("an unregistered bank") {}
  SECTION("a bank too short for its motion data") {
    VS::Actors::RegisterSequenceBank(playback.Bank(), 60);
  }
  SECTION("a bank that ends inside its tracks") {
    VS::Actors::RegisterSequenceBank(playback.Bank(), 70);
  }
  VS::Actors::AdvanceLiveSkeletalAnimation(playback.actor, 0);
  CHECK(playback.actor.pose.frame == 2);
  CHECK(playback.actor.pose.bone_keys[kRootPoseKey].vx == 0);
  CHECK(playback.actor.pose.bone_keys[0].vy == 0);
}

TEST_CASE("Live pose blends clamp bones and skip zero-length blends",
          "[actors][sequence][bounds]") {
  VS::Actors::AnimationPose destination{};
  VS::Actors::AnimationPose source{};
  destination.bone_keys[0].vx = 10;
  source.bone_keys[0].vx = 50;
  VS::Actors::BlendLiveActorPose(destination, source, 1, 5, 0);
  CHECK(destination.bone_keys[0].vx == 10);
  VS::Actors::BlendLiveActorPose(destination, source, 255, 1, 4);
  CHECK(destination.bone_keys[0].vx == 20);
  VS::Actors::BlendLiveActorPose(destination, source, 255, 4, 4);
  CHECK(std::memcmp(destination.bone_keys, source.bone_keys,
                    sizeof source.bone_keys) == 0);
  CHECK(std::memcmp(destination.scale_keys, source.scale_keys,
                    sizeof source.scale_keys) == 0);
}

namespace {
void CheckNativeTrackParity(TrackKind kind, bool one_frame) {
  const std::uint8_t bytes[] = {0xE2, 1, 254, 3, 0x82, 4, 0x10, 0xFF, 0xF4, 0};
  const VS::Content::SeqTrack track{
      .commands = {{.frames = 3, .axes = {1, -2, 3}},
                   {.frames = 3, .axes = {4, std::nullopt, std::nullopt}},
                   {.frames = 1, .axes = {-2, std::nullopt, std::nullopt}}}};
  PoseVector packed_value{32766, -32767, 8191, 0};
  PoseVector packed_delta{};
  PoseVector native_value = packed_value;
  PoseVector native_delta{};
  VS::Actors::NativeTrackCursor cursor;
  const int step = one_frame ? 1 : 7;
  for (int first = 1; first <= 7; first += step) {
    const VS::Actors::TrackFrames frames{first, first + step - 1};
    CHECK(
        VS::Actors::AdvanceNativeAnimationTrack(track, frames, native_value,
                                                native_delta, cursor, kind) ==
        DecodeAnimationTrack(bytes, frames, packed_value, packed_delta, kind));
    CHECK(native_value.x == packed_value.x);
    CHECK(native_value.y == packed_value.y);
    CHECK(native_value.z == packed_value.z);
  }
  CHECK(cursor.command == 3);
  CHECK(cursor.next_frame == 7);
}
}  // namespace

TEST_CASE("Native track commands preserve packed playback arithmetic",
          "[actors][sequence][native-sequence]") {
  CheckNativeTrackParity(GENERATE(TrackKind::kLinear, TrackKind::kRotation),
                         GENERATE(false, true));
}

TEST_CASE("Native playback does not narrow command or frame cursors",
          "[actors][sequence][native-sequence]") {
  VS::Content::SeqTrack track;
  track.commands.resize(65537);
  track.commands.back() = {.frames = 65535, .axes = {2, -3, 4}};
  VS::Actors::NativeTrackCursor cursor{.command = 65536, .next_frame = 65536};
  PoseVector value{.word = 123};
  PoseVector delta{.word = 456};
  CHECK(VS::Actors::AdvanceNativeAnimationTrack(
            track, {.first = 65537, .last = 65538}, value, delta, cursor,
            TrackKind::kLinear) == TrackDecode::kComplete);
  CHECK(cursor.command == 65537);
  CHECK(cursor.next_frame == 131071);
  CHECK(Same(value, {4, -6, 8, 123}));
  CHECK(Same(delta, {2, -3, 4, 456}));
}

TEST_CASE("Native track endings retain cursors after partial application",
          "[actors][sequence][native-sequence]") {
  const bool terminated = GENERATE(false, true);
  const VS::Content::SeqTrack track{
      .commands = {{.frames = 1, .axes = {1, 2, 3}}}, .terminated = terminated};
  VS::Actors::NativeTrackCursor cursor;
  PoseVector value{};
  PoseVector delta{};
  CHECK(VS::Actors::AdvanceNativeAnimationTrack(track, {.first = 1, .last = 2},
                                                value, delta, cursor,
                                                TrackKind::kLinear) ==
        (terminated ? TrackDecode::kEnded : TrackDecode::kOverrun));
  CHECK(Same(value, {1, 2, 3, 0}));
  CHECK(Same(delta, {1, 2, 3, 0}));
  CHECK(cursor.command == 0);
  CHECK(cursor.next_frame == 0);
}

TEST_CASE("Native track refusals leave unapplied commands and values intact",
          "[actors][sequence][native-sequence][bounds]") {
  VS::Content::SeqTrack track{.commands = {{.frames = 1, .axes = {1, 2, 3}}}};
  VS::Actors::NativeTrackCursor cursor;
  VS::Actors::TrackFrames frames{1, 1};
  SECTION("a command index outside the track") { cursor.command = 2; }
  SECTION("a command with no duration") { track.commands[0].frames = 0; }
  SECTION("a negative frame") { frames.first = -1; }
  const auto original_cursor = cursor;
  PoseVector value = kStartValue;
  PoseVector delta = kStartDelta;
  CHECK(VS::Actors::AdvanceNativeAnimationTrack(track, frames, value, delta,
                                                cursor, TrackKind::kLinear) ==
        TrackDecode::kOverrun);
  CHECK(Same(value, kStartValue));
  CHECK(Same(delta, kStartDelta));
  CHECK(cursor.command == original_cursor.command);
  CHECK(cursor.next_frame == original_cursor.next_frame);
}

namespace {
VS::Content::SeqBank NativePoseBank() {
  using VS::Content::SeqBank;
  using VS::Content::SeqClip;
  using VS::Content::SeqEntry;
  using VS::Content::SeqOwn;
  using VS::Content::SeqRef;
  using VS::Content::SeqStart;
  using VS::Content::SeqTrack;
  SeqBank bank;
  bank.motion = {SeqTrack{.start = SeqStart::kVector,
                          .initial = {2, 4, 6},
                          .commands = {{.frames = 3, .axes = {2, -4, 6}},
                                       {.frames = 3, .axes = {8, 10, 12}}}},
                 SeqTrack{.start = SeqStart::kVector,
                          .initial = {8190, -2, 8},
                          .commands = {{.frames = 3, .axes = {4, 6, -8}}}},
                 SeqTrack{.start = SeqStart::kRawScale,
                          .initial = {64, 32, 64},
                          .commands = {{.frames = 3, .axes = {1, 2, 3}}}},
                 SeqTrack{.start = SeqStart::kVector,
                          .initial = {-8, 4, 12},
                          .commands = {{.frames = 3, .axes = {-4, 8, 12}}}}};
  bank.clips = {SeqClip{.length = 4,
                        .base = std::nullopt,
                        .flags = VS::Content::kSeqHasInitialScales |
                                 VS::Content::kSeqHasScaleTracks,
                        .events = std::nullopt,
                        .root = SeqOwn{0},
                        .travel = 3,
                        .rotations = {SeqOwn{1}},
                        .scales = std::vector<SeqRef>{SeqOwn{2}}},
                SeqClip{.length = 4,
                        .base = 0,
                        .flags = VS::Content::kSeqHasScaleTracks,
                        .events = std::nullopt,
                        .root = SeqEntry{0, 1},
                        .travel = std::nullopt,
                        .rotations = {SeqEntry{1, 0}},
                        .scales = std::vector<SeqRef>{SeqEntry{2, 0}}}};
  bank.map = {0, 1};
  return bank;
}

bool SameComponents(const PoseVector& first, const PoseVector& second) {
  return first.x == second.x && first.y == second.y && first.z == second.z;
}

void CheckNativePoseKeys(const SkeletalPose& native,
                         const SkeletalPose& packed) {
  for (const std::size_t key : {std::size_t{0}, kRootPoseKey}) {
    CHECK(
        SameComponents(native.keys.rotations[key], packed.keys.rotations[key]));
    CHECK(SameComponents(native.keys.scales[key], packed.keys.scales[key]));
    CHECK(SameComponents(native.rotation_deltas[key],
                         packed.rotation_deltas[key]));
    CHECK(SameComponents(native.scale_deltas[key], packed.scale_deltas[key]));
  }
}

void CheckNativePoseFrames(const VS::Content::SeqBank& bank, std::size_t index,
                           const AnimationClip& clip, SkeletalPose& native,
                           SkeletalPose& packed,
                           VS::Actors::NativePoseTracks& cursors) {
  for (int frame = 1; frame <= 3; ++frame) {
    const VS::Actors::TrackFrames frames{frame, frame};
    const auto original = ApplyPoseTracks(clip, 1, frames, packed);
    const auto result = VS::Actors::ApplyNativePoseTracks(
        bank, index, 1, frames, native, cursors);
    CHECK_FALSE(result.overrun);
    CHECK(result.moved == original.moved);
    CHECK(result.step.x == original.step.x);
    CHECK(result.step.y == original.step.y);
    CHECK(result.step.z == original.step.z);
    CheckNativePoseKeys(native, packed);
  }
}

void CheckNativePoseParity(const VS::Content::SeqBank& bank,
                           std::size_t index) {
  const auto encoded = VS::Content::EncodeSeqBank(bank, 1, {});
  REQUIRE(encoded.has_value());
  if (!encoded) return;
  const auto* data = reinterpret_cast<const std::uint8_t*>(encoded->data());
  const std::span<const std::uint8_t> bytes(data, encoded->size());
  const auto lookup =
      VS::Actors::LookupAnimationClip(bytes, static_cast<int>(index), 1);
  VS::Actors::AnimationPoseState packed;
  packed.pose.rotation_deltas[0] = {13, 14, 15, 16};
  packed.pose.scale_deltas[0] = {17, 18, 19, 20};
  SkeletalPose native = packed.pose;
  REQUIRE(VS::Actors::InitializeActorAnimationPose(
              VS::Actors::AnimationClipRef{bytes, lookup.header_offset, 1}, 1,
              packed) == VS::Actors::PoseStart::kInitialized);
  auto cursors = VS::Actors::StartNativePoseTracks(bank, index, 1, native);
  REQUIRE(cursors.has_value());
  if (!cursors) return;
  CheckNativePoseKeys(native, packed.pose);
  const std::size_t motion = bytes[0] | (std::size_t{bytes[1]} << 8);
  const AnimationClip clip{bytes.subspan(lookup.header_offset),
                           bytes.subspan(motion)};
  CheckNativePoseFrames(bank, index, clip, native, packed.pose, *cursors);
}
}  // namespace

TEST_CASE("Native poses retain base keys travel and scale semantics",
          "[actors][sequence][native-sequence]") {
  auto bank = NativePoseBank();
  const auto index = GENERATE(std::size_t{0}, std::size_t{1});
  SECTION("raw initial scales") {}
  SECTION("packed initial scales") {
    auto& scale = std::get<VS::Content::SeqTrack>(bank.motion[2]);
    scale.start = VS::Content::SeqStart::kPackedScale;
    scale.initial = {-30, 64, 128};
  }
  SECTION("default scales without scale commands") {
    for (auto& clip : bank.clips) {
      clip.flags = 0;
      clip.scales.reset();
    }
  }
  SECTION("default scales with commands") {
    bank.clips[0].flags = VS::Content::kSeqHasScaleTracks;
    bank.clips[0].scales =
        std::vector<VS::Content::SeqRef>{VS::Content::SeqEntry{2, 0}};
  }
  SECTION("initial scales without commands") {
    bank.clips[0].flags = VS::Content::kSeqHasInitialScales;
  }
  SECTION("an empty inherited root track") {
    bank.clips[1].root = VS::Content::SeqEmpty{};
  }
  CheckNativePoseParity(bank, index);
}

TEST_CASE("Native clip start refuses invalid bindings without partial keys",
          "[actors][sequence][native-sequence][bounds]") {
  auto bank = NativePoseBank();
  std::size_t index = 1;
  SECTION("missing clip") { index = 9; }
  SECTION("missing base") { bank.clips[1].base = 9; }
  SECTION("recursive base") { bank.clips[0].base = 1; }
  SECTION("bone mismatch") { bank.clips[1].rotations.clear(); }
  SECTION("invalid late initial scale") {
    bank.clips[0].scales = std::vector<VS::Content::SeqRef>{};
  }
  SECTION("command cursor past a track") {
    bank.clips[1].rotations[0] = VS::Content::SeqEntry{1, 9};
  }
  SkeletalPose pose;
  pose.keys.rotations[kRootPoseKey] = {90, 80, 70, 60};
  pose.keys.scales[kRootPoseKey] = {50, 40, 30, 20};
  CHECK_FALSE(VS::Actors::StartNativePoseTracks(bank, index, 1, pose));
  CHECK(Same(pose.keys.rotations[kRootPoseKey], {90, 80, 70, 60}));
  CHECK(Same(pose.keys.scales[kRootPoseKey], {50, 40, 30, 20}));
}

TEST_CASE("Native clip playback does not require legacy motion offsets",
          "[actors][sequence][native-sequence]") {
  auto bank = NativePoseBank();
  bank.motion.push_back(VS::Content::SeqUnread{std::vector<std::byte>(65536)});
  const auto root = bank.motion.front();
  bank.motion.push_back(root);
  bank.clips[0].root = VS::Content::SeqOwn{5};
  bank.clips[1].root = VS::Content::SeqEntry{5, 1};
  REQUIRE(VS::Content::ValidateSeqBank(bank, 1));
  CHECK_FALSE(VS::Content::EncodeSeqBank(bank, 1, {}));
  SkeletalPose pose;
  auto cursors = VS::Actors::StartNativePoseTracks(bank, 0, 1, pose);
  REQUIRE(cursors.has_value());
  if (!cursors) return;
  const auto result = VS::Actors::ApplyNativePoseTracks(
      bank, 0, 1, {.first = 1, .last = 2}, pose, *cursors);
  CHECK_FALSE(result.overrun);
  CHECK(SameComponents(pose.keys.rotations[kRootPoseKey], {6, -4, 18, 0}));
  CHECK(cursors->rotations[kRootPoseKey].command == 1);
  CHECK(cursors->rotations[kRootPoseKey].next_frame == 3);
}
