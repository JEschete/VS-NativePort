#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "Content/EffectPackage.hpp"
#include "Effects/TimelineCommands.hpp"

// Typed effect timeline playback (BATTLE.PRG 5BF94.c:6879-7493). An effect's
// timeline holds up to 32 active tracks; each frame the dispatcher ticks every
// active track by kind and retires those that finish, then moves the timeline
// to its next frame unless the frame is held. The particle, sound, renderer,
// vibration and camera shake tracks act when the timeline reaches their key;
// the child effect track spawns one child per action target, then a final
// child once the others finish. The keys are the converted package's typed
// keys (Content/EffectPackage.hpp); their due frames are compared whole, so a
// key due past the original's nine bits plays on its frame.
// TimelinePlaybackLive.hpp runs them on the effect instance records.
namespace VS::Effects {
// LiveTimelineTrackHeader.kind.
enum class TimelineTrackKind : std::uint8_t {
  kParticleEmission = 1,
  kSound = 2,
  kChildEffects = 3,
  kRenderer = 4,
  kVibration = 5,
  kSourceActorColour = 6,
  kTargetActorColour = 7,
  kOtherActorColour = 8,
  kSceneColour = 9,
  kBackgroundColour = 10,
  kActionControl = 12,
  kCameraShake = 13,
};

// The kind a track header names; nullopt for the kinds the dispatcher has no
// tick for (0, 11 and from 14).
[[nodiscard]] std::optional<TimelineTrackKind> TimelineTrackKindOf(
    std::uint8_t kind);

// A track's header as the load starts it: its kind (TimelineTrackKind, or an
// idle track's kind) and key count.
struct TimelineTrackShape {
  std::uint8_t kind{};
  std::uint8_t key_count{};

  friend bool operator==(const TimelineTrackShape&,
                         const TimelineTrackShape&) = default;
};

// The header of a typed track: a child track counts its one key and a colour
// track's kind follows from its target. nullopt (refused) for more keys than
// the header's byte counts or a colour target past the background.
[[nodiscard]] std::optional<TimelineTrackShape> TimelineTrackShapeOf(
    const Content::EffectTrack& track);

// LiveEffectTimeline.flags: the timeline has child effect tracks, so the
// target colour tracks shift every action target.
inline constexpr std::uint8_t kTimelineHasChildTracks = 0x2;

// What a track tick asks of its track.
enum class TrackStep : std::uint8_t {
  kContinue,  // keep the current key: the tick returns 1
  kNextKey,   // advance to the next key: the tick returns the advance's result
  kEnd,       // the track has finished: the tick returns 0
};

// A particle track's frames sampled for the current key and the frames the
// key has left.
struct TrackTimers {
  std::int16_t curve_frame{};
  std::int16_t key_timer{};

  friend bool operator==(const TrackTimers&, const TrackTimers&) = default;
};

// A particle emission key's (func_800D57FC_t) emission: the particle event,
// its transparency override and variant.
struct ParticleEmission {
  std::uint8_t event{};
  std::uint8_t transparency{};
  std::uint8_t variant{};

  friend bool operator==(const ParticleEmission&,
                         const ParticleEmission&) = default;
};

[[nodiscard]] ParticleEmission ParticleEmissionOf(
    const Content::EffectParticleKey& key);

// A transform's world translation.
struct Translation {
  std::int32_t x{};
  std::int32_t y{};
  std::int32_t z{};
};

// Where a positioned sound plays: the low halves of the translation.
struct SoundPoint {
  std::int16_t x{};
  std::int16_t y{};
  std::int16_t z{};

  friend bool operator==(const SoundPoint&, const SoundPoint&) = default;
};

// LiveStartCameraShakeChannels' arguments.
struct ShakeChannels {
  std::uint8_t mask{};
  std::uint8_t shape{};
  std::uint8_t amplitude{};
  bool step_uses_curve{};
  std::uint8_t step{};
  bool random_uses_curve{};
  std::uint8_t random{};

  friend bool operator==(const ShakeChannels&, const ShakeChannels&) = default;
};

// A camera shake key's (func_800D6A18_t) channels; the curve is their shape.
[[nodiscard]] ShakeChannels ShakeChannelsOf(const Content::EffectShakeKey& key);

// The key byte an action target's event actor slot names: the six actors,
// then the final actor, frame and delay; nullopt past the key (refused: the
// original reads the bytes after it).
[[nodiscard]] std::optional<std::uint8_t> EventActorOf(
    const Content::EffectChildKey& key, std::uint8_t slot);

// An action target as the child effect track reads it.
struct ChildTarget {
  std::uint16_t type{};
  std::uint8_t event_actor_slot{};
};

// A child effect track's frames to the next child, the next target and the
// parent's children still running (LiveEffectInstance.child_count, five
// bits).
struct ChildTrackState {
  std::int16_t delay{};
  std::int16_t index{};
  std::uint8_t child_count{};

  friend bool operator==(const ChildTrackState&,
                         const ChildTrackState&) = default;
};

// The endpoints a vibration key may require to be the player.
struct VibrationEndpoints {
  CommandEndpoint source{};
  CommandEndpoint target{};
  std::span<const CommandEndpoint> action_targets{};
};

// What the timeline tracks play.
class TimelinePlaybackHost {
 public:
  virtual ~TimelinePlaybackHost() = default;
  // LiveEffectTimeline.flags has kTimelineFrameHeld.
  [[nodiscard]] virtual bool FrameHeld() = 0;
  // LiveSampleAllEffectCurves.
  virtual void SampleCurves(std::int16_t curve_frame) = 0;
  // EmitLiveParticleEvent, without a parent plugin.
  virtual void EmitParticles(const ParticleEmission& emission) = 0;
  // LivePlayCutsceneStreamSlotCentered.
  virtual void PlayStream(std::int32_t handle) = 0;
  // LivePlaySfxCentered.
  virtual void PlaySfx(std::int32_t group, std::uint16_t effect) = 0;
  // The world translation of the instance's transform; nullopt (refused)
  // past the instance's transforms.
  [[nodiscard]] virtual std::optional<Translation> TransformTranslation(
      std::uint8_t transform) = 0;
  // LivePlayWorldSfx.
  virtual void PlayWorldSfx(std::int32_t group, std::uint16_t effect,
                            const SoundPoint& point) = 0;
  // LiveAttachEffectRenderer with the behavior effectRenderers[renderer]
  // names.
  virtual void AttachRenderer(std::uint8_t renderer,
                              std::int32_t parameters) = 0;
  // Input::StartLiveOwnedVibrationSteps with the package's vibration pattern
  // `pattern`; a pattern past the package's is refused.
  virtual void Vibrate(std::uint8_t pattern) = 0;
  // LiveStartCameraShakeChannels.
  virtual void ShakeCamera(const ShakeChannels& channels) = 0;
  // Spawns a child effect at action target `target` with `actor` in its
  // second register (left unset when nullopt); false (refused) when no child
  // was created.
  [[nodiscard]] virtual bool SpawnChild(std::size_t target,
                                        std::optional<std::uint8_t> actor) = 0;

 protected:
  TimelinePlaybackHost() = default;
  TimelinePlaybackHost(const TimelinePlaybackHost&) = default;
  TimelinePlaybackHost& operator=(const TimelinePlaybackHost&) = default;
  TimelinePlaybackHost(TimelinePlaybackHost&&) = default;
  TimelinePlaybackHost& operator=(TimelinePlaybackHost&&) = default;
};

// decomp: func_800D57FC (src/BATTLE/BATTLE.PRG/5BF94.c:6944): from its due
// frame on, samples the curves and emits the key's particles each frame,
// counting down the key's frames unless the timeline frame is held.
[[nodiscard]] TrackStep TickParticleEmissionTrack(
    const Content::EffectParticleKey& key, std::int16_t timeline_frame,
    TrackTimers& timers, TimelinePlaybackHost& host);

// decomp: func_800D5904 (src/BATTLE/BATTLE.PRG/5BF94.c:6968): on its due frame
// plays the sound from the shared bank or, for any other source but the
// package, the room's bank, centred or (any other position) at a transform;
// the package source plays the package's stream instead while
// `stream_handle` is set.
[[nodiscard]] TrackStep TickSoundTrack(const Content::EffectSoundKey& key,
                                       std::int16_t timeline_frame,
                                       std::int32_t stream_handle,
                                       TimelinePlaybackHost& host);

// decomp: func_800D5A98 (src/BATTLE/BATTLE.PRG/5BF94.c:6999): from the key's
// frame on, spawns a child at each action target, `delay` frames apart, then
// a final child at the first target once the parent has no children running.
// A negative index (never set by the original) ends the track.
[[nodiscard]] TrackStep TickChildEffectTrack(
    const Content::EffectChildKey& key, std::int16_t timeline_frame,
    std::span<const ChildTarget> targets, ChildTrackState& state,
    TimelinePlaybackHost& host);

// decomp: func_800D5D74 (src/BATTLE/BATTLE.PRG/5BF94.c:7063): attaches the
// key's renderer with its parameter on its due frame.
[[nodiscard]] TrackStep TickRendererTrack(const Content::EffectRendererKey& key,
                                          std::int16_t timeline_frame,
                                          TimelinePlaybackHost& host);

// decomp: func_800D5E00 (src/BATTLE/BATTLE.PRG/5BF94.c:7075): on its due frame
// starts the vibration pattern for everyone or only when the source, the
// target or an action target is the player.
[[nodiscard]] TrackStep TickVibrationTrack(
    const Content::EffectVibrationKey& key, std::int16_t timeline_frame,
    const VibrationEndpoints& endpoints, TimelinePlaybackHost& host);

// decomp: func_800D6A18 (src/BATTLE/BATTLE.PRG/5BF94.c:7416): from the current
// key's due frame on, counts down the key's frames; on the due frame it
// starts the shake channels of the track's first key, whichever key is
// current, as the original does.
[[nodiscard]] TrackStep TickCameraShakeTrack(
    const Content::EffectShakeKey& key, const Content::EffectShakeKey& first,
    std::int16_t timeline_frame, std::int16_t& key_timer,
    TimelinePlaybackHost& host);

// The dispatcher's view of LiveEffectTimeline.
struct TimelineProgress {
  std::uint8_t track_count{};
  std::int16_t frame{};
  std::uint32_t active_tracks{};

  friend bool operator==(const TimelineProgress&,
                         const TimelineProgress&) = default;
};

// The timeline's tracks as the dispatcher ticks them.
class TimelineRunner {
 public:
  virtual ~TimelineRunner() = default;
  // LiveEffectTimeline.flags, which a track tick may change.
  [[nodiscard]] virtual std::uint8_t Flags() = 0;
  // LiveTimelineTrackHeader.kind of track `track`.
  [[nodiscard]] virtual std::uint8_t KindOf(std::size_t track) = 0;
  // Ticks track `track`; false once it has finished. `all_targets` is the
  // target colour track's argument.
  [[nodiscard]] virtual bool Tick(std::size_t track, TimelineTrackKind kind,
                                  bool all_targets) = 0;
  // A track of a kind without a tick (refused: the original reuses the
  // previous track's result); the track is retired.
  virtual void UnknownKind(std::size_t track, std::uint8_t kind) = 0;

 protected:
  TimelineRunner() = default;
  TimelineRunner(const TimelineRunner&) = default;
  TimelineRunner& operator=(const TimelineRunner&) = default;
  TimelineRunner(TimelineRunner&&) = default;
  TimelineRunner& operator=(TimelineRunner&&) = default;
};

// decomp: func_800D6AEC (src/BATTLE/BATTLE.PRG/5BF94.c:7436): ticks each
// active track and retires those that finish; tracks from the 33rd share the
// activity bits of the first 32, as in the original.
void TickEffectTimeline(TimelineProgress& progress, TimelineRunner& runner);

// A track as the timeline load starts it, before its first key.
struct TimelineTrackStart {
  TimelineTrackShape shape{};
  std::int16_t key_index{-1};
  TrackTimers timers{};
  std::int32_t key_parameter{};
};

// The loaded timeline's tracks, flags and active tracks.
struct LoadedTimeline {
  std::uint8_t track_count{};
  std::uint8_t flags{};
  std::uint32_t active_tracks{};

  friend bool operator==(const LoadedTimeline&,
                         const LoadedTimeline&) = default;
};

// The typed timeline's tracks as the load reads them, each shape checked
// (TimelineTrackShapeOf) before the load starts.
class TimelineLoadHost {
 public:
  virtual ~TimelineLoadHost() = default;
  // Track `track`'s kind and key count.
  [[nodiscard]] virtual TimelineTrackShape TrackShape(std::size_t track) = 0;
  // Starts track `track` and advances it to its first key.
  virtual void StartTrack(std::size_t track,
                          const TimelineTrackStart& start) = 0;

 protected:
  TimelineLoadHost() = default;
  TimelineLoadHost(const TimelineLoadHost&) = default;
  TimelineLoadHost& operator=(const TimelineLoadHost&) = default;
  TimelineLoadHost(TimelineLoadHost&&) = default;
  TimelineLoadHost& operator=(TimelineLoadHost&&) = default;
};

// decomp: func_800D55A4 (src/BATTLE/BATTLE.PRG/5BF94.c:6879): starts the
// timeline's tracks, each active, and flags a timeline with child tracks.
[[nodiscard]] LoadedTimeline LoadEffectTimeline(std::uint8_t track_count,
                                                TimelineLoadHost& host);
}  // namespace VS::Effects
