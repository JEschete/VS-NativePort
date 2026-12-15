// Hand-maintained (tools/port/owned.csv).
#include "Effects/TimelinePlaybackLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <vector>

#include "Audio/SfxLive.hpp"
#include "Audio/StreamLive.hpp"
#include "Content/EffectPackage.hpp"
#include "Core/Log.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Effects/ActionRequest.hpp"
#include "Effects/CameraLive.hpp"
#include "Effects/CurvesLive.hpp"
#include "Effects/EffectInstancesLive.hpp"
#include "Effects/OutputTrace.hpp"
#include "Effects/Package.hpp"
#include "Effects/ParticleEmitterLive.hpp"
#include "Effects/Particles.hpp"
#include "Effects/Runtime.hpp"
#include "Effects/SpawnRequest.hpp"
#include "Effects/Timeline.hpp"
#include "Effects/TimelineCommands.hpp"
#include "Effects/TimelineCommandsLive.hpp"
#include "Effects/TimelinePlayback.hpp"
#include "Effects/TimelineTrackKeys.hpp"
#include "Effects/TimelineTracksLive.hpp"
#include "Input/Controller.hpp"
#include "Input/ControllerLive.hpp"

using VS::Core::Math::SVECTOR;

namespace VS::Effects {
namespace {
using Request = LiveActionEffectRequest;
using Instance = LiveEffectInstance;
constexpr auto kActionTargets = std::tuple_size_v<decltype(Request::targets)>;
constexpr auto kTransforms = std::tuple_size_v<decltype(Instance::transforms)>;
constexpr auto kRenderers = std::extent_v<decltype(effectRenderers)>;
constexpr std::size_t kChildActorRegister = 1;
constexpr std::uint32_t kAllMotors = 0xFF;
constexpr int kEffectVibrationOwner = 1;
// A child track's key parameter holds its delay and next action target.
constexpr int kChildIndexShift = 16;
constexpr std::uint32_t kChildDelayMask = 0xFFFF;
// A timeline counts its tracks in a byte.
constexpr std::size_t kMaxTracks = std::numeric_limits<std::uint8_t>::max();
constexpr std::string_view kVibrationCall = "vibration track";

[[nodiscard]] LiveEffectTimeline* TimelineOf(LiveEffectInstance* instance,
                                             std::string_view call) {
  if (instance == nullptr || instance->context.timeline == nullptr) {
    RefuseTimelineCall(call, "no effect instance or timeline");
    return nullptr;
  }
  return instance->context.timeline;
}

[[nodiscard]] Request* RequestOf(std::string_view call) {
  if (VS::Effects::package == nullptr ||
      VS::Effects::package->request == nullptr) {
    RefuseTimelineCall(call, "no effect package or action request");
    return nullptr;
  }
  return VS::Effects::package->request;
}

// The tick's result for its step: 1 to keep the key, the advance's result
// for the next key and 0 once the track has finished.
int Finish(TrackStep step, LiveTimelineTrack* track) {
  switch (step) {
    case TrackStep::kContinue:
      return 1;
    case TrackStep::kNextKey:
      return LiveAdvanceEffectTimelineKey(track);
    case TrackStep::kEnd:
      return 0;
  }
  return 0;
}

// A motor's envelope as the controller plays it, copied field by field.
[[nodiscard]] Input::VibrationMotorSteps MotorStepsOf(
    const Content::EffectVibrationEnvelope& envelope) {
  Input::VibrationMotorSteps motor;
  motor.steps.reserve(envelope.steps.size());
  for (const Content::EffectVibrationStep& step : envelope.steps) {
    motor.steps.push_back({.frames = step.frames, .level = step.level});
  }
  motor.end_level = envelope.end_level;
  return motor;
}

[[nodiscard]] Input::VibrationSteps VibrationStepsOf(
    const Content::EffectVibrationPattern& pattern) {
  Input::VibrationSteps steps;
  std::span(steps.motors)[static_cast<std::size_t>(Input::Motor::kSmall)] =
      MotorStepsOf(pattern.small_motor);
  std::span(steps.motors)[static_cast<std::size_t>(Input::Motor::kLarge)] =
      MotorStepsOf(pattern.large_motor);
  return steps;
}

class LivePlaybackHost final : public TimelinePlaybackHost {
 public:
  LivePlaybackHost(LiveEffectInstance& instance, LiveEffectTimeline& timeline,
                   Request* request = nullptr, int child_script_index = 0)
      : instance_(&instance),
        timeline_(&timeline),
        request_(request),
        child_script_index_(child_script_index) {}

  bool FrameHeld() override {
    return (static_cast<std::uint8_t>(timeline_->flags) & kTimelineFrameHeld) !=
           0;
  }
  void SampleCurves(std::int16_t curve_frame) override {
    LiveSampleAllEffectCurves(curve_frame);
  }
  void EmitParticles(const ParticleEmission& emission) override {
    Note(EffectOutputKind::kParticles,
         {emission.event, emission.transparency, emission.variant});
    EmitLiveParticleEvent(instance_, emission.event, emission.transparency,
                          emission.variant, nullptr);
  }
  void PlayStream(std::int32_t handle) override {
    Note(EffectOutputKind::kStream, {handle});
    Audio::LivePlayCutsceneStreamSlotCentered(handle);
  }
  void PlaySfx(std::int32_t group, std::uint16_t effect) override {
    Note(EffectOutputKind::kSound, {group, effect});
    Audio::LivePlaySfxCentered(group, effect);
  }
  std::optional<Translation> TransformTranslation(
      std::uint8_t transform) override {
    if (transform >= kTransforms) {
      RefuseTimelineCall("sound track",
                         "a transform past the instance's sixteen");
      return std::nullopt;
    }
    const auto& world = std::span(instance_->transforms)[transform].world;
    return Translation{.x = world.t[0], .y = world.t[1], .z = world.t[2]};
  }
  void PlayWorldSfx(std::int32_t group, std::uint16_t effect,
                    const SoundPoint& point) override {
    Note(EffectOutputKind::kWorldSound,
         {group, effect, point.x, point.y, point.z});
    SVECTOR at{point.x, point.y, point.z, 0};
    Audio::LivePlayWorldSfx(group, effect, &at);
  }
  void AttachRenderer(std::uint8_t renderer, std::int32_t parameters) override {
    if (renderer >= kRenderers) {
      RefuseTimelineCall("renderer track", "a renderer past the table");
      return;
    }
    Note(EffectOutputKind::kRenderer, {renderer, parameters});
    static_cast<void>(LiveAttachEffectRenderer(
        instance_, std::span(effectRenderers)[renderer], parameters));
  }
  void Vibrate(std::uint8_t pattern) override {
    if (VS::Effects::package == nullptr ||
        pattern >= VS::Effects::package->vibrations.size()) {
      RefuseTimelineCall(kVibrationCall, "a pattern past the package's");
      return;
    }
    Note(EffectOutputKind::kVibration, {pattern});
    // The slot keeps its own steps, so the package may be released while the
    // pattern plays.
    static_cast<void>(Input::StartLiveOwnedVibrationSteps(
        VibrationStepsOf(VS::Effects::package->vibrations[pattern]), kAllMotors,
        kEffectVibrationOwner));
  }
  void ShakeCamera(const ShakeChannels& channels) override {
    Note(EffectOutputKind::kShake,
         {channels.mask, channels.shape, channels.amplitude, channels.step,
          channels.random});
    LiveStartCameraShakeChannels(
        channels.mask, channels.shape, channels.amplitude,
        channels.step_uses_curve ? 1 : 0, channels.step,
        channels.random_uses_curve ? 1 : 0, channels.random);
  }
  bool SpawnChild(std::size_t target,
                  std::optional<std::uint8_t> actor) override;

 private:
  void Note(EffectOutputKind kind,
            std::initializer_list<std::int32_t> values) const {
    EffectOutput output{.kind = kind,
                        .effect_id = instance_->context.effect_id,
                        .frame = timeline_->frame};
    for (const std::int32_t value : values) {
      if (output.count == output.values.size()) break;
      std::span(output.values)[output.count++] = value;
    }
    NoteEffectOutput(output);
  }

  LiveEffectInstance* instance_;
  LiveEffectTimeline* timeline_;
  Request* request_;
  int child_script_index_;
};

bool LivePlaybackHost::SpawnChild(std::size_t target,
                                  std::optional<std::uint8_t> actor) {
  if (VS::Effects::package == nullptr || request_ == nullptr ||
      target >= kActionTargets) {
    RefuseTimelineCall("child effect track", "no action target");
    return false;
  }
  LiveActionEffectTarget& endpoint = std::span(request_->targets)[target];
  LiveEffectSpawnRequest spawn{};
  spawn.source = &request_->source;
  spawn.emit_from = &request_->source;
  spawn.target = &endpoint;
  spawn.emit_to = &endpoint;
  spawn.script = VS::Effects::package->script;
  spawn.script_index = child_script_index_;
  spawn.parent = instance_;
  spawn.token = static_cast<std::uint8_t>(instance_->token);
  spawn.combat_action = instance_->context.combat_action;
  LiveEffectInstance* child = LiveCreatePrimaryEffectInstance(&spawn);
  if (child == nullptr) {
    RefuseTimelineCall("child effect track", "no free effect instance");
    return false;
  }
  if (actor) {
    std::span(child->registers)[kChildActorRegister] =
        static_cast<char>(*actor);
  }
  return true;
}

// Runs a track's tick on its current key.
template <typename Track, typename Tick>
int RunTrack(LiveEffectInstance* instance, LiveTimelineTrack* track,
             std::string_view call, Tick tick) {
  LiveEffectTimeline* timeline = TimelineOf(instance, call);
  if (timeline == nullptr) return 0;
  const auto* key = CurrentTimelineKey<Track>(track, call);
  if (key == nullptr) return 0;
  LivePlaybackHost host(*instance, *timeline);
  return Finish(tick(*key, timeline->frame, host), track);
}

[[nodiscard]] ChildTarget ChildTargetOf(const LiveActionEffectTarget& at) {
  return {.type = at.type,
          .event_actor_slot =
              static_cast<std::uint8_t>(at.Actor().event_actor_slot)};
}

[[nodiscard]] ChildTrackState ChildStateOf(const LiveEffectInstance& instance,
                                           const LiveTimelineTrack& track) {
  const auto parameter = static_cast<std::uint32_t>(track.key_parameter);
  return {.delay = static_cast<std::int16_t>(parameter & kChildDelayMask),
          .index = static_cast<std::int16_t>(parameter >> kChildIndexShift),
          .child_count = static_cast<std::uint8_t>(instance.child_count)};
}

void StoreChildState(const ChildTrackState& state, LiveEffectInstance& instance,
                     LiveTimelineTrack& track) {
  track.key_parameter = static_cast<int>(
      static_cast<std::uint16_t>(state.delay) |
      (static_cast<std::uint32_t>(static_cast<std::uint16_t>(state.index))
       << kChildIndexShift));
  instance.child_count = state.child_count;
}

// A typed timeline of the bound package with its tracks' shapes, checked
// before the load replaces the current timeline.
struct BoundTimeline {
  const Content::EffectTimeline* definition{};
  std::array<TimelineTrackShape, kMaxTracks> shapes{};
  std::size_t track_count{};

  [[nodiscard]] std::span<const TimelineTrackShape> Shapes() const {
    return std::span(shapes).first(track_count);
  }
};

class LiveTimelineLoadHost final : public TimelineLoadHost {
 public:
  LiveTimelineLoadHost(LiveEffectTimeline& timeline, const BoundTimeline& bound)
      : tracks_(timeline.Tracks().first(bound.track_count)), bound_(&bound) {}

  // The track's shape, checked by BoundTimelineOf; the track runs its typed
  // definition.
  TimelineTrackShape TrackShape(std::size_t track) override {
    tracks_[track].definition = &bound_->definition->tracks[track];
    return bound_->Shapes()[track];
  }
  void StartTrack(std::size_t track, const TimelineTrackStart& start) override {
    LiveTimelineTrack& slot = tracks_[track];
    slot.header = {.kind = start.shape.kind,
                   .key_count = start.shape.key_count};
    slot.key_index = start.key_index;
    slot.curve_frame = start.timers.curve_frame;
    slot.key_timer = start.timers.key_timer;
    slot.key_parameter = start.key_parameter;
    LiveAdvanceEffectTimelineKey(&slot);
  }

 private:
  std::span<LiveTimelineTrack> tracks_;
  const BoundTimeline* bound_;
};

// Timeline `timeline_index` of the bound package and its tracks' shapes;
// nullopt (refused) without it or for more tracks or keys than the timeline's
// headers count.
[[nodiscard]] std::optional<BoundTimeline> BoundTimelineOf(int timeline_index) {
  if (VS::Effects::package == nullptr) {
    RefuseTimelineCall("load", "no effect package");
    return std::nullopt;
  }
  if (timeline_index < 0) {
    RefuseTimelineCall("load", "a negative timeline index");
    return std::nullopt;
  }
  const std::span<const Content::EffectTimeline> timelines =
      VS::Effects::package->timelines;
  const auto index = static_cast<std::size_t>(timeline_index);
  if (index >= timelines.size()) {
    RefuseTimelineCall("load", "a timeline past the package's");
    return std::nullopt;
  }
  const Content::EffectTimeline& definition = timelines[index];
  if (definition.tracks.size() > kMaxTracks) {
    RefuseTimelineCall("load", "more tracks than a timeline counts");
    return std::nullopt;
  }
  BoundTimeline bound{.definition = &definition,
                      .track_count = definition.tracks.size()};
  for (std::size_t track = 0; track < bound.track_count; ++track) {
    const auto shape = TimelineTrackShapeOf(definition.tracks[track]);
    if (!shape) {
      RefuseTimelineCall("load", "a track its header cannot count");
      return std::nullopt;
    }
    std::span(bound.shapes)[track] = *shape;
  }
  return bound;
}

int TickTrack(LiveEffectInstance* instance, LiveTimelineTrack* track,
              TimelineTrackKind kind, bool all_targets,
              int child_script_index) {
  switch (kind) {
    case TimelineTrackKind::kParticleEmission:
      return LiveTickParticleEmissionTrack(instance, track);
    case TimelineTrackKind::kSound:
      return LiveTickEffectSoundTrack(instance, track);
    case TimelineTrackKind::kChildEffects:
      return LiveTickChildEffectTrack(instance, track, child_script_index);
    case TimelineTrackKind::kRenderer:
      return LiveTickEffectRendererTrack(instance, track);
    case TimelineTrackKind::kVibration:
      return LiveTickControllerVibrationTrack(instance, track);
    case TimelineTrackKind::kSourceActorColour:
      return LiveTickSourceActorColorTrack(instance, track);
    case TimelineTrackKind::kTargetActorColour:
      return LiveTickTargetActorColorTrack(instance, track,
                                           all_targets ? 1 : 0);
    case TimelineTrackKind::kOtherActorColour:
      return LiveTickOtherActorColorTrack(instance, track);
    case TimelineTrackKind::kSceneColour:
      return LiveTickSceneColorTrack(instance, track);
    case TimelineTrackKind::kBackgroundColour:
      return LiveTickBackgroundColorTrack(instance, track);
    case TimelineTrackKind::kActionControl:
      return LiveTickActionControlTrack(instance, track);
    case TimelineTrackKind::kCameraShake:
      return LiveTickCameraShakeTrack(instance, track);
  }
  return 0;
}

class LiveTimelineRunner final : public TimelineRunner {
 public:
  LiveTimelineRunner(LiveEffectInstance& instance, LiveEffectTimeline& timeline,
                     int child_script_index)
      : instance_(&instance),
        tracks_(timeline.Tracks()),
        flags_(&timeline.flags),
        child_script_index_(child_script_index) {}

  std::uint8_t Flags() override { return *flags_; }
  std::uint8_t KindOf(std::size_t track) override {
    return tracks_[track].header.kind;
  }
  bool Tick(std::size_t track, TimelineTrackKind kind,
            bool all_targets) override {
    return TickTrack(instance_, &tracks_[track], kind, all_targets,
                     child_script_index_) != 0;
  }
  void UnknownKind(std::size_t /*track*/, std::uint8_t /*kind*/) override {
    RefuseTimelineCall("tick", "a track kind without a tick");
  }

 private:
  LiveEffectInstance* instance_;
  std::span<LiveTimelineTrack> tracks_;
  const std::uint8_t* flags_;
  int child_script_index_;
};
}  // namespace

// decomp: func_800D55A4 (src/BATTLE/BATTLE.PRG/5BF94.c:6879): the timeline is
// checked whole before the current one is replaced, so a timeline the headers
// cannot count keeps the current one.
void LiveLoadEffectTimeline(LiveEffectInstance* instance, int timeline_index,
                            int /*unused*/) {
  if (instance == nullptr) {
    RefuseTimelineCall("load", "no effect instance");
    return;
  }
  const auto bound = BoundTimelineOf(timeline_index);
  if (!bound) return;
  const auto track_count = static_cast<std::uint8_t>(bound->track_count);
  if (instance->context.timeline != nullptr) {
    Core::Memory::FreeLiveFromHighEnd(instance->context.timeline);
  }
  instance->context.timeline =
      static_cast<LiveEffectTimeline*>(Core::Memory::AllocateLiveFromHighEnd(
          LiveEffectTimeline::Bytes(track_count)));
  LiveEffectTimeline* timeline = instance->context.timeline;
  if (timeline == nullptr) {
    RefuseTimelineCall("load", "no heap for the timeline");
    return;
  }
  timeline->track_count = track_count;
  timeline->frame = 0;
  timeline->active_tracks = 0;
  LiveTimelineLoadHost host(*timeline, *bound);
  const LoadedTimeline loaded = LoadEffectTimeline(track_count, host);
  timeline->track_count = loaded.track_count;
  timeline->flags = loaded.flags;
  timeline->active_tracks = loaded.active_tracks;
  VS::Core::LogDebug("effects", "timeline={} tracks={} active={:#x}",
                     timeline_index, loaded.track_count, loaded.active_tracks);
}

// decomp: func_800D57FC (src/BATTLE/BATTLE.PRG/5BF94.c:6944)
int LiveTickParticleEmissionTrack(LiveEffectInstance* instance,
                                  LiveTimelineTrack* track) {
  return RunTrack<Content::EffectParticleTrack>(
      instance, track, "particle emission track",
      [track](const Content::EffectParticleKey& key, std::int16_t frame,
              TimelinePlaybackHost& host) {
        TrackTimers timers{.curve_frame = track->curve_frame,
                           .key_timer = track->key_timer};
        const TrackStep step =
            TickParticleEmissionTrack(key, frame, timers, host);
        track->curve_frame = timers.curve_frame;
        track->key_timer = timers.key_timer;
        return step;
      });
}

// decomp: func_800D5904 (src/BATTLE/BATTLE.PRG/5BF94.c:6968)
int LiveTickEffectSoundTrack(LiveEffectInstance* instance,
                             LiveTimelineTrack* track) {
  return RunTrack<Content::EffectSoundTrack>(
      instance, track, "sound track",
      [](const Content::EffectSoundKey& key, std::int16_t frame,
         TimelinePlaybackHost& host) {
        // Without a package there is no stream to play.
        const std::int32_t stream =
            VS::Effects::package != nullptr
                ? VS::Effects::package->auxiliary_sound_handle
                : 0;
        return TickSoundTrack(key, frame, stream, host);
      });
}

// decomp: func_800D5A98 (src/BATTLE/BATTLE.PRG/5BF94.c:6999)
int LiveTickChildEffectTrack(LiveEffectInstance* instance,
                             LiveTimelineTrack* track, int child_script_index) {
  constexpr std::string_view kCall = "child effect track";
  LiveEffectTimeline* timeline = TimelineOf(instance, kCall);
  Request* request = timeline != nullptr ? RequestOf(kCall) : nullptr;
  if (request == nullptr) return 0;
  // A child track has its one key whichever key is current.
  const auto* child = TimelineTrackOf<Content::EffectChildTrack>(track, kCall);
  if (child == nullptr) return 0;
  std::array<ChildTarget, kActionTargets> targets{};
  std::ranges::transform(request->targets, targets.begin(), ChildTargetOf);
  ChildTrackState state = ChildStateOf(*instance, *track);
  LivePlaybackHost host(*instance, *timeline, request, child_script_index);
  const TrackStep step = TickChildEffectTrack(
      child->key, timeline->frame,
      FirstActionEntries(targets, request->count, kCall), state, host);
  StoreChildState(state, *instance, *track);
  return Finish(step, track);
}

// decomp: func_800D5D74 (src/BATTLE/BATTLE.PRG/5BF94.c:7063)
int LiveTickEffectRendererTrack(LiveEffectInstance* instance,
                                LiveTimelineTrack* track) {
  return RunTrack<Content::EffectRendererTrack>(
      instance, track, "renderer track",
      [](const Content::EffectRendererKey& key, std::int16_t frame,
         TimelinePlaybackHost& host) {
        return TickRendererTrack(key, frame, host);
      });
}

// decomp: func_800D5E00 (src/BATTLE/BATTLE.PRG/5BF94.c:7075)
int LiveTickControllerVibrationTrack(LiveEffectInstance* instance,
                                     LiveTimelineTrack* track) {
  const Request* request = RequestOf(kVibrationCall);
  if (request == nullptr) return 0;
  return RunTrack<Content::EffectVibrationTrack>(
      instance, track, kVibrationCall,
      [instance, request](const Content::EffectVibrationKey& key,
                          std::int16_t frame, TimelinePlaybackHost& host) {
        std::array<CommandEndpoint, kActionTargets> targets{};
        std::ranges::transform(request->targets, targets.begin(),
                               CommandEndpointOf);
        const VibrationEndpoints endpoints{
            .source = CommandEndpointOf(instance->context.source),
            .target = CommandEndpointOf(instance->context.target),
            .action_targets =
                FirstActionEntries(targets, request->count, kVibrationCall)};
        return TickVibrationTrack(key, frame, endpoints, host);
      });
}

// decomp: func_800D6A18 (src/BATTLE/BATTLE.PRG/5BF94.c:7416)
int LiveTickCameraShakeTrack(LiveEffectInstance* instance,
                             LiveTimelineTrack* track) {
  static constexpr std::string_view kCall = "camera shake track";
  return RunTrack<Content::EffectShakeTrack>(
      instance, track, kCall,
      [track](const Content::EffectShakeKey& key, std::int16_t frame,
              TimelinePlaybackHost& host) {
        // The original starts the first key's channels, whichever key is
        // current; RunTrack found a current key, so there is a first one.
        const auto* shake =
            TimelineTrackOf<Content::EffectShakeTrack>(track, kCall);
        if (shake == nullptr || shake->keys.empty()) return TrackStep::kEnd;
        return TickCameraShakeTrack(key, shake->keys.front(), frame,
                                    track->key_timer, host);
      });
}

// decomp: func_800D6AEC (src/BATTLE/BATTLE.PRG/5BF94.c:7436)
void LiveTickEffectTimeline(LiveEffectInstance* instance,
                            int child_script_index) {
  LiveEffectTimeline* timeline = TimelineOf(instance, "tick");
  if (timeline == nullptr) return;
  TimelineProgress progress{.track_count = timeline->track_count,
                            .frame = timeline->frame,
                            .active_tracks = timeline->active_tracks};
  LiveTimelineRunner runner(*instance, *timeline, child_script_index);
  TickEffectTimeline(progress, runner);
  timeline->active_tracks = progress.active_tracks;
  timeline->frame = progress.frame;
}
}  // namespace VS::Effects
