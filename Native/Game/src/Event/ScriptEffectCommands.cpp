// Hand-maintained (tools/port/owned.csv).
#include "Event/ScriptEffectCommands.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace VS::Event {
namespace {

// Actor effect selectors: the top 4 bits pick how the rest names an actor.
// A model reference resolves to slot 1 when no actor has the model.
constexpr unsigned kReferenceTypeShift = 12;
constexpr unsigned kModelReference = 0;
constexpr unsigned kSlotReference = 1;
constexpr int kModelNotFoundSlot = 1;
constexpr int kNoActor = -1;

constexpr unsigned kVibrationPatternMask = 0x7;

// Tween fractions are 4096ths; weather wind directions wrap a turn.
constexpr unsigned kFractionShift = 12;
constexpr int kDirectionMask = 0xFFF;

[[nodiscard]] ScriptStep HoldWhile(bool busy) {
  return busy ? ScriptStep::kHold : ScriptStep::kAdvance;
}

// A release ends the thread's frame while a cutscene skip runs.
[[nodiscard]] ScriptStep AfterRelease(const ScriptEffectHost& host) {
  return host.SkipActive() ? ScriptStep::kAdvanceAndYield
                           : ScriptStep::kAdvance;
}

[[nodiscard]] bool SettledState(int state) {
  return state == kEffectStateIdle || state == kEffectStateFinished;
}

[[nodiscard]] int Eased(std::int16_t start, std::int16_t delta,
                        std::int16_t fraction) {
  return start + ((delta * fraction) >> kFractionShift);
}

}  // namespace

ScriptStep CommandPlayActorEffect(const ScriptCommand& command,
                                  ScriptEffectHost& host) {
  const int effect = command[EventArgumentSlot("play_actor_effect", "effect")];
  const auto selector = static_cast<std::uint16_t>(
      command[EventArgumentSlot("play_actor_effect", "actor")]);
  const unsigned reference_type = selector >> kReferenceTypeShift;
  const int actor =
      reference_type <= kSlotReference ? host.ResolveActor(selector) : kNoActor;
  const bool in_range =
      static_cast<unsigned>(actor) < static_cast<unsigned>(kEffectActorSlots);
  const EffectActorSlot slot =
      in_range ? host.ActorSlot(actor) : EffectActorSlot{};
  // A slot reference, or a model no actor has, targets an empty slot as
  // the original did: the effect starts and its target reads are no-ops.
  const bool absent_model =
      in_range && !slot.battle_actor && !slot.occupied &&
      (reference_type == kSlotReference || actor == kModelNotFoundSlot);
  const bool unavailable =
      !in_range ||
      (reference_type == kModelReference &&
       (!slot.battle_actor || slot.model_id != selector)) ||
      !slot.occupied;
  if (!absent_model && unavailable) {
    host.ReportUnavailableActor(effect, selector, actor);
    return ScriptStep::kHold;
  }
  if (absent_model) {
    host.ReportAbsentActor(effect, selector, actor);
  }
  host.StartActorEffect(effect, actor);
  return ScriptStep::kAdvance;
}

ScriptStep CommandAdvanceEffectStage(const ScriptCommand& command,
                                     ScriptEffectHost& host) {
  host.ReleaseEffectTrigger(
      command[EventArgumentSlot("advance_effect_stage", "track")]);
  if (host.SkipActive()) {
    host.ClearPrimaryEffects();
  }
  return ScriptStep::kAdvance;
}

ScriptStep CommandWaitEffectState(const ScriptCommand& command,
                                  ScriptEffectHost& host) {
  const int state =
      command[EventArgumentSlot("wait_for_effect_state", "state")];
  if (!host.SkipActive() || !SettledState(state)) {
    return HoldWhile(host.EffectPlaybackState() != state);
  }
  if (!host.EffectWaitPending()) {
    host.ClearPrimaryEffects();
    host.SetEffectWaitPending(true);
    return ScriptStep::kHold;
  }
  if (host.EffectPlaybackState() != state) {
    return ScriptStep::kHold;
  }
  host.SetEffectWaitPending(false);
  return ScriptStep::kAdvance;
}

ScriptStep CommandYieldEffectRelease(const ScriptCommand& /*command*/,
                                     ScriptEffectHost& host) {
  return AfterRelease(host);
}

ScriptStep CommandWaitEffectContinuation(const ScriptCommand& /*command*/,
                                         ScriptEffectHost& host) {
  return HoldWhile(!host.EffectTriggerReady());
}

ScriptStep CommandWaitEffectRelease(const ScriptCommand& /*command*/,
                                    ScriptEffectHost& host) {
  if (!host.EffectWaitPending()) {
    host.ClearPrimaryEffects();
    host.SetEffectWaitPending(true);
    return ScriptStep::kHold;
  }
  if (!SettledState(host.EffectPlaybackState())) {
    return ScriptStep::kHold;
  }
  host.SetEffectWaitPending(false);
  return ScriptStep::kAdvance;
}

ScriptStep CommandMarkEffectStageReady(const ScriptCommand& command,
                                       ScriptEffectHost& host) {
  host.RequeueEffectTrack(
      command[EventArgumentSlot("mark_effect_stage_ready", "track")]);
  return ScriptStep::kAdvance;
}

ScriptStep CommandPlayVibrationPattern(const ScriptCommand& command,
                                       ScriptEffectHost& host) {
  const auto selector = static_cast<std::uint8_t>(
      command[EventArgumentSlot("play_vibration_pattern", "pattern_selector")]);
  if (selector == kStopVibrationSelector) {
    host.StopVibration();
    return ScriptStep::kAdvance;
  }
  if ((selector & kBufferedVibrationBit) != 0) {
    // The original copied an absent pattern from a null pointer.
    const int pattern = static_cast<int>(selector & kVibrationPatternMask);
    if (!host.VibrationPatternLoaded(pattern)) {
      host.Refuse(ScriptEffectRefusal::kVibrationPattern, selector);
      return ScriptStep::kAdvance;
    }
    host.StartVibrationPattern(pattern, true);
    return ScriptStep::kAdvance;
  }
  if (selector >= kVibrationPatternCount) {
    host.Refuse(ScriptEffectRefusal::kVibrationPattern, selector);
    return ScriptStep::kAdvance;
  }
  if (host.VibrationPatternLoaded(selector)) {
    host.StartVibrationPattern(selector, false);
  }
  return ScriptStep::kAdvance;
}

ScriptStep CommandSetActorTrail(const ScriptCommand& command,
                                ScriptEffectHost& host) {
  const auto actor =
      static_cast<std::int16_t>(host.ResolveActor(static_cast<std::uint16_t>(
          command[EventArgumentSlot("set_actor_trail", "actor")])));
  const int bone = command[EventArgumentSlot("set_actor_trail", "bone")];
  if (command[EventArgumentSlot("set_actor_trail", "enabled")] != 0) {
    host.StartWeaponTrail(actor, bone);
  } else {
    host.FadeWeaponTrails(actor, bone);
  }
  return ScriptStep::kAdvance;
}

ScriptStep CommandWaitScreenEffectLoad(const ScriptCommand& /*command*/,
                                       ScriptEffectHost& host) {
  return HoldWhile(host.ScreenEffectsLoading());
}

ScriptStep CommandSetScreenDistortion(const ScriptCommand& command,
                                      ScriptEffectHost& host) {
  host.SetDistortionLayer(
      command[EventArgumentSlot("set_screen_feedback_layer", "layer")]);
  return ScriptStep::kAdvance;
}

ScriptStep CommandLoadScreenEffects(const ScriptCommand& /*command*/,
                                    ScriptEffectHost& host) {
  host.AcquireScreenEffects();
  return ScriptStep::kAdvance;
}

ScriptStep CommandReservedScreenEffect(const ScriptCommand& /*command*/,
                                       ScriptEffectHost& /*host*/) {
  return ScriptStep::kAdvance;
}

ScriptStep CommandFreeScreenEffects(const ScriptCommand& /*command*/,
                                    ScriptEffectHost& host) {
  host.ReleaseScreenEffects();
  return AfterRelease(host);
}

ScriptStep CommandSetScanlineOverlay(const ScriptCommand& command,
                                     ScriptEffectHost& host) {
  host.SetScanlineOverlay(static_cast<std::uint8_t>(
      command[EventArgumentSlot("set_scanline_overlay", "enabled")]));
  return ScriptStep::kAdvance;
}

std::uint16_t DrawEventScanlineOverlay(std::uint16_t frame, int width,
                                       int height, ScanlineCanvas& canvas) {
  const auto next = static_cast<std::uint16_t>(frame + 1);
  const int phase = next >> 1;
  for (int row = 0; row < height; ++row) {
    if (((row + phase) & 1) != 0) {
      canvas.DrawLine(row, width, kScanlineGrey);
    }
  }
  canvas.SetSubtractiveBlend();
  return next;
}

void UpdateEventImageTweens(std::span<SplashTween> tweens, int tick_speed,
                            ImageTweenHost& host) {
  const int step = tick_speed >> 1;
  int layer = 0;
  for (SplashTween& tween : tweens) {
    if (tween.duration != 0) {
      tween.elapsed = static_cast<std::uint8_t>(tween.elapsed + step);
      const auto fraction = static_cast<std::int16_t>(
          host.EaseFraction(tween.easing_mode, tween.elapsed, tween.duration));
      host.PlaceImageLayer(
          layer,
          ImageLayerPlacement{
              .x = Eased(tween.start_x, tween.delta_x, fraction),
              .y = Eased(tween.start_y, tween.delta_y, fraction),
              .scale = Eased(tween.start_scale, tween.delta_scale, fraction),
              .brightness = Eased(tween.start_brightness,
                                  tween.delta_brightness, fraction),
          });
      if (tween.elapsed >= tween.duration) {
        tween.duration = 0;
      }
    }
    ++layer;
  }
}

bool UpdateEventWeatherTween(WeatherTween& tween) {
  if (tween.duration == 0) {
    return false;
  }
  tween.elapsed = static_cast<std::uint8_t>(tween.elapsed + 1);
  const auto fraction = static_cast<std::int16_t>(
      (tween.elapsed << kFractionShift) / tween.duration);
  tween.wind_direction = static_cast<std::int16_t>(
      Eased(tween.start_wind_direction, tween.delta_wind_direction, fraction) &
      kDirectionMask);
  tween.wind_strength = static_cast<std::int16_t>(
      Eased(tween.start_wind_strength, tween.delta_wind_strength, fraction));
  tween.intensity = static_cast<std::int16_t>(
      Eased(tween.start_intensity, tween.delta_intensity, fraction));
  if (tween.elapsed == tween.duration) {
    tween.duration = 0;
  }
  return true;
}

}  // namespace VS::Event
