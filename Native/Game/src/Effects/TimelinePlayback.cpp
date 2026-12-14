// Hand-maintained (tools/port/owned.csv).
#include "Effects/TimelinePlayback.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <type_traits>
#include <variant>

#include "Audio/SoundBanks.hpp"
#include "Content/EffectPackage.hpp"
#include "Effects/TimelineCommands.hpp"
#include "Effects/Transforms.hpp"

namespace VS::Effects {
namespace {
constexpr std::uint8_t kChildCountMask = 0x1F;
constexpr std::size_t kFinalActorSlot = Content::kEffectChildActors;
constexpr std::size_t kFrameSlot = kFinalActorSlot + 1;
constexpr std::size_t kDelaySlot = kFrameSlot + 1;
constexpr std::size_t kActivityBitMask = 31;
// The player is actor 0.
constexpr std::uint8_t kPlayerActor = 0;
// A track header counts its keys in a byte; a child track reads its one key.
constexpr std::size_t kMaxTrackKeys = std::numeric_limits<std::uint8_t>::max();
constexpr std::uint8_t kChildTrackKeys = 1;

// Whether the visited track `Track` is the typed track `Kind`.
template <class Track, class Kind>
constexpr bool kIsTrack = std::is_same_v<Track, Kind>;

[[nodiscard]] constexpr std::int16_t Wrapped(int value) {
  return static_cast<std::int16_t>(static_cast<std::uint16_t>(value));
}

// The key's due frame against the timeline's, compared whole.
[[nodiscard]] constexpr bool DueOn(int due, std::int16_t timeline_frame) {
  return due == static_cast<int>(timeline_frame);
}

[[nodiscard]] constexpr std::uint8_t KindValue(TimelineTrackKind kind) {
  return static_cast<std::uint8_t>(kind);
}

[[nodiscard]] constexpr bool IsPlayer(const CommandEndpoint& endpoint) {
  return endpoint.type == kActorPartEndpoint && endpoint.actor == kPlayerActor;
}

[[nodiscard]] bool VibrationAllowed(Content::EffectVibrationAudience audience,
                                    const VibrationEndpoints& endpoints) {
  using Audience = Content::EffectVibrationAudience;
  switch (audience) {
    case Audience::kAll:
      return true;
    case Audience::kSourceIsPlayer:
      return IsPlayer(endpoints.source);
    case Audience::kTargetIsPlayer:
      return IsPlayer(endpoints.target);
    case Audience::kAnyTargetIsPlayer:
      for (const CommandEndpoint& target : endpoints.action_targets) {
        if (IsPlayer(target)) return true;
      }
      return false;
  }
  return false;
}

// Spawns a child at `target` and counts it among the parent's children.
void Spawn(std::size_t target, std::optional<std::uint8_t> actor,
           ChildTrackState& state, TimelinePlaybackHost& host) {
  if (host.SpawnChild(target, actor)) {
    state.child_count =
        static_cast<std::uint8_t>((state.child_count + 1) & kChildCountMask);
  }
}

// A track of `kind` counting `keys`; nullopt past the header's byte.
[[nodiscard]] std::optional<TimelineTrackShape> ShapeWithKeys(
    std::uint8_t kind, std::size_t keys) {
  if (keys > kMaxTrackKeys) return std::nullopt;
  return TimelineTrackShape{.kind = kind,
                            .key_count = static_cast<std::uint8_t>(keys)};
}
}  // namespace

std::optional<TimelineTrackKind> TimelineTrackKindOf(std::uint8_t kind) {
  constexpr auto kFirst =
      static_cast<std::uint8_t>(TimelineTrackKind::kParticleEmission);
  constexpr auto kLast =
      static_cast<std::uint8_t>(TimelineTrackKind::kCameraShake);
  // Kind 11 has no track.
  constexpr auto kUnused =
      static_cast<std::uint8_t>(TimelineTrackKind::kBackgroundColour) + 1;
  if (kind < kFirst || kind > kLast || kind == kUnused) return std::nullopt;
  return static_cast<TimelineTrackKind>(kind);
}

std::optional<TimelineTrackShape> TimelineTrackShapeOf(
    const Content::EffectTrack& track) {
  return std::visit(
      [](const auto& typed) -> std::optional<TimelineTrackShape> {
        using Track = std::decay_t<decltype(typed)>;
        if constexpr (kIsTrack<Track, Content::EffectParticleTrack>) {
          return ShapeWithKeys(KindValue(TimelineTrackKind::kParticleEmission),
                               typed.keys.size());
        } else if constexpr (kIsTrack<Track, Content::EffectSoundTrack>) {
          return ShapeWithKeys(KindValue(TimelineTrackKind::kSound),
                               typed.keys.size());
        } else if constexpr (kIsTrack<Track, Content::EffectChildTrack>) {
          return TimelineTrackShape{
              .kind = KindValue(TimelineTrackKind::kChildEffects),
              .key_count = kChildTrackKeys};
        } else if constexpr (kIsTrack<Track, Content::EffectRendererTrack>) {
          return ShapeWithKeys(KindValue(TimelineTrackKind::kRenderer),
                               typed.keys.size());
        } else if constexpr (kIsTrack<Track, Content::EffectVibrationTrack>) {
          return ShapeWithKeys(KindValue(TimelineTrackKind::kVibration),
                               typed.keys.size());
        } else if constexpr (kIsTrack<Track, Content::EffectColourTrack>) {
          using Target = Content::EffectColourTarget;
          const auto target = static_cast<std::uint8_t>(typed.target);
          constexpr auto kLastTarget =
              static_cast<std::uint8_t>(Target::kBackground);
          if (target > kLastTarget) return std::nullopt;
          return ShapeWithKeys(
              static_cast<std::uint8_t>(
                  KindValue(TimelineTrackKind::kSourceActorColour) + target),
              typed.keys.size());
        } else if constexpr (kIsTrack<Track, Content::EffectActionTrack>) {
          return ShapeWithKeys(KindValue(TimelineTrackKind::kActionControl),
                               typed.keys.size());
        } else if constexpr (kIsTrack<Track, Content::EffectShakeTrack>) {
          return ShapeWithKeys(KindValue(TimelineTrackKind::kCameraShake),
                               typed.keys.size());
        } else {
          static_assert(kIsTrack<Track, Content::EffectIdleTrack>);
          return TimelineTrackShape{.kind = typed.kind,
                                    .key_count = typed.key_count};
        }
      },
      track);
}

ParticleEmission ParticleEmissionOf(const Content::EffectParticleKey& key) {
  return {.event = key.particle,
          .transparency = key.transparency,
          .variant = key.variant};
}

ShakeChannels ShakeChannelsOf(const Content::EffectShakeKey& key) {
  return {.mask = key.channels,
          .shape = key.curve,
          .amplitude = key.amplitude,
          .step_uses_curve = key.step_uses_curve,
          .step = key.step,
          .random_uses_curve = key.random_uses_curve,
          .random = key.random};
}

std::optional<std::uint8_t> EventActorOf(const Content::EffectChildKey& key,
                                         std::uint8_t slot) {
  if (slot < Content::kEffectChildActors) return key.actors.at(slot);
  switch (slot) {
    case kFinalActorSlot:
      return key.final_actor;
    case kFrameSlot:
      return key.frame;
    case kDelaySlot:
      return key.delay;
    default:
      return std::nullopt;
  }
}

// decomp: func_800D57FC (src/BATTLE/BATTLE.PRG/5BF94.c:6944)
TrackStep TickParticleEmissionTrack(const Content::EffectParticleKey& key,
                                    std::int16_t timeline_frame,
                                    TrackTimers& timers,
                                    TimelinePlaybackHost& host) {
  if (timeline_frame < static_cast<int>(key.due)) return TrackStep::kContinue;
  host.SampleCurves(timers.curve_frame);
  host.EmitParticles(ParticleEmissionOf(key));
  timers.curve_frame = Wrapped(timers.curve_frame + 1);
  if (!host.FrameHeld()) timers.key_timer = Wrapped(timers.key_timer - 1);
  if (timers.key_timer != 0) return TrackStep::kContinue;
  timers.curve_frame = 0;
  return TrackStep::kNextKey;
}

// decomp: func_800D5904 (src/BATTLE/BATTLE.PRG/5BF94.c:6968)
TrackStep TickSoundTrack(const Content::EffectSoundKey& key,
                         std::int16_t timeline_frame,
                         std::int32_t stream_handle,
                         TimelinePlaybackHost& host) {
  if (!DueOn(key.due, timeline_frame)) return TrackStep::kContinue;
  if (key.source == Content::EffectSoundSource::kPackage) {
    if (stream_handle != 0) host.PlayStream(stream_handle);
    return TrackStep::kNextKey;
  }
  const std::int32_t group = key.source == Content::EffectSoundSource::kShared
                                 ? Audio::kSharedEffectTags
                                 : Audio::kRoomSfxBankEffectTags;
  if (key.position == Content::EffectSoundPosition::kCentre) {
    host.PlaySfx(group, key.sound);
    return TrackStep::kNextKey;
  }
  if (const auto translation = host.TransformTranslation(key.transform)) {
    host.PlayWorldSfx(group, key.sound,
                      {.x = Wrapped(translation->x),
                       .y = Wrapped(translation->y),
                       .z = Wrapped(translation->z)});
  }
  return TrackStep::kNextKey;
}

// decomp: func_800D5A98 (src/BATTLE/BATTLE.PRG/5BF94.c:6999)
TrackStep TickChildEffectTrack(const Content::EffectChildKey& key,
                               std::int16_t timeline_frame,
                               std::span<const ChildTarget> targets,
                               ChildTrackState& state,
                               TimelinePlaybackHost& host) {
  if (timeline_frame < key.frame) return TrackStep::kContinue;
  if (state.index < 0) return TrackStep::kEnd;
  const auto count = static_cast<int>(targets.size());
  if (state.index < count) {
    while (state.delay == 0) {
      const auto target = static_cast<std::size_t>(state.index);
      const ChildTarget& endpoint = targets[target];
      const auto actor = endpoint.type == kActorPartEndpoint
                             ? EventActorOf(key, endpoint.event_actor_slot)
                             : std::optional<std::uint8_t>{key.actors.front()};
      Spawn(target, actor, state, host);
      state.index = Wrapped(state.index + 1);
      if (state.index == count) break;
      state.delay = Wrapped(state.delay + key.delay);
    }
    if (state.delay != 0) state.delay = Wrapped(state.delay - 1);
    return TrackStep::kContinue;
  }
  if (state.index != count) return TrackStep::kEnd;
  if (state.child_count == 0) {
    Spawn(0, key.final_actor, state, host);
    state.index = Wrapped(state.index + 1);
  }
  return TrackStep::kContinue;
}

// decomp: func_800D5D74 (src/BATTLE/BATTLE.PRG/5BF94.c:7063)
TrackStep TickRendererTrack(const Content::EffectRendererKey& key,
                            std::int16_t timeline_frame,
                            TimelinePlaybackHost& host) {
  if (!DueOn(key.due, timeline_frame)) return TrackStep::kContinue;
  host.AttachRenderer(key.renderer, static_cast<std::int32_t>(key.parameter));
  return TrackStep::kNextKey;
}

// decomp: func_800D5E00 (src/BATTLE/BATTLE.PRG/5BF94.c:7075)
TrackStep TickVibrationTrack(const Content::EffectVibrationKey& key,
                             std::int16_t timeline_frame,
                             const VibrationEndpoints& endpoints,
                             TimelinePlaybackHost& host) {
  if (!DueOn(key.due, timeline_frame)) return TrackStep::kContinue;
  if (VibrationAllowed(key.audience, endpoints)) host.Vibrate(key.pattern);
  return TrackStep::kNextKey;
}

// decomp: func_800D6A18 (src/BATTLE/BATTLE.PRG/5BF94.c:7416)
TrackStep TickCameraShakeTrack(const Content::EffectShakeKey& key,
                               const Content::EffectShakeKey& first,
                               std::int16_t timeline_frame,
                               std::int16_t& key_timer,
                               TimelinePlaybackHost& host) {
  const auto due = static_cast<int>(key.due);
  if (timeline_frame < due) return TrackStep::kContinue;
  if (DueOn(due, timeline_frame)) host.ShakeCamera(ShakeChannelsOf(first));
  key_timer = Wrapped(key_timer - 1);
  return key_timer != 0 ? TrackStep::kContinue : TrackStep::kNextKey;
}

// decomp: func_800D6AEC (src/BATTLE/BATTLE.PRG/5BF94.c:7436)
void TickEffectTimeline(TimelineProgress& progress, TimelineRunner& runner) {
  for (std::size_t track = 0; track < progress.track_count; ++track) {
    const std::uint32_t bit = 1U << (track & kActivityBitMask);
    if ((progress.active_tracks & bit) == 0) continue;
    const std::uint8_t raw_kind = runner.KindOf(track);
    const auto kind = TimelineTrackKindOf(raw_kind);
    bool running = false;
    if (kind) {
      const bool all_targets = *kind == TimelineTrackKind::kTargetActorColour &&
                               (runner.Flags() & kTimelineHasChildTracks) != 0;
      running = runner.Tick(track, *kind, all_targets);
    } else {
      runner.UnknownKind(track, raw_kind);
    }
    if (!running) progress.active_tracks &= ~bit;
  }
  if ((runner.Flags() & kTimelineFrameHeld) == 0) {
    progress.frame = Wrapped(progress.frame + 1);
  }
}

// decomp: func_800D55A4 (src/BATTLE/BATTLE.PRG/5BF94.c:6879)
LoadedTimeline LoadEffectTimeline(std::uint8_t track_count,
                                  TimelineLoadHost& host) {
  LoadedTimeline loaded{.track_count = track_count};
  bool child_tracks = false;
  for (std::size_t track = 0; track < track_count; ++track) {
    const TimelineTrackShape shape = host.TrackShape(track);
    if (shape.kind == KindValue(TimelineTrackKind::kChildEffects)) {
      child_tracks = true;
    }
    host.StartTrack(track, {.shape = shape});
    loaded.active_tracks |= 1U << (track & kActivityBitMask);
  }
  loaded.flags = child_tracks ? kTimelineHasChildTracks : 0;
  return loaded;
}
}  // namespace VS::Effects
