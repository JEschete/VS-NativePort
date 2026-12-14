// Hand-maintained (tools/port/owned.csv).
#include "Effects/TimelineTracks.hpp"

#include <cstdint>
#include <optional>
#include <span>

#include "Content/EffectPackage.hpp"
#include "Effects/TimelineCommands.hpp"
#include "Effects/Transforms.hpp"

namespace VS::Effects {
namespace {
[[nodiscard]] constexpr TimelineKeySetup SetupOf(std::uint8_t kind) {
  switch (kind) {
    case kParticleEmissionTrack:
      return TimelineKeySetup::kParticleEmission;
    case kCameraShakeTrack:
      return TimelineKeySetup::kCameraShake;
    default:
      return TimelineKeySetup::kNone;
  }
}

// The colour key's due frame against the timeline's.
[[nodiscard]] constexpr bool DueOn(const Content::EffectColourKey& key,
                                   std::int16_t timeline_frame) {
  return key.due == timeline_frame;
}

// Shifts a visible actor endpoint's colours; other endpoints are skipped.
void ShiftEndpoint(const CommandEndpoint& endpoint, const ColourShift& shift,
                   ColourTrackHost& host) {
  if (endpoint.type != kActorPartEndpoint) return;
  if (host.ActorVisible(endpoint.actor)) {
    host.ShiftActorColours(endpoint.actor, shift);
  }
}
}  // namespace

// decomp: func_800D5780 (src/BATTLE/BATTLE.PRG/5BF94.c:6927)
std::optional<TimelineKeyAdvance> AdvanceTimelineKey(std::int16_t key_index,
                                                     std::uint8_t key_count,
                                                     std::uint8_t kind) {
  const int next = key_index + 1;
  if (next >= key_count) return std::nullopt;
  return TimelineKeyAdvance{.key_index = static_cast<std::int16_t>(next),
                            .setup = SetupOf(kind)};
}

// decomp: func_800D5700 (src/BATTLE/BATTLE.PRG/5BF94.c:6914)
ParticleKeyTiming ParticleKeyTimingOf(const Content::EffectParticleKey& key) {
  return {.timer = static_cast<std::int16_t>(key.duration),
          .parameter = static_cast<std::int32_t>(key.particle)};
}

// decomp: func_800D5738 (src/BATTLE/BATTLE.PRG/5BF94.c:6921)
std::int16_t ShakeKeyTimer(const Content::EffectShakeKey& key,
                           const CurveDuration& duration) {
  return static_cast<std::int16_t>(duration(key.curve));
}

ColourShift ColourShiftOf(const Content::EffectColourKey& key) {
  return {.mode = key.mode,
          .duration = key.duration,
          .red = static_cast<std::int16_t>(key.red),
          .green = static_cast<std::int16_t>(key.green),
          .blue = static_cast<std::int16_t>(key.blue)};
}

// decomp: func_800D5F8C (src/BATTLE/BATTLE.PRG/5BF94.c:7122)
bool TickSourceActorColourTrack(const Content::EffectColourKey& key,
                                std::int16_t timeline_frame,
                                const CommandEndpoint& emit_from,
                                ColourTrackHost& host) {
  if (!DueOn(key, timeline_frame)) return true;
  ShiftEndpoint(emit_from, ColourShiftOf(key), host);
  return host.AdvanceKey();
}

// decomp: func_800D6048 (src/BATTLE/BATTLE.PRG/5BF94.c:7138)
bool TickTargetActorColourTrack(const Content::EffectColourKey& key,
                                std::int16_t timeline_frame,
                                std::span<const CommandEndpoint> action_targets,
                                const CommandEndpoint& emit_to,
                                bool all_targets, ColourTrackHost& host) {
  if (!DueOn(key, timeline_frame)) return true;
  const ColourShift shift = ColourShiftOf(key);
  if (all_targets) {
    for (const CommandEndpoint& target : action_targets) {
      ShiftEndpoint(target, shift, host);
    }
  } else {
    ShiftEndpoint(emit_to, shift, host);
  }
  return host.AdvanceKey();
}

// decomp: func_800D61AC (src/BATTLE/BATTLE.PRG/5BF94.c:7166)
bool TickOtherActorColourTrack(const Content::EffectColourKey& key,
                               std::int16_t timeline_frame,
                               std::span<const std::uint8_t> other_actors,
                               ColourTrackHost& host) {
  if (!DueOn(key, timeline_frame)) return true;
  const ColourShift shift = ColourShiftOf(key);
  for (const std::uint8_t actor : other_actors) {
    if (host.ActorVisible(actor)) host.ShiftActorColours(actor, shift);
  }
  return host.AdvanceKey();
}

// decomp: func_800D6298 (src/BATTLE/BATTLE.PRG/5BF94.c:7183)
bool TickSceneColourTrack(const Content::EffectColourKey& key,
                          std::int16_t timeline_frame, ColourTrackHost& host) {
  if (!DueOn(key, timeline_frame)) return true;
  host.ShiftSceneColours(ColourShiftOf(key));
  return host.AdvanceKey();
}

// decomp: func_800D6310 (src/BATTLE/BATTLE.PRG/5BF94.c:7195)
bool TickBackgroundColourTrack(const Content::EffectColourKey& key,
                               std::int16_t timeline_frame,
                               ColourTrackHost& host) {
  if (!DueOn(key, timeline_frame)) return true;
  host.ShiftBackgroundColours(ColourShiftOf(key));
  return host.AdvanceKey();
}
}  // namespace VS::Effects
