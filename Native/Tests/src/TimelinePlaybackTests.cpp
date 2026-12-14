#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include "Audio/SoundBanks.hpp"
#include "Battle/CombatActionSession.hpp"
#include "Content/DataStore.hpp"
#include "Content/EffectPackage.hpp"
#include "Content/EffectPackageLoading.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Effects/EffectInstancesLive.hpp"
#include "Effects/Package.hpp"
#include "Effects/Runtime.hpp"
#include "Effects/SpawnRequest.hpp"
#include "Effects/Timeline.hpp"
#include "Effects/TimelineCommands.hpp"
#include "Effects/TimelinePlayback.hpp"
#include "Effects/TimelinePlaybackLive.hpp"
#include "Effects/Transforms.hpp"

namespace {
namespace fx = VS::Effects;
namespace content = VS::Content;
namespace Memory = VS::Core::Memory;
using fx::TimelineTrackKind;
using fx::TrackStep;

fx::CommandEndpoint Actor(std::uint8_t actor) {
  return {.type = fx::kActorPartEndpoint, .actor = actor, .point = {}};
}

fx::CommandEndpoint RoomPoint(std::uint8_t actor) {
  return {.type = fx::kRoomPointEndpoint, .actor = actor, .point = {}};
}

struct WorldSfx {
  std::int32_t group{};
  std::uint16_t effect{};
  fx::SoundPoint point{};

  friend bool operator==(const WorldSfx&, const WorldSfx&) = default;
};

// Records everything the tracks play.
class RecordingPlaybackHost final : public fx::TimelinePlaybackHost {
 public:
  bool FrameHeld() override { return held; }
  void SampleCurves(std::int16_t curve_frame) override {
    sampled.push_back(curve_frame);
  }
  void EmitParticles(const fx::ParticleEmission& emission) override {
    emitted.push_back(emission);
  }
  void PlayStream(std::int32_t handle) override { streams.push_back(handle); }
  void PlaySfx(std::int32_t group, std::uint16_t effect) override {
    sfx.emplace_back(group, effect);
  }
  std::optional<fx::Translation> TransformTranslation(
      std::uint8_t transform) override {
    queried_transforms.push_back(transform);
    return translation;
  }
  void PlayWorldSfx(std::int32_t group, std::uint16_t effect,
                    const fx::SoundPoint& point) override {
    world_sfx.push_back({group, effect, point});
  }
  void AttachRenderer(std::uint8_t renderer, std::int32_t parameters) override {
    renderers.emplace_back(renderer, parameters);
  }
  void Vibrate(std::uint8_t pattern) override { patterns.push_back(pattern); }
  void ShakeCamera(const fx::ShakeChannels& channels) override {
    shakes.push_back(channels);
  }
  bool SpawnChild(std::size_t target,
                  std::optional<std::uint8_t> actor) override {
    children.emplace_back(target, actor);
    return spawns;
  }

  bool held = false;
  bool spawns = true;
  std::optional<fx::Translation> translation;
  std::vector<std::int16_t> sampled;
  std::vector<fx::ParticleEmission> emitted;
  std::vector<std::int32_t> streams;
  std::vector<std::pair<std::int32_t, std::uint16_t>> sfx;
  std::vector<std::uint8_t> queried_transforms;
  std::vector<WorldSfx> world_sfx;
  std::vector<std::pair<std::uint8_t, std::int32_t>> renderers;
  std::vector<std::uint8_t> patterns;
  std::vector<fx::ShakeChannels> shakes;
  std::vector<std::pair<std::size_t, std::optional<std::uint8_t>>> children;
};

// A timeline of `kinds`, each tick keeping its track unless `finished`.
class RecordingRunner final : public fx::TimelineRunner {
 public:
  RecordingRunner(std::vector<std::uint8_t> kinds, std::uint8_t flags)
      : kinds_(std::move(kinds)), flags_(flags) {}

  std::uint8_t Flags() override { return flags_; }
  std::uint8_t KindOf(std::size_t track) override { return kinds_.at(track); }
  bool Tick(std::size_t track, TimelineTrackKind kind,
            bool all_targets) override {
    ticked.emplace_back(track, kind, all_targets);
    return std::ranges::find(finished, track) == finished.end();
  }
  void UnknownKind(std::size_t track, std::uint8_t kind) override {
    unknown.emplace_back(track, kind);
  }

  std::vector<std::size_t> finished;
  std::vector<std::tuple<std::size_t, TimelineTrackKind, bool>> ticked;
  std::vector<std::pair<std::size_t, std::uint8_t>> unknown;

 private:
  std::vector<std::uint8_t> kinds_;
  std::uint8_t flags_;
};

// A typed timeline whose tracks have `shapes`.
class RecordingLoadHost final : public fx::TimelineLoadHost {
 public:
  explicit RecordingLoadHost(std::vector<fx::TimelineTrackShape> shapes)
      : shapes_(std::move(shapes)) {}

  fx::TimelineTrackShape TrackShape(std::size_t track) override {
    return shapes_.at(track);
  }
  void StartTrack(std::size_t track,
                  const fx::TimelineTrackStart& start) override {
    started.emplace_back(track, start.shape);
    starts.push_back(start);
  }

  std::vector<std::pair<std::size_t, fx::TimelineTrackShape>> started;
  std::vector<fx::TimelineTrackStart> starts;

 private:
  std::vector<fx::TimelineTrackShape> shapes_;
};

constexpr content::EffectChildKey ChildKey(std::uint8_t delay) {
  return {.actors = {10, 11, 12, 13, 14, 15},
          .final_actor = 20,
          .frame = 2,
          .delay = delay};
}

// Restores the effect package pointer after a test.
class PackageScope {
 public:
  explicit PackageScope(fx::LiveEffectPackage* package) : saved_(fx::package) {
    fx::package = package;
  }
  ~PackageScope() { fx::package = saved_; }
  PackageScope(const PackageScope&) = delete;
  PackageScope& operator=(const PackageScope&) = delete;
  PackageScope(PackageScope&&) = delete;
  PackageScope& operator=(PackageScope&&) = delete;

 private:
  fx::LiveEffectPackage* saved_;
};

// Timeline 0 holds a child track, whose key starts on frame `child_frame`,
// and a sound track of two keys due on frames 5 and 6 that play the
// package's (absent) stream. Timeline 1 holds a particle track and a sound
// track of more keys than a header counts.
std::vector<content::EffectTimeline> TwoTimelines(
    std::uint8_t child_frame = 0xFF) {
  constexpr std::size_t kUncountedKeys = 256;
  constexpr content::EffectSoundKey kStream{
      .source = content::EffectSoundSource::kPackage};
  content::EffectSoundTrack sounds{.keys = {kStream, kStream}};
  sounds.keys[0].due = 5;
  sounds.keys[1].due = 6;
  std::vector<content::EffectTimeline> timelines(2);
  timelines[0].tracks = {
      content::EffectChildTrack{.key = {.frame = child_frame}},
      std::move(sounds)};
  timelines[1].tracks = {
      content::EffectParticleTrack{.keys = {{.due = 1, .duration = 1}}},
      content::EffectSoundTrack{
          .keys = std::vector<content::EffectSoundKey>(kUncountedKeys)}};
  return timelines;
}

// A track running `definition` on its first key.
fx::LiveTimelineTrack TrackOver(const content::EffectTrack& definition) {
  const fx::TimelineTrackShape shape =
      fx::TimelineTrackShapeOf(definition).value_or(fx::TimelineTrackShape{});
  fx::LiveTimelineTrack track{};
  track.definition = &definition;
  track.header.kind = shape.kind;
  track.header.key_count = shape.key_count;
  return track;
}

// A live heap and the action package, current, bound to `timelines`; the
// package pointers are restored afterwards.
class LiveTimelinePackage {
 public:
  explicit LiveTimelinePackage(
      std::vector<content::EffectTimeline> timelines = TwoTimelines())
      : timelines_(std::move(timelines)) {
    fx::actionPackage = {};
    fx::package = &fx::actionPackage;
    fx::actionPackage.timelines = timelines_;
    fx::actionPackage.request = &request_;
  }
  ~LiveTimelinePackage() {
    while (fx::primaryInstances != nullptr) {
      fx::LiveDestroyPrimaryEffectInstance(fx::primaryInstances);
    }
    fx::primaryInstances = saved_instances_;
    if (instance.context.timeline != nullptr) {
      Memory::FreeLiveFromHighEnd(instance.context.timeline);
    }
    fx::actionPackage = saved_action_;
    fx::package = saved_package_;
  }
  LiveTimelinePackage(const LiveTimelinePackage&) = delete;
  LiveTimelinePackage& operator=(const LiveTimelinePackage&) = delete;
  LiveTimelinePackage(LiveTimelinePackage&&) = delete;
  LiveTimelinePackage& operator=(LiveTimelinePackage&&) = delete;

  // Loads timeline 0 into `instance`.
  fx::LiveEffectTimeline& Load() {
    fx::LiveLoadEffectTimeline(&instance, 0, 0);
    REQUIRE(instance.context.timeline != nullptr);
    return *instance.context.timeline;
  }
  // The bound typed timelines.
  [[nodiscard]] const std::vector<content::EffectTimeline>& Definitions()
      const {
    return timelines_;
  }

  fx::LiveEffectInstance instance{};

 private:
  alignas(Memory::kHeapUnitBytes)
      std::array<std::byte, Memory::kHeapUnitBytes * 512> arena_{};
  Memory::ScopedLiveGameHeap heap_{arena_};
  fx::LiveEffectPackage saved_action_ = fx::actionPackage;
  fx::LiveEffectPackage* saved_package_ = fx::package;
  fx::LiveEffectInstance* saved_instances_ =
      std::exchange(fx::primaryInstances, nullptr);
  VS::Effects::LiveActionEffectRequest request_{};
  std::vector<content::EffectTimeline> timelines_;
};

// The converted effect packages' timelines: those read and those the live
// loader loaded.
struct PackageTimelines {
  std::size_t packages{};
  std::size_t timelines{};
  std::size_t tracks{};
  std::array<std::size_t, 16> kinds{};
  std::size_t loaded_timelines{};
  std::size_t loaded_tracks{};
};

// The converted effect packages (effects/*.json); skips the test without the
// extracted data.
content::SharedEffectPackages ExtractedEffectPackages() {
  const std::filesystem::path root = "Native\\data";
  if (!std::filesystem::exists(root / content::DataStore::ManifestName)) {
    SKIP("Extracted Native data is unavailable");
  }
  REQUIRE(content::DataStore::OpenShared(root));
  const content::DataStore* store = content::DataStore::Get();
  REQUIRE(store != nullptr);
  const auto required = store->RequireConversions();
  INFO((required ? std::string{} : required.error()));
  REQUIRE(required.has_value());
  auto packages = content::LoadEffectPackages(*store);
  INFO((packages ? std::string{} : packages.error()));
  REQUIRE(packages.has_value());
  return packages.value_or(nullptr);
}

// Counts `timelines`' tracks by kind and loads each timeline through the live
// loader, bound alone in a package of its own.
void LoadTimelines(const std::vector<content::EffectTimeline>& timelines,
                   PackageTimelines& found) {
  for (const content::EffectTimeline& timeline : timelines) {
    ++found.timelines;
    for (const content::EffectTrack& track : timeline.tracks) {
      ++found.tracks;
      const auto shape = fx::TimelineTrackShapeOf(track);
      CHECK(shape.has_value());
      const std::uint8_t kind = shape.value_or(fx::TimelineTrackShape{}).kind;
      if (kind < found.kinds.size()) ++found.kinds.at(kind);
    }
  }
  LiveTimelinePackage live(timelines);
  for (std::size_t index = 0; index < timelines.size(); ++index) {
    if (live.instance.context.timeline != nullptr) {
      Memory::FreeLiveFromHighEnd(live.instance.context.timeline);
      live.instance.context.timeline = nullptr;
    }
    fx::LiveLoadEffectTimeline(&live.instance, static_cast<int>(index), 0);
    const fx::LiveEffectTimeline* timeline = live.instance.context.timeline;
    if (timeline == nullptr) continue;
    ++found.loaded_timelines;
    found.loaded_tracks += timeline->track_count;
  }
}

// Reads and loads the timelines of each converted package.
PackageTimelines ExtractedPackageTimelines() {
  PackageTimelines found;
  const content::SharedEffectPackages packages = ExtractedEffectPackages();
  REQUIRE(packages != nullptr);
  for (const content::EffectDocument& effect : packages->Effects()) {
    if (!effect.package.timelines) continue;
    ++found.packages;
    LoadTimelines(*effect.package.timelines, found);
  }
  return found;
}

// Due on frame 5: emitter 0x15, transparency 0x2A, variant 3.
constexpr content::EffectParticleKey kParticleKey{
    .due = 5,
    .variant = 3,
    .particle = 0x15,
    .transparency = 0x2A,
};
// Sound 0x123 of the shared bank, centred, due on frame 7.
constexpr content::EffectSoundKey kSoundKey{.due = 7, .sound = 0x123};
// Due on frame 3: pattern 0x1A.
constexpr content::EffectVibrationKey kVibrationKey{.due = 3, .pattern = 0x1A};
using Audience = content::EffectVibrationAudience;

// Whether the vibration key for `audience` vibrates its pattern on its due
// frame.
bool Vibrates(Audience audience, const fx::VibrationEndpoints& endpoints) {
  RecordingPlaybackHost host;
  content::EffectVibrationKey key = kVibrationKey;
  key.audience = audience;
  CHECK(fx::TickVibrationTrack(key, 3, endpoints, host) == TrackStep::kNextKey);
  return host.patterns == std::vector<std::uint8_t>{0x1A};
}
}  // namespace

TEST_CASE("Timeline track kinds exclude the kinds without a tick",
          "[timeline-playback]") {
  CHECK(fx::TimelineTrackKindOf(1) == TimelineTrackKind::kParticleEmission);
  CHECK(fx::TimelineTrackKindOf(10) == TimelineTrackKind::kBackgroundColour);
  CHECK(fx::TimelineTrackKindOf(12) == TimelineTrackKind::kActionControl);
  CHECK(fx::TimelineTrackKindOf(13) == TimelineTrackKind::kCameraShake);
  for (const std::uint8_t kind : std::array<std::uint8_t, 4>{0, 11, 14, 255}) {
    CHECK_FALSE(fx::TimelineTrackKindOf(kind).has_value());
  }
}

TEST_CASE("Particle tracks emit from their due frame", "[timeline-playback]") {
  CHECK(
      fx::ParticleEmissionOf(kParticleKey) ==
      fx::ParticleEmission{.event = 0x15, .transparency = 0x2A, .variant = 3});
  RecordingPlaybackHost host;
  fx::TrackTimers timers{.curve_frame = 0, .key_timer = 2};

  CHECK(fx::TickParticleEmissionTrack(kParticleKey, 4, timers, host) ==
        TrackStep::kContinue);
  CHECK(host.sampled.empty());
  CHECK(fx::TickParticleEmissionTrack(kParticleKey, 5, timers, host) ==
        TrackStep::kContinue);
  CHECK(timers == fx::TrackTimers{.curve_frame = 1, .key_timer = 1});
  CHECK(host.sampled == std::vector<std::int16_t>{0});
  CHECK(host.emitted.size() == 1);
}

TEST_CASE("Particle tracks keep their key on held frames until it ends",
          "[timeline-playback]") {
  RecordingPlaybackHost host;
  fx::TrackTimers timers{.curve_frame = 1, .key_timer = 1};
  host.held = true;
  CHECK(fx::TickParticleEmissionTrack(kParticleKey, 9, timers, host) ==
        TrackStep::kContinue);
  CHECK(timers == fx::TrackTimers{.curve_frame = 2, .key_timer = 1});
  host.held = false;
  CHECK(fx::TickParticleEmissionTrack(kParticleKey, 9, timers, host) ==
        TrackStep::kNextKey);
  CHECK(timers == fx::TrackTimers{.curve_frame = 0, .key_timer = 0});
  CHECK(host.sampled == std::vector<std::int16_t>{1, 2});
  CHECK(host.emitted.size() == 2);
}

TEST_CASE("Sound tracks play bank and stream sounds when due",
          "[timeline-playback]") {
  RecordingPlaybackHost host;
  CHECK(fx::TickSoundTrack(kSoundKey, 6, 0, host) == TrackStep::kContinue);
  CHECK(fx::TickSoundTrack(kSoundKey, 7, 0, host) == TrackStep::kNextKey);
  // Any source but the shared bank and the stream plays from the room bank.
  content::EffectSoundKey unnamed = kSoundKey;
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  unnamed.source = static_cast<content::EffectSoundSource>(3);
  CHECK(fx::TickSoundTrack(unnamed, 7, 0, host) == TrackStep::kNextKey);
  CHECK(host.sfx == std::vector<std::pair<std::int32_t, std::uint16_t>>{
                        {VS::Audio::kSharedEffectTags, 0x123},
                        {VS::Audio::kRoomSfxBankEffectTags, 0x123}});

  constexpr content::EffectSoundKey kStream{
      .due = 7, .source = content::EffectSoundSource::kPackage};
  CHECK(fx::TickSoundTrack(kStream, 7, 0, host) == TrackStep::kNextKey);
  CHECK(fx::TickSoundTrack(kStream, 7, 9, host) == TrackStep::kNextKey);
  CHECK(host.streams == std::vector<std::int32_t>{9});
}

TEST_CASE("Sound tracks play positioned sounds at their transform",
          "[timeline-playback]") {
  constexpr content::EffectSoundKey kPositioned{
      .due = 7,
      .sound = 0x123,
      .source = content::EffectSoundSource::kRoom,
      .position = content::EffectSoundPosition::kTransform,
      .transform = 3};
  RecordingPlaybackHost host;
  host.translation = fx::Translation{.x = 0x12345, .y = -2, .z = 0x7FFF0001};
  CHECK(fx::TickSoundTrack(kPositioned, 7, 0, host) == TrackStep::kNextKey);
  CHECK(host.world_sfx ==
        std::vector<WorldSfx>{{VS::Audio::kRoomSfxBankEffectTags,
                               0x123,
                               {.x = 0x2345, .y = -2, .z = 1}}});
  // A refused transform plays nothing but still moves to the next key.
  host.translation.reset();
  CHECK(fx::TickSoundTrack(kPositioned, 7, 0, host) == TrackStep::kNextKey);
  CHECK(host.world_sfx.size() == 1);
  CHECK(host.queried_transforms == std::vector<std::uint8_t>{3, 3});
}

TEST_CASE("Child tracks spawn a child per action target from their frame",
          "[timeline-playback]") {
  constexpr content::EffectChildKey kKey = ChildKey(0);
  const std::array<fx::ChildTarget, 3> targets{
      fx::ChildTarget{.type = fx::kActorPartEndpoint, .event_actor_slot = 2},
      fx::ChildTarget{.type = fx::kRoomPointEndpoint, .event_actor_slot = 5},
      fx::ChildTarget{.type = fx::kActorPartEndpoint, .event_actor_slot = 9}};
  RecordingPlaybackHost host;
  fx::ChildTrackState state{};

  CHECK(fx::TickChildEffectTrack(kKey, 1, targets, state, host) ==
        TrackStep::kContinue);
  CHECK(host.children.empty());
  CHECK(fx::TickChildEffectTrack(kKey, 2, targets, state, host) ==
        TrackStep::kContinue);
  // Room points take the first actor; a slot past the key leaves the
  // register unset.
  using Spawned = std::pair<std::size_t, std::optional<std::uint8_t>>;
  CHECK(host.children == std::vector<Spawned>{{0, std::uint8_t{12}},
                                              {1, std::uint8_t{10}},
                                              {2, std::nullopt}});
  CHECK(state == fx::ChildTrackState{.delay = 0, .index = 3, .child_count = 3});
}

TEST_CASE("Child tracks start the final child once the others finish",
          "[timeline-playback]") {
  constexpr content::EffectChildKey kKey = ChildKey(0);
  const std::array<fx::ChildTarget, 3> targets{};
  RecordingPlaybackHost host;
  fx::ChildTrackState state{.delay = 0, .index = 3, .child_count = 3};

  CHECK(fx::TickChildEffectTrack(kKey, 3, targets, state, host) ==
        TrackStep::kContinue);
  CHECK(host.children.empty());
  state.child_count = 0;
  CHECK(fx::TickChildEffectTrack(kKey, 3, targets, state, host) ==
        TrackStep::kContinue);
  using Spawned = std::pair<std::size_t, std::optional<std::uint8_t>>;
  CHECK(host.children == std::vector<Spawned>{{0, std::uint8_t{20}}});
  CHECK(state == fx::ChildTrackState{.delay = 0, .index = 4, .child_count = 1});
  CHECK(fx::TickChildEffectTrack(kKey, 3, targets, state, host) ==
        TrackStep::kEnd);
  state.index = -1;
  CHECK(fx::TickChildEffectTrack(kKey, 3, targets, state, host) ==
        TrackStep::kEnd);
}

TEST_CASE("Child tracks space their children and count only spawned ones",
          "[timeline-playback]") {
  constexpr content::EffectChildKey kKey = ChildKey(2);
  const std::array<fx::ChildTarget, 2> targets{};
  RecordingPlaybackHost host;
  host.spawns = false;
  fx::ChildTrackState state{};

  CHECK(fx::TickChildEffectTrack(kKey, 2, targets, state, host) ==
        TrackStep::kContinue);
  CHECK(state == fx::ChildTrackState{.delay = 1, .index = 1, .child_count = 0});
  CHECK(fx::TickChildEffectTrack(kKey, 2, targets, state, host) ==
        TrackStep::kContinue);
  CHECK(host.children.size() == 1);
  CHECK(fx::TickChildEffectTrack(kKey, 2, targets, state, host) ==
        TrackStep::kContinue);
  CHECK(state == fx::ChildTrackState{.delay = 0, .index = 2, .child_count = 0});
  // Without targets the final child starts at once.
  fx::ChildTrackState alone{};
  host.spawns = true;
  CHECK(fx::TickChildEffectTrack(kKey, 2, {}, alone, host) ==
        TrackStep::kContinue);
  CHECK(alone == fx::ChildTrackState{.delay = 0, .index = 1, .child_count = 1});
}

TEST_CASE("Child keys name event actors only inside the key",
          "[timeline-playback]") {
  constexpr content::EffectChildKey kKey = ChildKey(3);
  CHECK(fx::EventActorOf(kKey, 0) == 10);
  CHECK(fx::EventActorOf(kKey, 5) == 15);
  CHECK(fx::EventActorOf(kKey, 6) == 20);
  CHECK(fx::EventActorOf(kKey, 7) == 2);
  CHECK(fx::EventActorOf(kKey, 8) == 3);
  CHECK_FALSE(fx::EventActorOf(kKey, 9).has_value());
  CHECK_FALSE(fx::EventActorOf(kKey, 255).has_value());
}

TEST_CASE("Renderer tracks hand their renderer its parameter when due",
          "[timeline-playback]") {
  constexpr content::EffectRendererKey kKey{
      .due = 4, .renderer = 5, .parameter = 0xBEEF40FFU};
  RecordingPlaybackHost host;
  CHECK(fx::TickRendererTrack(kKey, 3, host) == TrackStep::kContinue);
  CHECK(fx::TickRendererTrack(kKey, 4, host) == TrackStep::kNextKey);
  CHECK(host.renderers == std::vector<std::pair<std::uint8_t, std::int32_t>>{
                              {5, static_cast<std::int32_t>(0xBEEF40FFU)}});
}

namespace {
// Frame 600 does not fit the original's nine-bit due field, which would have
// read it as frame 88.
constexpr std::uint16_t kLateDue = 600;
constexpr std::int16_t kNineBitDue = 88;
}  // namespace

TEST_CASE("Typed keys fire on due frames past the original's nine bits",
          "[timeline-playback]") {
  constexpr content::EffectRendererKey kKey{.due = kLateDue, .renderer = 5};
  RecordingPlaybackHost host;
  CHECK(fx::TickRendererTrack(kKey, kNineBitDue, host) == TrackStep::kContinue);
  CHECK(fx::TickRendererTrack(kKey, kLateDue - 1, host) ==
        TrackStep::kContinue);
  CHECK(host.renderers.empty());
  CHECK(fx::TickRendererTrack(kKey, kLateDue, host) == TrackStep::kNextKey);
  CHECK(host.renderers ==
        std::vector<std::pair<std::uint8_t, std::int32_t>>{{5, 0}});
}

TEST_CASE("Live timelines move past a key due past the original's nine bits",
          "[timeline-playback]") {
  constexpr auto kStream = content::EffectSoundSource::kPackage;
  content::EffectSoundTrack sounds{
      .keys = {{.due = kLateDue, .source = kStream},
               {.due = kLateDue + 1, .source = kStream}}};
  std::vector<content::EffectTimeline> timelines(1);
  timelines[0].tracks = {std::move(sounds)};
  LiveTimelinePackage live(std::move(timelines));
  const fx::LiveEffectTimeline& timeline = live.Load();
  for (int frame = 0; frame < kLateDue; ++frame) {
    fx::LiveTickEffectTimeline(&live.instance, 0);
  }
  CHECK(timeline.frame == kLateDue);
  CHECK(timeline.Tracks()[0].key_index == 0);
  fx::LiveTickEffectTimeline(&live.instance, 0);
  CHECK(timeline.Tracks()[0].key_index == 1);
  CHECK(timeline.active_tracks == 1);
}

TEST_CASE("Vibration tracks vibrate for everyone or a player endpoint",
          "[timeline-playback]") {
  RecordingPlaybackHost host;
  CHECK(fx::TickVibrationTrack(kVibrationKey, 2, {}, host) ==
        TrackStep::kContinue);
  CHECK(host.patterns.empty());
  CHECK(Vibrates(Audience::kAll, {}));
  CHECK(Vibrates(Audience::kSourceIsPlayer, {.source = Actor(0)}));
  CHECK_FALSE(Vibrates(Audience::kSourceIsPlayer, {.source = Actor(1)}));
  CHECK_FALSE(Vibrates(Audience::kSourceIsPlayer, {.source = RoomPoint(0)}));
  CHECK(Vibrates(Audience::kTargetIsPlayer, {.target = Actor(0)}));
  CHECK_FALSE(Vibrates(Audience::kTargetIsPlayer,
                       {.source = Actor(0), .target = Actor(2)}));
}

TEST_CASE("Vibration tracks vibrate when any action target is the player",
          "[timeline-playback]") {
  const std::array<fx::CommandEndpoint, 3> with_player{Actor(4), RoomPoint(0),
                                                       Actor(0)};
  const std::array<fx::CommandEndpoint, 2> without_player{Actor(4),
                                                          RoomPoint(0)};
  CHECK(
      Vibrates(Audience::kAnyTargetIsPlayer, {.action_targets = with_player}));
  CHECK_FALSE(Vibrates(Audience::kAnyTargetIsPlayer,
                       {.source = Actor(0), .action_targets = without_player}));
}

TEST_CASE("Camera shake tracks start the first key's channels once",
          "[timeline-playback]") {
  constexpr content::EffectShakeKey kFirst{.due = 2,
                                           .channels = 5,
                                           .curve = 0x11,
                                           .amplitude = 0x22,
                                           .step_uses_curve = true,
                                           .step = 0x33,
                                           .random_uses_curve = false,
                                           .random = 0x44};
  constexpr fx::ShakeChannels kShake{.mask = 5,
                                     .shape = 0x11,
                                     .amplitude = 0x22,
                                     .step_uses_curve = true,
                                     .step = 0x33,
                                     .random_uses_curve = false,
                                     .random = 0x44};
  CHECK(fx::ShakeChannelsOf(kFirst) == kShake);

  // The current key's channels are not the ones started.
  constexpr content::EffectShakeKey kKey{.due = 6, .channels = 0xF};
  RecordingPlaybackHost host;
  std::int16_t timer = 2;
  CHECK(fx::TickCameraShakeTrack(kKey, kFirst, 5, timer, host) ==
        TrackStep::kContinue);
  CHECK(timer == 2);
  CHECK(fx::TickCameraShakeTrack(kKey, kFirst, 6, timer, host) ==
        TrackStep::kContinue);
  CHECK(timer == 1);
  CHECK(fx::TickCameraShakeTrack(kKey, kFirst, 7, timer, host) ==
        TrackStep::kNextKey);
  CHECK(timer == 0);
  CHECK(host.shakes == std::vector<fx::ShakeChannels>{kShake});
}

TEST_CASE("The dispatcher ticks active tracks and retires finished ones",
          "[timeline-playback]") {
  RecordingRunner runner({1, 7, 3, 11}, fx::kTimelineHasChildTracks);
  runner.finished = {1};
  fx::TimelineProgress progress{
      .track_count = 4, .frame = 7, .active_tracks = 0b1011};
  fx::TickEffectTimeline(progress, runner);
  CHECK(progress == fx::TimelineProgress{
                        .track_count = 4, .frame = 8, .active_tracks = 0b0001});
  using Ticked = std::tuple<std::size_t, TimelineTrackKind, bool>;
  CHECK(runner.ticked ==
        std::vector<Ticked>{{0, TimelineTrackKind::kParticleEmission, false},
                            {1, TimelineTrackKind::kTargetActorColour, true}});
  CHECK(runner.unknown ==
        std::vector<std::pair<std::size_t, std::uint8_t>>{{3, 11}});

  RecordingRunner held({7}, fx::kTimelineFrameHeld);
  fx::TimelineProgress paused{
      .track_count = 1, .frame = -1, .active_tracks = 1};
  fx::TickEffectTimeline(paused, held);
  CHECK(paused.frame == -1);
  CHECK(held.ticked ==
        std::vector<Ticked>{{0, TimelineTrackKind::kTargetActorColour, false}});
}

TEST_CASE("Tracks from the 33rd share the first tracks' activity bits",
          "[timeline-playback]") {
  RecordingRunner runner(std::vector<std::uint8_t>(33, 1), 0);
  fx::TimelineProgress progress{
      .track_count = 33, .frame = 0x7FFF, .active_tracks = 1};
  fx::TickEffectTimeline(progress, runner);
  CHECK(runner.ticked.size() == 2);
  CHECK(std::get<0>(runner.ticked.back()) == 32);
  CHECK(progress.frame == -0x8000);

  RecordingRunner retiring(std::vector<std::uint8_t>(33, 1), 0);
  retiring.finished = {0};
  progress.active_tracks = 1;
  fx::TickEffectTimeline(progress, retiring);
  CHECK(retiring.ticked.size() == 1);
  CHECK(progress.active_tracks == 0);
}

TEST_CASE("Timeline loads start every track of the timeline",
          "[timeline-playback]") {
  using Shape = fx::TimelineTrackShape;
  RecordingLoadHost host({{.kind = 1, .key_count = 1},
                          {.kind = 3, .key_count = 2},
                          {.kind = 1, .key_count = 0},
                          {.kind = 2, .key_count = 1}});
  CHECK(fx::LoadEffectTimeline(4, host) ==
        fx::LoadedTimeline{
            .track_count = 4, .flags = 2, .active_tracks = 0b1111});
  const std::vector<std::pair<std::size_t, Shape>> started{
      {0, {.kind = 1, .key_count = 1}},
      {1, {.kind = 3, .key_count = 2}},
      {2, {.kind = 1, .key_count = 0}},
      {3, {.kind = 2, .key_count = 1}}};
  CHECK(host.started == started);
  for (const fx::TimelineTrackStart& start : host.starts) {
    CHECK(start.key_index == -1);
    CHECK(start.timers == fx::TrackTimers{});
    CHECK(start.key_parameter == 0);
  }

  RecordingLoadHost plain(
      {{.kind = 1, .key_count = 3}, {.kind = 1, .key_count = 0}});
  CHECK(
      fx::LoadEffectTimeline(2, plain) ==
      fx::LoadedTimeline{.track_count = 2, .flags = 0, .active_tracks = 0b11});
  RecordingLoadHost empty({});
  CHECK(fx::LoadEffectTimeline(0, empty) == fx::LoadedTimeline{});
}

TEST_CASE("Live timelines load the package's typed timeline",
          "[timeline-playback]") {
  LiveTimelinePackage live;
  const fx::LiveEffectTimeline& timeline = live.Load();
  CHECK(timeline.track_count == 2);
  CHECK(timeline.flags == fx::kTimelineHasChildTracks);
  CHECK(timeline.active_tracks == 0b11);
  CHECK(timeline.frame == 0);
  const auto tracks = timeline.Tracks();
  const std::vector<content::EffectTrack>& definitions =
      live.Definitions()[0].tracks;
  CHECK(tracks[0].definition == &definitions[0]);
  CHECK(tracks[1].definition == &definitions[1]);
}

TEST_CASE("Live timelines start their tracks and keep them on a bad index",
          "[timeline-playback]") {
  LiveTimelinePackage live;
  const fx::LiveEffectTimeline& timeline = live.Load();
  const auto tracks = timeline.Tracks();
  CHECK(tracks[0].header.kind == 3);
  CHECK(tracks[1].header.key_count == 2);
  CHECK(tracks[1].key_index == 0);
  // A timeline past the package's keeps the current timeline.
  fx::LiveLoadEffectTimeline(&live.instance, 1000, 0);
  CHECK(live.instance.context.timeline == &timeline);
}

TEST_CASE("Live timelines refuse a timeline its headers cannot count",
          "[timeline-playback]") {
  LiveTimelinePackage live;
  const fx::LiveEffectTimeline& timeline = live.Load();
  // Timeline 1's first track fits; its second has more keys than a header
  // counts, so the whole timeline is refused before the current one is freed.
  fx::LiveLoadEffectTimeline(&live.instance, 1, 0);
  CHECK(live.instance.context.timeline == &timeline);
  CHECK(timeline.track_count == 2);
  CHECK(timeline.Tracks()[1].header.kind == 2);
  fx::LiveLoadEffectTimeline(&live.instance, -1, 0);
  CHECK(live.instance.context.timeline == &timeline);
}

TEST_CASE("Live timelines load only from a package's countable timelines",
          "[timeline-playback]") {
  {
    // More tracks than a timeline counts.
    std::vector<content::EffectTimeline> crowded(1);
    crowded[0].tracks.assign(256, content::EffectIdleTrack{});
    LiveTimelinePackage live(std::move(crowded));
    fx::LiveLoadEffectTimeline(&live.instance, 0, 0);
    CHECK(live.instance.context.timeline == nullptr);
  }
  LiveTimelinePackage live;
  // A package that bound no timelines.
  fx::actionPackage.timelines = {};
  fx::LiveLoadEffectTimeline(&live.instance, 0, 0);
  CHECK(live.instance.context.timeline == nullptr);
}

TEST_CASE("Typed timeline tracks start with their kind and key count",
          "[timeline-playback]") {
  using Shape = fx::TimelineTrackShape;
  const auto shape = [](const content::EffectTrack& track) {
    return fx::TimelineTrackShapeOf(track);
  };
  CHECK(shape(content::EffectParticleTrack{
            .keys = std::vector<content::EffectParticleKey>(2)}) ==
        Shape{.kind = 1, .key_count = 2});
  CHECK(shape(content::EffectColourTrack{
            .target = content::EffectColourTarget::kScene,
            .keys = std::vector<content::EffectColourKey>(3)}) ==
        Shape{.kind = 9, .key_count = 3});
  CHECK(shape(content::EffectShakeTrack{
            .keys = std::vector<content::EffectShakeKey>(1)}) ==
        Shape{.kind = 13, .key_count = 1});
  // A child track reads its one key; an idle track keeps its header.
  CHECK(shape(content::EffectChildTrack{}) == Shape{.kind = 3, .key_count = 1});
  CHECK(shape(content::EffectIdleTrack{.kind = 11, .key_count = 5}) ==
        Shape{.kind = 11, .key_count = 5});
  // More keys than a header counts, or a colour target past the background,
  // have no header.
  CHECK_FALSE(shape(content::EffectActionTrack{
                        .keys = std::vector<content::EffectActionKey>(256)})
                  .has_value());
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  const auto past_background = static_cast<content::EffectColourTarget>(5);
  CHECK_FALSE(
      shape(content::EffectColourTrack{.target = past_background, .keys = {}})
          .has_value());
}
TEST_CASE("Live timelines tick their tracks", "[timeline-playback]") {
  LiveTimelinePackage live;
  fx::LiveEffectTimeline& timeline = live.Load();
  const auto tracks = timeline.Tracks();
  for (int frame = 0; frame < 5; ++frame) {
    fx::LiveTickEffectTimeline(&live.instance, 0);
  }
  CHECK(timeline.frame == 5);
  // The sound track's due key plays the (absent) stream and moves on.
  fx::LiveTickEffectTimeline(&live.instance, 0);
  CHECK(tracks[1].key_index == 1);
  CHECK(timeline.active_tracks == 0b11);
  // Kinds without a tick are retired; a held frame stays.
  tracks[1].header.kind = 11;
  timeline.flags = fx::kTimelineFrameHeld;
  fx::LiveTickEffectTimeline(&live.instance, 0);
  CHECK(timeline.active_tracks == 0b01);
  CHECK(timeline.frame == 6);
}

TEST_CASE("Timeline children keep the originating combat action",
          "[timeline-playback][combat-live][issue-56]") {
  LiveTimelinePackage live(TwoTimelines(0));
  const fx::LiveEffectScript script(16);
  fx::actionPackage.script = &script;
  fx::actionPackage.request->count = 1;
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  const auto id = static_cast<VS::Battle::CombatActionId>(29);
  live.instance.context.combat_action = id;
  live.Load();
  fx::LiveTickEffectTimeline(&live.instance, 5);
  auto* child = fx::primaryInstances;
  REQUIRE(child != nullptr);
  CHECK(child->parent == &live.instance);
  CHECK(child->script == &script);
  CHECK(child->script_index == 5);
  live.instance.context.combat_action = VS::Battle::CombatActionId::kNone;
  CHECK(child->context.combat_action == id);
  CHECK(child->next == nullptr);
}

namespace {
// A renderer track whose one key is due on frame 9, with no current package.
struct UnpackagedRendererTrack {
  PackageScope scope{nullptr};
  content::EffectTrack definition =
      content::EffectRendererTrack{.keys = {{.due = 9}}};
  fx::LiveTimelineTrack track = TrackOver(definition);
};
}  // namespace

TEST_CASE("Live timeline tracks refuse missing records",
          "[timeline-playback]") {
  static fx::LiveEffectTimeline timeline;
  static fx::LiveEffectInstance instance{};
  UnpackagedRendererTrack renderer;
  fx::LiveTimelineTrack& track = renderer.track;

  fx::LiveTickEffectTimeline(nullptr, 0);
  fx::LiveTickEffectTimeline(&instance, 0);
  fx::LiveLoadEffectTimeline(nullptr, 0, 0);
  fx::LiveLoadEffectTimeline(&instance, 0, 0);
  CHECK(instance.context.timeline == nullptr);
  CHECK(fx::LiveTickEffectRendererTrack(&instance, &track) == 0);
  instance.context.timeline = &timeline;
  CHECK(fx::LiveTickParticleEmissionTrack(nullptr, &track) == 0);
  CHECK(fx::LiveTickEffectRendererTrack(&instance, nullptr) == 0);
  CHECK(fx::LiveTickControllerVibrationTrack(&instance, &track) == 0);
  CHECK(fx::LiveTickChildEffectTrack(&instance, &track, 0) == 0);
  instance.context.timeline = nullptr;
}

TEST_CASE(
    "Live timeline tracks refuse another kind, an extra key or no definition",
    "[timeline-playback]") {
  static fx::LiveEffectTimeline timeline;
  static fx::LiveEffectInstance instance{};
  UnpackagedRendererTrack renderer;
  fx::LiveTimelineTrack& track = renderer.track;
  instance.context.timeline = &timeline;

  // A track of another kind, a key past the track's and a track without a
  // definition are refused.
  CHECK(fx::LiveTickEffectSoundTrack(&instance, &track) == 0);
  track.key_index = 1;
  CHECK(fx::LiveTickEffectRendererTrack(&instance, &track) == 0);
  track.key_index = 0;
  fx::LiveTimelineTrack bare = track;
  bare.definition = nullptr;
  CHECK(fx::LiveTickEffectRendererTrack(&instance, &bare) == 0);
  timeline.frame = 8;
  CHECK(fx::LiveTickEffectRendererTrack(&instance, &track) == 1);
  instance.context.timeline = nullptr;
}

TEST_CASE("Live shake tracks count down even while the frame is held",
          "[timeline-playback]") {
  static fx::LiveEffectTimeline timeline;
  static fx::LiveEffectInstance instance{};
  instance.context.timeline = &timeline;
  const content::EffectTrack shakes =
      content::EffectShakeTrack{.keys = {{.due = 6}, {.due = 7}}};
  fx::LiveTimelineTrack track = TrackOver(shakes);
  track.key_timer = 3;
  timeline.frame = 5;
  CHECK(fx::LiveTickCameraShakeTrack(&instance, &track) == 1);
  CHECK(track.key_timer == 3);
  timeline.frame = 9;
  timeline.flags = fx::kTimelineFrameHeld;
  CHECK(fx::LiveTickCameraShakeTrack(&instance, &track) == 1);
  CHECK(track.key_timer == 2);
  timeline.flags = 0;
  instance.context.timeline = nullptr;
}

TEST_CASE("Converted effect timelines load whole through the live loader",
          "[timeline-playback][extract]") {
  const PackageTimelines found = ExtractedPackageTimelines();
  // E000.P to E289.P; two have no timelines.
  CHECK(found.packages == 288);
  CHECK(found.timelines == 513);
  CHECK(found.tracks == 5418);
  const std::array<std::size_t, 16> kinds{
      0, 2130, 459, 54, 792, 360, 204, 334, 183, 328, 29, 6, 362, 177, 0, 0};
  CHECK(found.kinds == kinds);
  CHECK(found.loaded_timelines == found.timelines);
  CHECK(found.loaded_tracks == found.tracks);
}
