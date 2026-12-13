#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Actors/ActorMotion.hpp"
#include "Actors/AnimationEvents.hpp"
#include "Actors/AnimationPose.hpp"
#include "Actors/ModelRendering.hpp"
#include "Actors/SequencePlayback.hpp"
#include "Content/SeqFile.hpp"
#include "Core/Math/Matrix.hpp"
#include "Core/Math/ScalarMath.hpp"

namespace actors = VS::Actors;
using actors::AnimationBank;
using actors::AnimationEntry;
using actors::AnimationEventMode;
using actors::AnimationEventStatus;
using actors::kRootPoseKey;
using Calls = std::vector<std::string>;
using Events = std::vector<VS::Content::SeqEvent>;
using Key = std::array<int, 4>;
using VS::Core::Math::Mat3;
using VS::Core::Math::Transform3;
using VS::Core::Math::Vec3;

namespace {
// Catch2's REQUIRE throws, but clang-tidy cannot see that; the explicit throw
// lets bugprone-unchecked-optional-access prove the accesses through it.
template <typename T>
T& Required(std::optional<T>& value) {
  REQUIRE(value.has_value());
  if (!value) {
    throw std::logic_error("REQUIRE did not stop the test");
  }
  return *value;
}

template <typename T>
T Required(std::optional<T>&& value) {
  REQUIRE(value.has_value());
  if (!value) {
    throw std::logic_error("REQUIRE did not stop the test");
  }
  return *std::move(value);
}

Key KeyOf(const actors::PoseVector& key) {
  return {key.x, key.y, key.z, key.word};
}

// Slot 1, model 5 with sequence model 3, special pitch 2 and shared slot 1.
constexpr actors::AnimationBankLimits TestLimits() {
  return {.bones = 2,
          .slot = 1,
          .model_id = 5,
          .sequence_model_id = 3,
          .common_entries = 50,
          .battle_entries = 40,
          .special_entries = 40,
          .special_pitch = 2,
          .shared_slot = 1};
}
constexpr actors::AnimationBankLimits kLimits = TestLimits();

std::optional<AnimationEntry> Select(
    int id, const actors::AnimationBankLimits& limits = kLimits) {
  return actors::SelectAnimationEntry(id, limits);
}

constexpr AnimationEntry Entry(AnimationBank bank, int index,
                               int shared_slot = 0) {
  return {.bank = bank, .shared_slot = shared_slot, .index = index};
}

class FakeBlendHost final : public actors::AnimationBlendHost {
 public:
  void AdvanceAnimation() override { calls.emplace_back("advance"); }
  [[nodiscard]] actors::BlendClock Clock() const override { return clock; }
  void SetClock(actors::BlendClock next) override { clock = next; }
  [[nodiscard]] int FramesPerStep() const override { return frames_per_step; }
  void AlignBlendRotations() override { calls.emplace_back("align"); }
  void BlendTowardPose(actors::BlendClock at) override {
    calls.push_back("blend " + std::to_string(at.frame) + "/" +
                    std::to_string(at.frames));
  }
  void CopyPoseToBlend() override { calls.emplace_back("copy"); }
  void UpdateMotion() override { calls.emplace_back("motion"); }

  actors::BlendClock clock;
  int frames_per_step = 1;
  Calls calls;
};

Calls BlendStep(actors::BlendClock clock, int frames_per_step,
                actors::BlendClock& after) {
  FakeBlendHost host;
  host.clock = clock;
  host.frames_per_step = frames_per_step;
  actors::UpdateActorAnimationBlend(host);
  after = host.clock;
  return host.calls;
}

class FakeMotionLook final : public actors::MotionLookHost {
 public:
  [[nodiscard]] actors::ActorMotion LoadMotion() const override {
    return motion;
  }
  void StoreMotion(const actors::ActorMotion& next) override {
    motion = next;
    calls.emplace_back("store motion");
  }
  [[nodiscard]] Vec3 RootKey() const override { return root_key; }
  [[nodiscard]] std::int32_t ActorScale() const override { return actor_scale; }
  void SetRootOffset(Vec3 offset) override {
    root_offset = offset;
    calls.emplace_back("root offset");
  }
  [[nodiscard]] bool PreviewPose() const override { return preview; }
  void CenterPreviewPose() override { calls.emplace_back("center"); }
  void FinishLocomotion() override { calls.emplace_back("finish locomotion"); }
  void SettleOnTile(int tile_x, int tile_z) override {
    calls.push_back("settle " + std::to_string(tile_x) + "," +
                    std::to_string(tile_z));
  }
  void TransformRootOffset() override { calls.emplace_back("transform root"); }
  void SaveGroundedTransform() override { calls.emplace_back("save grounded"); }
  [[nodiscard]] actors::HeadLook LoadHeadLook() const override { return look; }
  void StoreHeadLook(const actors::HeadLook& next) override {
    look = next;
    calls.emplace_back("store look");
  }
  [[nodiscard]] actors::HeadLookContext LookContext(
      const actors::HeadLook& /*look*/) override {
    return context;
  }
  void SetLookAngles(actors::LookAngles next) override {
    angles = next;
    calls.emplace_back("look angles");
  }

  actors::ActorMotion motion;
  Vec3 root_key{};
  std::int32_t actor_scale = 4096;
  Vec3 root_offset{};
  bool preview = false;
  actors::HeadLook look;
  actors::HeadLookContext context;
  actors::LookAngles angles;
  Calls calls;
};

// The weapon sounds and shadow points these tests use.
struct EventTables {
  std::array<std::uint8_t, 12> weapon_sounds{};
  std::array<std::array<std::uint16_t, 4>, 8> points{};

  EventTables() {
    weapon_sounds[0] = 0x30;
    weapon_sounds[3] = 0x33;
    points[1] = {300, 200, 100, 0};
  }

  [[nodiscard]] actors::AnimationEventTables View() const {
    return {.weapon_sounds = weapon_sounds, .points = points};
  }
};

struct ReportedProblem {
  AnimationEventStatus status = AnimationEventStatus::kDone;
  std::uint8_t op = 0;

  friend bool operator==(const ReportedProblem&,
                         const ReportedProblem&) = default;
};

actors::NativeEventCursor NativeScript(Events events, std::size_t event = 0) {
  return {.events = std::make_shared<const VS::Content::SeqEvents>(
              VS::Content::SeqEvents{std::move(events)}),
          .event = event};
}

class FakeEventHost final : public actors::AnimationEventHost {
 public:
  FakeEventHost() = default;
  explicit FakeEventHost(Events events)
      : script(NativeScript(std::move(events))) {}

  [[nodiscard]] std::optional<actors::NativeEventCursor> Script()
      const override {
    return script;
  }
  void StoreCursor(const actors::NativeEventCursor& position,
                   std::uint16_t frame) override {
    script = position;
    next_event_frame = frame;
  }
  [[nodiscard]] std::uint16_t NextEventFrame() const override {
    return next_event_frame;
  }
  void SetNextEventFrame(std::uint16_t frame) override {
    next_event_frame = frame;
  }
  [[nodiscard]] std::int16_t Frame() const override { return frame; }
  void SetFrame(std::int16_t next) override { frame = next; }
  [[nodiscard]] std::uint8_t EventWait() const override { return event_wait; }
  void SetEventWait(std::uint8_t wait) override { event_wait = wait; }
  [[nodiscard]] int AnimationId() const override { return animation_id; }
  [[nodiscard]] std::uint16_t AnimationLength() const override {
    return animation_length;
  }
  [[nodiscard]] bool EventFlag() const override { return event_flag; }
  void SetEventFlag(bool flag) override {
    event_flag = flag;
    calls.push_back(flag ? "flag 1" : "flag 0");
  }
  [[nodiscard]] bool AdvanceRequested() const override {
    return advance_requested;
  }
  void ClearAdvanceRequest() override {
    advance_requested = false;
    calls.emplace_back("clear advance");
  }
  [[nodiscard]] bool WeaponDrawn() const override { return weapon_drawn; }
  [[nodiscard]] std::uint8_t SequenceModelId() const override {
    return sequence_model;
  }
  [[nodiscard]] bool EventPlaybackActive() const override { return false; }
  [[nodiscard]] bool EffectsBusy() const override { return effects_busy; }
  [[nodiscard]] actors::ActorMotion LoadMotion() const override {
    return motion;
  }
  void StoreMotion(const actors::ActorMotion& next) override { motion = next; }
  [[nodiscard]] std::uint8_t CompanionSlot() const override {
    return companion_slot;
  }
  bool FinishCompanionAction(std::uint8_t slot) override {
    calls.push_back("finish companion " + std::to_string(slot));
    return companion_found;
  }
  void SetFastAnimation(bool fast) override {
    calls.push_back(fast ? "fast 1" : "fast 0");
  }
  bool QueueImpactEffects() override {
    calls.emplace_back("impact");
    return impact_queued;
  }
  void PlayAnimation(int animation, int blend_frames) override {
    calls.push_back("play " + std::to_string(animation) + "/" +
                    std::to_string(blend_frames));
    Reload();
  }
  void InitializePose() override {
    calls.emplace_back("init pose");
    Reload();
  }
  [[nodiscard]] std::optional<VS::Audio::SfxMix> SoundMix() override {
    return mix;
  }
  void PlaySfx(std::int32_t group, int effect,
               const VS::Audio::SfxMix& played) override {
    calls.push_back("sfx " + std::to_string(group) + "/" +
                    std::to_string(effect) + " " + std::to_string(played.pan) +
                    "/" + std::to_string(played.volume));
  }
  void StopSfx(std::int32_t group, int effect) override {
    calls.push_back("stop sfx " + std::to_string(group) + "/" +
                    std::to_string(effect));
  }
  void PlaySoundPair(int sound) override {
    calls.push_back("pair " + std::to_string(sound));
  }
  void PlayModelSound(int sound) override {
    calls.push_back("model sound " + std::to_string(sound));
  }
  void PlaySurfaceContactSound(int contact) override {
    calls.push_back("contact " + std::to_string(contact));
  }
  void FadeAttachedWeapons(const actors::WeaponFade& /*fade*/,
                           bool show) override {
    calls.push_back(show ? "fade weapons in" : "fade weapons out");
  }
  void SetTextureCellSheet(int channel,
                           const actors::TextureCellSheet& /*sheet*/) override {
    calls.push_back("cell sheet " + std::to_string(channel));
  }
  void SetTextureAnimation(int channel, int timeline,
                           actors::TextureAnimationCommand command) override {
    calls.push_back("timeline " + std::to_string(channel) + "/" +
                    std::to_string(timeline) + "/" +
                    std::to_string(static_cast<int>(command)));
  }
  void UploadTextureOverlay(
      const actors::TextureOverlayCopy& /*copy*/) override {
    calls.emplace_back("overlay");
  }
  void StartPaletteFade() override { calls.emplace_back("palette fade"); }
  bool MoveModelVertex(std::size_t vertex,
                       const VS::Render::ModelVertex& delta) override {
    calls.push_back("move " + std::to_string(vertex) + " " +
                    std::to_string(delta.x) + "," + std::to_string(delta.y) +
                    "," + std::to_string(delta.z));
    return vertex_moves;
  }
  void MarkPoseOverridden() override { calls.emplace_back("overridden"); }
  [[nodiscard]] actors::ShadowBlend LoadShadow() const override {
    return shadow;
  }
  void StoreShadow(const actors::ShadowBlend& next) override { shadow = next; }
  void LockBonePose(int bone, bool locked) override {
    calls.push_back("lock " + std::to_string(bone) + (locked ? " 1" : " 0"));
  }
  void StartWeaponTrail(int trail) override {
    calls.push_back("trail " + std::to_string(trail));
  }
  void FadeWeaponTrails(int frames) override {
    calls.push_back("fade trails " + std::to_string(frames));
  }
  void StartEffectTrack(int track) override {
    calls.push_back("track " + std::to_string(track));
  }
  void SpawnSourceEffect() override { calls.emplace_back("source effect"); }
  void ApplyGimmickInteraction(int command) override {
    calls.push_back("gimmick " + std::to_string(command));
  }
  void ReportEventProblem(AnimationEventStatus status,
                          std::uint8_t op) override {
    problems.push_back({.status = status, .op = op});
  }

  [[nodiscard]] std::size_t Offset() const {
    return script ? script->event : 0;
  }

  std::optional<actors::NativeEventCursor> script;
  // The clip an event's animation reloads the script from, and its first
  // event's frame.
  std::optional<actors::NativeEventCursor> reload;
  std::uint16_t reload_frame = actors::kNoEventFrame;
  std::uint16_t next_event_frame = 0;
  std::int16_t frame = 0;
  std::uint8_t event_wait = 0;
  int animation_id = 5;
  std::uint16_t animation_length = 0;
  bool event_flag = false;
  bool advance_requested = false;
  bool weapon_drawn = false;
  std::uint8_t sequence_model = 0;
  bool effects_busy = false;
  actors::ActorMotion motion;
  std::uint8_t companion_slot = 0;
  bool companion_found = true;
  bool impact_queued = false;
  std::optional<VS::Audio::SfxMix> mix = VS::Audio::SfxMix{};
  bool vertex_moves = true;
  actors::ShadowBlend shadow;
  Calls calls;
  std::vector<ReportedProblem> problems;

 private:
  void Reload() {
    script = reload;
    next_event_frame = reload_frame;
  }
};

actors::AnimationEventRun RunEvents(
    FakeEventHost& host, AnimationEventMode mode = AnimationEventMode::kPlay) {
  const EventTables tables;
  return actors::RunAnimationEvents(host, tables.View(), mode);
}

Calls PlayedEvents(Events script,
                   AnimationEventMode mode = AnimationEventMode::kPlay) {
  FakeEventHost host(std::move(script));
  const auto run = RunEvents(host, mode);
  CHECK(run.status == AnimationEventStatus::kDone);
  CHECK(host.problems.empty());
  return host.calls;
}

}  // namespace

TEST_CASE("Animation ids select their owned, common or battle entry",
          "[actors][actors-animation-pose]") {
  CHECK_FALSE(Select(-1));
  CHECK(Select(0) == Entry(AnimationBank::kOwned, 0));
  CHECK(Select(49) == Entry(AnimationBank::kCommon, 49));
  CHECK_FALSE(Select(50));
  CHECK(Select(100) == Entry(AnimationBank::kBattle, 0));
  CHECK(Select(139) == Entry(AnimationBank::kBattle, 39));
  CHECK_FALSE(Select(140));
}

TEST_CASE("Animation ids select their work or shared entry",
          "[actors][actors-animation-pose]") {
  CHECK(Select(0xCA) == Entry(AnimationBank::kWork, 0));
  CHECK(Select(0xDB) == Entry(AnimationBank::kWork, 17));
  CHECK(Select(0xDC) == Entry(AnimationBank::kShared, 0, 1));
  CHECK(Select(0xFD) == Entry(AnimationBank::kShared, 33, 1));
}

TEST_CASE("Special action ids select shared slot 3 by sequence model and pitch",
          "[actors][actors-animation-pose]") {
  // (sequence model 3 - 1) * 3 + pitch 2.
  CHECK(Select(0xFF) == Entry(AnimationBank::kShared, 8, 3));
  auto leader = kLimits;
  leader.slot = 0;
  CHECK(Select(0xFF, leader) == Entry(AnimationBank::kShared, 2, 3));
  auto pitch_model = kLimits;
  pitch_model.model_id = 2;
  CHECK(Select(0xFF, pitch_model) == Entry(AnimationBank::kShared, 2, 3));
  // (sequence model 3 - 1) * 3 + 31.
  CHECK(Select(0xFE) == Entry(AnimationBank::kShared, 37, 3));
}

TEST_CASE("Special action ids need a sequence model and a long enough bank",
          "[actors][actors-animation-pose]") {
  auto no_model = kLimits;
  no_model.sequence_model_id = 0;
  CHECK_FALSE(Select(0xFF, no_model));
  CHECK_FALSE(Select(0xFE, no_model));
  auto short_bank = kLimits;
  short_bank.special_entries = 37;
  CHECK_FALSE(Select(0xFE, short_bank));
  CHECK(Select(0xFF, short_bank));
  short_bank.special_entries = 8;
  CHECK_FALSE(Select(0xFF, short_bank));
}

TEST_CASE("Halfway blends take the shorter way round each rotation",
          "[actors][actors-animation-pose]") {
  actors::PoseKeys destination;
  actors::PoseKeys source;
  destination.rotations[kRootPoseKey] = {.x = 10, .y = 20, .z = -30};
  source.rotations[kRootPoseKey] = {.x = 20, .y = 40, .z = -31};
  destination.rotations[0] = {.x = 4000, .y = -4000, .z = 100};
  source.rotations[0] = {.x = -4000, .y = 4000, .z = 300};
  destination.scales[0] = {.x = 64, .y = 64, .z = 64};
  source.scales[0] = {.x = 128, .y = 0, .z = 65};
  destination.rotations[1] = {.x = 7, .y = 7, .z = 7};
  source.rotations[1] = {.x = 100, .y = 100, .z = 100};
  destination.scales[kRootPoseKey] = {.x = 9, .y = 9, .z = 9};

  actors::BlendActorPoseHalfway(destination, source, 1);
  CHECK(KeyOf(destination.rotations[kRootPoseKey]) == Key{15, 30, -31, 0});
  // 8000 apart one way is 192 the other: halfway lies 96 past each end.
  CHECK(KeyOf(destination.rotations[0]) == Key{4096, -4096, 200, 0});
  CHECK(KeyOf(destination.scales[0]) == Key{96, 32, 64, 0});
  // Only `bones` bones blend, and the root scale does not.
  CHECK(KeyOf(destination.rotations[1]) == Key{7, 7, 7, 0});
  CHECK(KeyOf(destination.scales[kRootPoseKey]) == Key{9, 9, 9, 0});
}

TEST_CASE("Branch alignment flips rotations a half turn or more away",
          "[actors][actors-animation-pose]") {
  actors::PoseKeyArray destination{};
  actors::PoseKeyArray source{};
  destination[0] = {.x = 3000, .y = 100, .z = 3000};
  source[0] = {.x = -1000, .y = 0, .z = -1000};
  destination[1] = {.x = 100, .y = 50, .z = 100};
  source[1] = {.x = 200, .y = 0, .z = 200};
  // x is 3192 away the short way round and z 1000.
  destination[2] = {.x = -5000, .y = 10, .z = 1000};
  source[2] = {.x = 0, .y = 0, .z = 0};

  actors::AlignPoseRotationBranches(destination, source, 2);
  CHECK(KeyOf(destination[0]) == Key{7096, 3996, 7096, 0});
  CHECK(KeyOf(destination[1]) == Key{100, 50, 100, 0});
  // Bone 2 lies past `bones`.
  CHECK(KeyOf(destination[2]) == Key{-5000, 10, 1000, 0});

  actors::AlignPoseRotationBranches(destination, source, 3);
  // C's truncating remainder keeps the negative sum's sign.
  CHECK(KeyOf(destination[2]) == Key{-904, 4086, 5096, 0});
  CHECK(KeyOf(destination[0]) == Key{7096, 3996, 7096, 0});
}

TEST_CASE("The blend clock blends towards the playing pose until it ends",
          "[actors][actors-animation-pose]") {
  actors::BlendClock after;
  CHECK(BlendStep({}, 1, after) == Calls{"advance", "copy", "motion"});
  CHECK(after == actors::BlendClock{});

  CHECK(BlendStep({.frame = 1, .frames = 4}, 1, after) ==
        Calls{"advance", "align", "blend 1/4", "motion"});
  CHECK(after == actors::BlendClock{.frame = 2, .frames = 4});

  CHECK(BlendStep({.frame = 3, .frames = 4}, 1, after) ==
        Calls{"advance", "blend 3/4", "motion"});
  CHECK(after == actors::BlendClock{});
}

TEST_CASE("The blend clock moves on a frame first at two frames a step",
          "[actors][actors-animation-pose]") {
  actors::BlendClock after;
  CHECK(BlendStep({.frame = 2, .frames = 8}, 2, after) ==
        Calls{"advance", "blend 3/8", "motion"});
  CHECK(after == actors::BlendClock{.frame = 4, .frames = 8});

  CHECK(BlendStep({.frame = 7, .frames = 8}, 2, after) ==
        Calls{"advance", "copy", "motion"});
  CHECK(after == actors::BlendClock{});
}

namespace {
// Scale, turn and move tweens all one step from finishing a walk.
actors::ActorMotion FinishingTweens() {
  actors::ActorMotion motion;
  motion.scale_frames = 2;
  motion.scale_delta = {.x = 10, .y = -10, .z = 5};
  motion.scale = {.x = 100, .y = 100, .z = 100};
  motion.turn_frames = 1;
  motion.rotation_step_x = 100;
  motion.rotation_x = 4090;
  motion.facing_delta = -200;
  motion.facing = 100;
  motion.move_frames = 1;
  motion.root_motion = {.x = 256, .y = 0, .z = -128};
  motion.position = {.x = 0, .y = 0, .z = 300};
  motion.locomotion_state = 1;
  motion.movement_pending = true;
  return motion;
}
}  // namespace

TEST_CASE("Motion tweens step scale, turn and translation each frame",
          "[actors][actors-animation-pose]") {
  actors::ActorMotion motion = FinishingTweens();
  static_cast<void>(actors::StepActorMotionTweens(motion));
  CHECK(motion.scale == actors::MotionVector{.x = 105, .y = 95, .z = 102});
  CHECK(motion.scale_delta == actors::MotionVector{.x = 5, .y = -5, .z = 3});
  CHECK(motion.scale_frames == 1);
  CHECK(motion.rotation_x == 94);
  CHECK(motion.facing == 3996);
  CHECK(motion.turn_frames == 0);
  CHECK(motion.position == actors::MotionVector{.x = 256, .y = 0, .z = 172});
  CHECK(motion.move_frames == 0);
}

TEST_CASE("The last move frame finishes the walk and settles the tile",
          "[actors][actors-animation-pose]") {
  actors::ActorMotion motion = FinishingTweens();
  const auto step = actors::StepActorMotionTweens(motion);
  CHECK(step.locomotion_finished);
  CHECK(motion.locomotion_state == 0);
  CHECK_FALSE(motion.movement_pending);
  CHECK(step.tile_settled);
  CHECK(motion.current_tile.x == 2);
  CHECK(motion.current_tile.z == 1);
}

TEST_CASE("Held or unfinished moves neither finish the walk nor settle",
          "[actors][actors-animation-pose]") {
  actors::ActorMotion held;
  held.move_frames = 1;
  held.root_motion = {.x = 256};
  held.locomotion_state = 2;
  const auto held_step = actors::StepActorMotionTweens(held);
  CHECK_FALSE(held_step.locomotion_finished);
  CHECK_FALSE(held_step.tile_settled);
  CHECK(held.locomotion_state == 2);

  actors::ActorMotion moving;
  moving.move_frames = 2;
  moving.root_motion = {.x = 256};
  moving.locomotion_state = 1;
  const auto moving_step = actors::StepActorMotionTweens(moving);
  CHECK_FALSE(moving_step.locomotion_finished);
  CHECK_FALSE(moving_step.tile_settled);
  CHECK(moving.position.x == 128);
}

TEST_CASE("Head look turns towards its target within the turn limit",
          "[actors][actors-animation-pose]") {
  actors::HeadLookContext playing{.event_playback_active = true};

  actors::HeadLook rest;
  CHECK(actors::UpdateHeadLook(rest, playing) == actors::LookAngles{});

  actors::HeadLook returning{.target = actors::kNoHeadTrack,
                             .tracking = {.w = 100},
                             .yaw = 300,
                             .pitch = -50};
  CHECK(actors::UpdateHeadLook(returning, playing) ==
        actors::LookAngles{.yaw = 200, .pitch = 0});
  CHECK(returning.yaw == 200);

  actors::HeadLook absolute{.target = actors::kLookAbsolute,
                            .tracking = {.x = 300, .y = 900, .w = 1000}};
  CHECK(actors::UpdateHeadLook(absolute, playing) ==
        actors::LookAngles{.yaw = 800, .pitch = 300});

  actors::HeadLook relative{.target = actors::kLookRelative,
                            .tracking = {.x = 0, .y = 500, .w = 1000}};
  auto facing = playing;
  facing.facing = 100;
  facing.rotation_x = 50;
  CHECK(actors::UpdateHeadLook(relative, facing) ==
        actors::LookAngles{.yaw = 400, .pitch = -50});

  // Target straight down +z from an actor facing 2348: 300 to its right.
  actors::HeadLook point{.target = actors::kLookAtPoint,
                         .tracking = {.x = 0, .y = 0, .z = 100, .w = 1000}};
  auto turned = playing;
  turned.facing = 2348;
  CHECK(actors::UpdateHeadLook(point, turned) ==
        actors::LookAngles{.yaw = -300, .pitch = 0});

  // A slot target without a record turns back to rest.
  actors::HeadLook lost{.target = 3, .tracking = {.w = 1000}, .yaw = 40};
  CHECK(actors::UpdateHeadLook(lost, playing) == actors::LookAngles{});
}

TEST_CASE("Head look outside event playback follows the animation",
          "[actors][actors-animation-pose]") {
  const actors::HeadLook looking{.target = actors::kLookAbsolute,
                                 .tracking = {.x = 0, .y = 400, .w = 1000},
                                 .yaw = 100};
  auto drawn_look = looking;
  CHECK_FALSE(actors::UpdateHeadLook(drawn_look, {.was_drawn = true}));
  CHECK(drawn_look == looking);

  // Animation 2 does not track: the head turns back.
  auto still = looking;
  CHECK(actors::UpdateHeadLook(still, {.animation_id = 2}) ==
        actors::LookAngles{});
  // Drawn-weapon animation 106 is free-tracking animation 6.
  auto tracking = looking;
  CHECK(actors::UpdateHeadLook(tracking, {.animation_id = 106}) ==
        actors::LookAngles{.yaw = 400, .pitch = 0});
  auto jumping = looking;
  constexpr actors::LookAngles kUnchanged{.yaw = -1};
  CHECK(
      actors::UpdateHeadLook(jumping, {.animation_id = 31, .is_jumping = true})
          .value_or(kUnchanged)
          .yaw == 400);
  auto landing = looking;
  CHECK(actors::UpdateHeadLook(landing, {.animation_id = 6, .is_jumping = true})
            .value_or(kUnchanged)
            .yaw == 0);
  auto locked = looking;
  CHECK(actors::UpdateHeadLook(locked,
                               {.animation_id = 34, .motion_locked = true})
            .value_or(kUnchanged)
            .yaw == 400);
}

TEST_CASE("Motion and look-at places the root, steps tweens and turns the head",
          "[actors][actors-animation-pose]") {
  FakeMotionLook host;
  host.root_key = {4096, 4096, 4096};
  host.motion.scale = {.x = 8192, .y = 4096, .z = 2048};
  host.motion.move_frames = 1;
  host.motion.root_motion = {.x = 128};
  host.motion.locomotion_state = 1;
  host.preview = true;
  actors::UpdateMotionAndLookAt(host, false);
  CHECK(host.calls == Calls{"root offset", "store motion", "center",
                            "finish locomotion", "settle 1,0", "transform root",
                            "save grounded", "store look", "look angles"});
  // The instance scales are passed as (y, z, x).
  const Vec3 expected =
      actors::ActorRootOffset(host.root_key, {4096, 2048, 8192}, 4096);
  CHECK(host.root_offset == expected);
  CHECK(expected !=
        actors::ActorRootOffset(host.root_key, {8192, 4096, 2048}, 4096));

  FakeMotionLook skipped;
  skipped.motion.movement_mode = 2;
  skipped.motion.move_frames = 1;
  actors::UpdateMotionAndLookAt(skipped, true);
  CHECK(skipped.calls ==
        Calls{"root offset", "transform root", "store look", "look angles"});
  CHECK(skipped.motion.move_frames == 1);

  FakeMotionLook drawn;
  drawn.motion.motion_locked = true;
  drawn.look = {.target = actors::kLookAbsolute};
  drawn.context = {.was_drawn = true};
  actors::UpdateMotionAndLookAt(drawn, true);
  CHECK(drawn.calls == Calls{"root offset", "transform root"});
}

TEST_CASE("A locked bone takes its saved transform under the parent",
          "[actors][actors-animation-pose]") {
  // A quarter turn about z for the parent and about x for the locked bone;
  // the two do not commute.
  const Mat3 about_z{{{{0, -4096, 0}, {4096, 0, 0}, {0, 0, 4096}}}};
  const Mat3 about_x{{{{4096, 0, 0}, {0, 0, -4096}, {0, 4096, 0}}}};
  const Transform3 parent{.rotation = about_z, .translation = {10, 20, 30}};
  const Transform3 locked{.rotation = about_x, .translation = {100, 0, 0}};
  const Transform3 world = actors::ApplyLockedBoneTransform(parent, locked);
  CHECK(world.rotation == Mat3{{{{0, 0, 4096}, {4096, 0, 0}, {0, 4096, 0}}}});
  CHECK(world.translation == Vec3{10, 120, 30});
}

TEST_CASE("Native events keep logical frames without encoded strides",
          "[actors][actors-animation-events][native-sequence]") {
  FakeEventHost host({{0, 62, {}}, {0, 61, {}}, {1024, 62, {}}, {1024, 0, {}}});
  host.frame = 2;
  CHECK(RunEvents(host).status == AnimationEventStatus::kDone);
  CHECK(host.calls == Calls{"fast 1", "fast 0"});
  CHECK(host.next_event_frame == 1024);
  CHECK(host.Offset() == 2);
  host.frame = 1024;
  CHECK(RunEvents(host).status == AnimationEventStatus::kDone);
  CHECK(host.calls == Calls{"fast 1", "fast 0", "fast 1"});
  CHECK(host.next_event_frame == actors::kNoEventFrame);
  CHECK(host.problems.empty());
}

TEST_CASE("Native event reloads retain the new immutable script",
          "[actors][actors-animation-events][native-sequence]") {
  FakeEventHost host;
  host.script = NativeScript({{0, 21, {30}}, {0, 0, {}}});
  const std::weak_ptr<const VS::Content::SeqEvents> previous =
      Required(host.script).events;
  host.reload = NativeScript({{0, 62, {}}, {5, 0, {}}});
  host.reload_frame = 0;
  CHECK_FALSE(previous.expired());
  CHECK(RunEvents(host).status == AnimationEventStatus::kDone);
  CHECK(host.calls == Calls{"play 30/0", "flag 0", "fast 1"});
  CHECK(previous.expired());
  CHECK(host.next_event_frame == 5);
  CHECK(host.Offset() == 1);
  const std::weak_ptr<const VS::Content::SeqEvents> current =
      Required(host.script).events;
  host.reload.reset();
  host.frame = 5;
  CHECK(RunEvents(host).status == AnimationEventStatus::kDone);
  host.script.reset();
  CHECK(current.expired());
}

TEST_CASE("Native ignored operands do not impose serialized event strides",
          "[actors][actors-animation-events][native-sequence]") {
  FakeEventHost host;
  host.script = NativeScript(
      {{0, 41, {61, 255, 0, 255, 255, 255, 0}}, {0, 57, {4}}, {0, 0, {}}});
  CHECK(RunEvents(host).status == AnimationEventStatus::kDone);
  CHECK(host.calls == Calls{"lock 4 1"});
  CHECK(host.Offset() == 2);
  CHECK(host.problems.empty());
}

TEST_CASE("Native wait events resume without consuming their held cursor",
          "[actors][actors-animation-events][native-sequence]") {
  FakeEventHost host;
  host.script = NativeScript({{0, 55, {2}}, {0, 62, {}}, {0, 0, {}}});
  for (int wait = 2; wait > 0; --wait) {
    host.frame = 4;
    CHECK(RunEvents(host).status == AnimationEventStatus::kDone);
    CHECK(host.event_wait == wait);
    CHECK(host.Offset() == 0);
    CHECK(host.calls.empty());
  }
  host.frame = 4;
  CHECK(RunEvents(host).status == AnimationEventStatus::kDone);
  CHECK(host.calls == Calls{"fast 1"});
  CHECK(host.event_wait == 0);
}

TEST_CASE("Native impact searches read event frames without dispatch",
          "[actors][actors-animation-events][native-sequence]") {
  FakeEventHost host;
  host.script = NativeScript({{0, 61, {}}, {1024, 2, {}}, {1024, 0, {}}});
  host.animation_length = 2000;
  const auto result = RunEvents(host, AnimationEventMode::kFindImpact);
  CHECK(result.status == AnimationEventStatus::kDone);
  CHECK(result.value == 1024);
  CHECK(host.calls.empty());
  CHECK(host.Offset() == 1);
}

TEST_CASE("Terminating opcodes end the script in every mode",
          "[actors][actors-animation-events]") {
  for (const auto mode :
       {AnimationEventMode::kPlay, AnimationEventMode::kPresentation,
        AnimationEventMode::kUnwind, AnimationEventMode::kFindImpact}) {
    for (const std::uint8_t op : std::to_array<std::uint8_t>(
             {0, 3, 16, 18, 42, 45, 50, 65, 67, 0xFF})) {
      FakeEventHost host({{0, 61, {}}, {0, op, {}}, {0, 61, {}}, {0, 0, {}}});
      host.animation_length = 10;
      const auto run = RunEvents(host, mode);
      CHECK(run.status == AnimationEventStatus::kDone);
      CHECK(host.next_event_frame == actors::kNoEventFrame);
      CHECK(host.Offset() == 1);
      CHECK(host.problems.empty());
    }
  }
}

TEST_CASE("Event modes choose the events they dispatch",
          "[actors][actors-animation-events]") {
  const Events script{
      {0, 62, {}}, {0, 57, {4}}, {0, 36, {0x06, 0x05}}, {0, 0, {}}};
  CHECK(PlayedEvents(script) ==
        Calls{"fast 1", "lock 4 1", "move 5 3,0,0", "overridden"});
  CHECK(PlayedEvents(script, AnimationEventMode::kPresentation) ==
        Calls{"lock 4 1", "move 5 3,0,0", "overridden"});
  CHECK(PlayedEvents(script, AnimationEventMode::kUnwind) ==
        Calls{"move 5 -3,0,0", "overridden"});
  CHECK(PlayedEvents(script, AnimationEventMode::kFindImpact).empty());
}

TEST_CASE("Finding the impact returns its frame without playing it",
          "[actors][actors-animation-events]") {
  FakeEventHost host({{0, 61, {}}, {3, 2, {}}, {9, 62, {}}, {0, 0, {}}});
  host.animation_length = 20;
  const auto run = RunEvents(host, AnimationEventMode::kFindImpact);
  CHECK(run.status == AnimationEventStatus::kDone);
  CHECK(run.value == 3);
  CHECK(host.calls.empty());

  // An impact past the clip's length is not found.
  FakeEventHost short_clip({{0, 61, {}}, {3, 2, {}}, {9, 62, {}}, {0, 0, {}}});
  short_clip.animation_length = 2;
  CHECK(RunEvents(short_clip, AnimationEventMode::kFindImpact).value == 0);
}

TEST_CASE("Vertex events move by the packed delta and unwind in reverse",
          "[actors][actors-animation-events]") {
  // 0xFC07: vertex 7 and a delta of -2 in the top seven bits.
  const Events whole{{0, 39, {0xFC, 0x07, 4, 0xFF}}, {0, 0, {}}};
  CHECK(PlayedEvents(whole) == Calls{"move 7 -2,4,-1", "overridden"});
  CHECK(PlayedEvents(whole, AnimationEventMode::kUnwind) ==
        Calls{"move 7 2,-4,1", "overridden"});
  const Events components{
      {0, 37, {0x06, 0x05}}, {0, 38, {0x06, 0x05}}, {0, 0, {}}};
  CHECK(PlayedEvents(components) ==
        Calls{"move 5 0,3,0", "overridden", "move 5 0,0,3", "overridden"});
}

TEST_CASE("A vertex past the model skips its event and the run goes on",
          "[actors][actors-animation-events]") {
  FakeEventHost host({{0, 36, {0x06, 0x05}}, {0, 62, {}}, {0, 0, {}}});
  host.vertex_moves = false;
  const auto run = RunEvents(host);
  CHECK(run.status == AnimationEventStatus::kVertexOutOfRange);
  CHECK_FALSE(actors::StopsAnimationEvents(run.status));
  CHECK(host.calls == Calls{"move 5 3,0,0", "fast 1"});
  CHECK(host.problems ==
        std::vector<ReportedProblem>{
            {.status = AnimationEventStatus::kVertexOutOfRange, .op = 36}});
  CHECK(host.next_event_frame == actors::kNoEventFrame);
}

TEST_CASE("Wait events hold the frame for their count",
          "[actors][actors-animation-events]") {
  FakeEventHost host({{0, 55, {2}}, {0, 62, {}}, {0, 0, {}}});
  host.frame = 4;
  RunEvents(host);
  CHECK(host.event_wait == 2);
  CHECK(host.frame == 3);
  CHECK(host.Offset() == 0);
  CHECK(host.calls.empty());

  host.frame = 4;
  RunEvents(host);
  CHECK(host.event_wait == 1);
  CHECK(host.frame == 3);
  CHECK(host.calls.empty());
}

TEST_CASE("Wait events run on once their count is spent",
          "[actors][actors-animation-events]") {
  FakeEventHost host({{0, 55, {2}}, {0, 62, {}}, {0, 0, {}}});
  for (int frame = 0; frame < 2; ++frame) {
    host.frame = 4;
    RunEvents(host);
  }
  REQUIRE(host.event_wait == 1);
  host.frame = 4;
  RunEvents(host);
  CHECK(host.event_wait == 0);
  CHECK(host.frame == 4);
  CHECK(host.calls == Calls{"fast 1"});
}

TEST_CASE("Animation events play their clip and reload the script",
          "[actors][actors-animation-events]") {
  FakeEventHost host({{0, 62, {}}, {0, 21, {30}}});
  host.frame = 7;
  CHECK(RunEvents(host).status == AnimationEventStatus::kDone);
  CHECK(host.calls == Calls{"fast 1", "play 30/0", "flag 0"});
  CHECK(host.frame == 0);
  CHECK_FALSE(host.script);

  CHECK(PlayedEvents({{0, 22, {30, 6}}}) == Calls{"play 30/6", "flag 0"});
  CHECK(PlayedEvents({{0, 19, {5}}}) == Calls{"play 13/5"});
  CHECK(PlayedEvents({{0, 20, {5}}}) == Calls{"play 1/5"});
  CHECK(PlayedEvents({{0, 1, {}}}) == Calls{"init pose", "flag 1"});
}

TEST_CASE("Next and previous animation events step the animation id",
          "[actors][actors-animation-events]") {
  FakeEventHost next({{0, 24, {}}});
  next.animation_id = 99;
  RunEvents(next);
  CHECK(next.calls == Calls{"play 0/0"});
  FakeEventHost previous({{0, 23, {}}});
  RunEvents(previous);
  CHECK(previous.calls == Calls{"play 4/0"});
}

TEST_CASE("Impact events fall back to animation 1 from the reached frame",
          "[actors][actors-animation-events]") {
  // The first event's reached frame is 0 (#297).
  CHECK(PlayedEvents({{0, 2, {}}}) == Calls{"impact", "play 1/0"});

  FakeEventHost later({{0, 62, {}}, {6, 2, {}}});
  later.frame = 6;
  RunEvents(later);
  CHECK(later.calls == Calls{"fast 1", "impact", "play 1/6"});

  FakeEventHost queued({{0, 2, {}}, {0, 0, {}}});
  queued.impact_queued = true;
  RunEvents(queued);
  CHECK(queued.calls == Calls{"impact"});
}

TEST_CASE("Event 13 restarts the pose unless an advance was requested",
          "[actors][actors-animation-events]") {
  FakeEventHost busy({{0, 13, {}}, {0, 0, {}}});
  busy.effects_busy = true;
  RunEvents(busy);
  CHECK(busy.calls == Calls{"init pose", "flag 1"});

  FakeEventHost advanced({{0, 13, {}}, {0, 0, {}}});
  advanced.effects_busy = true;
  advanced.advance_requested = true;
  RunEvents(advanced);
  CHECK(advanced.calls == Calls{"clear advance"});
  CHECK_FALSE(advanced.advance_requested);

  CHECK(PlayedEvents({{0, 13, {}}, {0, 0, {}}}) == Calls{"clear advance"});
}

TEST_CASE("The reload budget stops a script that replays itself",
          "[actors][actors-animation-events]") {
  FakeEventHost looping({{0, 24, {}}});
  looping.reload = looping.script;
  looping.reload_frame = 0;
  const auto reloaded = RunEvents(looping);
  CHECK(reloaded.status == AnimationEventStatus::kReloadLimit);
  CHECK(actors::StopsAnimationEvents(reloaded.status));
  CHECK(looping.calls.size() ==
        static_cast<std::size_t>(actors::kAnimationEventReloadLimit) + 1);
  CHECK(looping.problems ==
        std::vector<ReportedProblem>{
            {.status = AnimationEventStatus::kReloadLimit, .op = 24}});
  CHECK(looping.next_event_frame == actors::kNoEventFrame);
}

namespace {
// Runs `host` to a stop that reports `status` once for opcode `op`.
void ExpectStop(FakeEventHost& host, AnimationEventStatus status,
                std::uint8_t op) {
  CHECK(RunEvents(host).status == status);
  CHECK(actors::StopsAnimationEvents(status));
  CHECK(host.problems ==
        std::vector<ReportedProblem>{{.status = status, .op = op}});
  CHECK(host.next_event_frame == actors::kNoEventFrame);
}
}  // namespace

TEST_CASE("Native event cursors and operands refuse invalid reads",
          "[actors][actors-animation-events][native-sequence][bounds]") {
  FakeEventHost host;
  std::uint8_t op = 0;
  Calls calls;
  SECTION("missing owner") {
    host.script = actors::NativeEventCursor{.events = {}};
  }
  SECTION("empty script") { host.script = NativeScript({}); }
  SECTION("out-of-range cursor") {
    host.script = NativeScript({{0, 0, {}}}, 9);
  }
  SECTION("short operands") {
    host.script = NativeScript({{0, 36, {6}}, {0, 0, {}}});
    op = 36;
  }
  SECTION("missing next event") {
    host.script = NativeScript({{0, 61, {}}});
    op = 61;
    calls = {"fast 0"};
  }
  ExpectStop(host, AnimationEventStatus::kScriptOverrun, op);
  CHECK(host.calls == calls);
}

TEST_CASE("Native event scripts retain reload and dispatch budgets",
          "[actors][actors-animation-events][native-sequence][bounds]") {
  FakeEventHost host;
  SECTION("reload budget") {
    host.script = NativeScript({{0, 24, {}}, {0, 0, {}}});
    host.reload = host.script;
    host.reload_frame = 0;
    ExpectStop(host, AnimationEventStatus::kReloadLimit, 24);
  }
  SECTION("dispatch budget") {
    std::vector<VS::Content::SeqEvent> events(
        actors::kAnimationEventDispatchLimit + 10, {0, 40, {}});
    events.push_back({0, 0, {}});
    host.script = NativeScript(std::move(events));
    ExpectStop(host, AnimationEventStatus::kDispatchLimit, 0);
    CHECK(host.Offset() ==
          static_cast<std::size_t>(actors::kAnimationEventDispatchLimit));
  }
}

TEST_CASE("A pose without a script stops the run",
          "[actors][actors-animation-events]") {
  FakeEventHost no_script;
  ExpectStop(no_script, AnimationEventStatus::kNoScript, 0);
}

TEST_CASE("Native event restarts unwind the bound clip from its first event",
          "[actors][actors-animation-events][native-sequence]") {
  const EventTables tables;
  FakeEventHost host({{0, 62, {}}, {0, 0, {}}});
  host.animation_length = 10;
  const auto start = NativeScript(
      {{3, 36, {0x06, 0x05}}, {7, 39, {0xFC, 0x07, 4, 0xFF}}, {0, 0, {}}});
  const auto run =
      actors::RestartNativeAnimationEvents(host, tables.View(), start);
  CHECK(run.status == AnimationEventStatus::kDone);
  CHECK(host.calls ==
        Calls{"move 5 -3,0,0", "overridden", "move 7 2,-4,1", "overridden"});
  CHECK(host.next_event_frame == actors::kNoEventFrame);
  CHECK(host.problems.empty());

  FakeEventHost empty;
  empty.next_event_frame = 9;
  CHECK(actors::RestartNativeAnimationEvents(empty, tables.View(), {}).status ==
        AnimationEventStatus::kNoScript);
  CHECK(actors::RestartNativeAnimationEvents(empty, tables.View(),
                                             NativeScript({}))
            .status == AnimationEventStatus::kNoScript);
  CHECK(empty.calls.empty());
  CHECK(empty.next_event_frame == 9);
  CHECK_FALSE(empty.script.has_value());
}

TEST_CASE("Sound pairs pick the drawn weapon's sound below the height limit",
          "[actors][actors-animation-events]") {
  const auto play_pair = [](std::uint8_t sound, bool drawn, std::uint8_t model,
                            std::int16_t height) {
    FakeEventHost host({{0, 4, {sound}}, {0, 0, {}}});
    host.weapon_drawn = drawn;
    host.sequence_model = model;
    host.motion.position.y = height;
    const auto run = RunEvents(host);
    return std::pair{run.status, host.calls};
  };
  CHECK(play_pair(0x58, true, 3, 0).second == Calls{"pair 51"});
  CHECK(play_pair(0x58, false, 3, 0).second == Calls{"pair 48"});
  CHECK(play_pair(0x58, true, 0, 0).second == Calls{"pair 48"});
  CHECK(play_pair(9, true, 3, 0).second == Calls{"pair 9"});
  CHECK(play_pair(9, true, 3, 3000).second.empty());

  const auto [status, calls] = play_pair(0x58, true, 12, 0);
  CHECK(status == AnimationEventStatus::kSoundOutOfRange);
  CHECK(calls.empty());
}

TEST_CASE("Shadow points blend the radius and level the short way round",
          "[actors][actors-animation-events]") {
  FakeEventHost point({{0, 60, {1}}, {0, 0, {}}});
  point.shadow = {
      .level = 4000, .radius_expand_rate = 100, .radius_shrink_rate = 50};
  CHECK(RunEvents(point).status == AnimationEventStatus::kDone);
  CHECK(point.shadow.radius_expand_rate == 300);
  CHECK(point.shadow.radius_shrink_rate == 200);
  // 100 lies 196 past 4000 the short way round.
  CHECK(point.shadow.level_delta == 196);
  CHECK(point.shadow.level == 100);

  FakeEventHost missing({{0, 60, {8}}, {0, 0, {}}});
  missing.shadow = point.shadow;
  CHECK(RunEvents(missing).status == AnimationEventStatus::kPointOutOfRange);
  CHECK(missing.shadow == point.shadow);
}

TEST_CASE("Shadow level events blend over their frames",
          "[actors][actors-animation-events]") {
  FakeEventHost blending({{0, 54, {0x00, 0x64, 5}}, {0, 0, {}}});
  blending.shadow.level = 4000;
  RunEvents(blending);
  CHECK(blending.shadow.level == 4000);
  CHECK(blending.shadow.level_delta == 196);
  CHECK(blending.shadow.level_frames == 5);
}

TEST_CASE("Action events finish the action and reset movement",
          "[actors][actors-animation-events]") {
  FakeEventHost companion({{0, 58, {}}, {0, 0, {}}});
  companion.companion_slot = 2;
  companion.companion_found = false;
  CHECK(RunEvents(companion).status == AnimationEventStatus::kNoCompanion);
  CHECK(companion.motion.action_animation_state == 2);
  CHECK(companion.calls == Calls{"finish companion 2"});

  FakeEventHost leader({{0, 58, {}}, {0, 0, {}}});
  leader.companion_slot = 1;
  RunEvents(leader);
  CHECK(leader.calls.empty());

  FakeEventHost moving({{0, 59, {}}, {0, 0, {}}});
  moving.motion.movement_pending = true;
  moving.motion.locomotion_state = 1;
  RunEvents(moving);
  CHECK(moving.motion.root_motion.y == 3);
  CHECK(moving.motion.movement_mode == 3);
  CHECK(moving.motion.locomotion_state == 0);
  CHECK_FALSE(moving.motion.movement_pending);
}
