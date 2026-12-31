// Hand-maintained (tools/port/owned.csv).
// Binds the typed event script effect commands and frame updates
// (ScriptEffectCommands.cpp) to the event VM's opcode slots and frame update,
// the effect runtime, the controller vibration, the weapon trails, the screen
// effects, the splash image layers, the weather and the field overlay.
#include "Event/ScriptEffectCommandsLive.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <span>
#include <vector>

#include "Actors/ActorRecord.hpp"
#include "Actors/ActorStateLive.hpp"
#include "Battle/Actor.hpp"
#include "Core/Diagnostics.hpp"
#include "Effects/BoneTrailLive.hpp"
#include "Effects/EffectRuntimeLive.hpp"
#include "Effects/PrimaryEffectLive.hpp"
#include "Effects/Runtime.hpp"
#include "Effects/ScreenDistortion/ScreenOverlaysLive.hpp"
#include "Effects/ScreenEffectState.hpp"
#include "Effects/ScriptedEffectTriggersLive.hpp"
#include "Event/InterpolationCurveLive.hpp"
#include "Event/ScriptEffectCommands.hpp"
#include "Event/ScriptEffectOpcodes.hpp"
#include "Event/ScriptEffects.hpp"
#include "Event/ScriptField.hpp"
#include "Event/ScriptProgram.hpp"
#include "Event/ScriptScreen.hpp"
#include "Event/ScriptVmLive.hpp"
#include "Event/ScriptVmLiveState.hpp"
#include "Event/Splash.hpp"
#include "Event/Weather.hpp"
#include "Field/EnvironmentLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Input/ControllerLive.hpp"
#include "Render/Display.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/GimImagesLive.hpp"
#include "State/Timers.hpp"

namespace {
namespace event = VS::Event;

static_assert(std::size(VS::Actors::actorRecords) >=
              static_cast<std::size_t>(event::kEffectActorSlots));
static_assert(std::size(VS::Field::gimmickInstances) >=
              static_cast<std::size_t>(event::kEffectActorSlots));
static_assert(event::kSplashTweenExtent >= event::kImageTweenCount);

// The controller plays all motors and the script owns the request.
constexpr std::uint32_t kAllMotors = 0xFF;
constexpr int kScriptVibrationOwner = 2;

const char* RefusalText(event::ScriptEffectRefusal refusal) {
  switch (refusal) {
    case event::ScriptEffectRefusal::kVibrationPattern:
      return "a vibration pattern past the loaded patterns";
  }
  return "an unknown request";
}

class LiveScriptEffectHost final : public event::ScriptEffectHost {
 public:
  void Refuse(event::ScriptEffectRefusal refusal, int value) override {
    VS::Core::Warnf("event", "Script effect command refused %s (%d)",
                    RefusalText(refusal), value);
  }

  [[nodiscard]] int ResolveActor(std::uint16_t reference) override {
    return VS::Event::ResolveLiveScriptActorReference(reference);
  }
  [[nodiscard]] bool SkipActive() const override {
    return event::LiveCutsceneSkipping();
  }
  // The core checks the actor against kEffectActorSlots first.
  [[nodiscard]] event::EffectActorSlot ActorSlot(int actor) const override {
    const VS::Battle::Actor* target = VS::Actors::LiveActorAtSlot(actor);
    return {.battle_actor = target != nullptr,
            .model_id = target != nullptr ? target->model_id
                                          : static_cast<std::uint16_t>(0),
            .occupied = VS::Actors::actorRecords[actor] != nullptr ||
                        VS::Field::gimmickInstances[actor] != nullptr};
  }

  void ReportUnavailableActor(int effect, std::uint16_t selector,
                              int actor) override {
    VS::Core::Errorf(
        "event", "effect=%d awaits unavailable actor selector=0x%04X slot=%d",
        effect, static_cast<unsigned>(selector), actor);
  }
  // A model no actor has resolves to slot 1 and a slot reference is used
  // unchecked; the effect starts at once and its reads of the empty slot
  // leave its target-dependent tracks at their defaults.
  void ReportAbsentActor(int effect, std::uint16_t selector,
                         int actor) override {
    VS::Core::Debugf(
        "event", "effect=%d absent actor selector=0x%04X targets empty slot %d",
        effect, static_cast<unsigned>(selector), actor);
  }
  void StartActorEffect(int effect, int actor) override {
    VS::Effects::LiveStartScriptedActorEffect(effect, actor);
  }
  void ReleaseEffectTrigger(int track) override {
    VS::Effects::LiveReleaseScriptedEffectTrigger(track);
  }
  void RequeueEffectTrack(int track) override {
    VS::Effects::LiveRequeueEffectTrack(track);
  }
  void ClearPrimaryEffects() override {
    VS::Effects::LiveClearPrimaryEffects();
  }
  [[nodiscard]] int EffectPlaybackState() override {
    return VS::Effects::LiveScriptedEffectPlaybackState();
  }
  [[nodiscard]] bool EffectTriggerReady() override {
    return VS::Effects::LiveIsScriptedEffectTriggerReady() == 1;
  }
  [[nodiscard]] bool EffectWaitPending() const override {
    return event::isEffectWaitPending != 0;
  }
  void SetEffectWaitPending(bool pending) override {
    event::isEffectWaitPending = pending ? 1 : 0;
  }

  [[nodiscard]] bool VibrationPatternLoaded(int pattern) const override {
    const auto lease = event::LeaseLiveScriptData();
    return lease && event::ProgramVibration(**lease, pattern) != nullptr;
  }
  // Every request owns a copy of the pattern, buffered or not, so no request
  // reads the script after it is released.
  void StartVibrationPattern(int pattern, bool /*buffered*/) override {
    const auto lease = event::LeaseLiveScriptData();
    if (!lease) {
      Refuse(event::ScriptEffectRefusal::kVibrationPattern, pattern);
      return;
    }
    const VS::Input::VibrationSteps* const steps =
        event::ProgramVibration(**lease, pattern);
    if (steps == nullptr) {
      Refuse(event::ScriptEffectRefusal::kVibrationPattern, pattern);
      return;
    }
    static_cast<void>(VS::Input::StartLiveOwnedVibrationSteps(
        *steps, kAllMotors, kScriptVibrationOwner));
  }
  void StopVibration() override {
    static_cast<void>(
        VS::Input::StopLiveVibrationPatterns(0, kScriptVibrationOwner));
  }

  void StartWeaponTrail(int actor, int bone) override {
    VS::Effects::LiveStartWeaponTrail(actor, bone);
  }
  void FadeWeaponTrails(int /*actor*/, int /*bone*/) override {
    VS::Effects::LiveFadeWeaponTrails();
  }

  [[nodiscard]] bool ScreenEffectsLoading() const override {
    return VS::Effects::screenEffectOverlay != nullptr &&
           VS::Effects::screenEffectOverlay->loading != 0;
  }
  void AcquireScreenEffects() override {
    VS::Effects::ScreenDistortion::AcquireLiveScreenOverlay();
  }
  void ReleaseScreenEffects() override {
    VS::Effects::ScreenDistortion::ReleaseLiveScreenOverlay();
  }
  void SetDistortionLayer(int layer) override {
    VS::Effects::ScreenDistortion::SetLiveFeedbackLayer(layer);
  }
  void SetScanlineOverlay(std::uint8_t enabled) override {
    event::isScanlineOverlayEnabled = enabled;
  }
};

using Handler = event::ScriptStep (*)(const event::ScriptCommand&,
                                      event::ScriptEffectHost&);

event::ScriptFlow RunCommand(Handler handler,
                             const event::ScriptInstruction& instruction) {
  LiveScriptEffectHost host;
  return event::FlowOf(handler(instruction.command, host));
}

class LiveScanlineCanvas final : public event::ScanlineCanvas {
 public:
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the line fields.
  void DrawSubtractiveLine(int y, int width, int grey) override {
    const auto level = static_cast<std::uint8_t>(grey);
    const auto row = static_cast<std::int16_t>(y);
    lines.push_back(
        {.material = {.semi_transparent = true,
                      .solid_blend = VS::Render::BlendMode::kSubtract,
                      .dither = false},
         .corner_count = VS::Render::kFieldLineEndpoints,
         .corners = {
             {{0, row, level, level, level},
              {static_cast<std::int16_t>(width), row, level, level, level}}}});
  }
  std::vector<VS::Render::DrawPolygon> lines;
};

class LiveImageTweenHost final : public event::ImageTweenHost {
 public:
  [[nodiscard]] int EaseFraction(int mode, int frame, int duration) override {
    return VS::Event::EvaluateInterpolationCurveEntry(
        static_cast<std::int16_t>(mode), static_cast<std::int16_t>(frame),
        static_cast<std::int16_t>(duration));
  }
  void PlaceImageLayer(int layer,
                       const event::ImageLayerPlacement& placement) override {
    VS::Render::PlaceLiveGimLayer(layer, placement.x, placement.y,
                                  placement.scale, placement.brightness);
  }
};

event::SplashTween FromRecord(const event::SplashTweenRecord& record) {
  return {.easing_mode = record.easing_mode,
          .elapsed = record.elapsed_frames,
          .duration = record.duration_frames,
          .start_x = record.start_x,
          .start_y = record.start_y,
          .delta_x = record.delta_x,
          .delta_y = record.delta_y,
          .start_scale = record.start_scale_fixed12,
          .delta_scale = record.delta_scale_fixed12,
          .start_brightness = record.start_brightness,
          .delta_brightness = record.delta_brightness};
}

event::WeatherTween FromRecord(const event::WeatherTweenRecord& record) {
  return {.elapsed = record.elapsed_frames,
          .duration = record.duration_frames,
          .wind_direction = record.wind_direction,
          .start_wind_direction = record.start_wind_direction,
          .delta_wind_direction = record.delta_wind_direction,
          .wind_strength = record.wind_strength,
          .start_wind_strength = record.start_wind_strength,
          .delta_wind_strength = record.delta_wind_strength,
          .intensity = record.intensity,
          .start_intensity = record.start_intensity,
          .delta_intensity = record.delta_intensity};
}
}  // namespace

namespace VS::Event {

void DrawLiveScanlineOverlay() {
  LiveScanlineCanvas canvas;
  canvas.lines.reserve((VS::Render::viewportHeight + 1U) / 2);
  scanlineOverlayFrame =
      DrawEventScanlineOverlay(scanlineOverlayFrame, VS::Render::viewportWidth,
                               VS::Render::viewportHeight, canvas);
  if (!canvas.lines.empty() &&
      !Render::SubmitFieldOverlay(Render::OverlayLayer::kMenuFront,
                                  canvas.lines, Render::OverlaySpace::kScene)) {
    Core::Errorf("event", "field refused the scanline overlay");
  }
}

void UpdateLiveImageTweens() {
  std::array<SplashTween, kImageTweenCount> tweens{};
  for (std::size_t i = 0; i < tweens.size(); ++i) {
    tweens[i] = FromRecord(splashTweens[i]);
  }
  LiveImageTweenHost host;
  UpdateEventImageTweens(tweens, VS::State::tickSpeed, host);
  for (std::size_t i = 0; i < tweens.size(); ++i) {
    splashTweens[i].elapsed_frames = tweens[i].elapsed;
    splashTweens[i].duration_frames = tweens[i].duration;
  }
}

void UpdateLiveWeatherTween() {
  WeatherTween tween = FromRecord(weatherTween);
  if (!UpdateEventWeatherTween(tween)) {
    return;
  }
  weatherTween.elapsed_frames = tween.elapsed;
  weatherTween.duration_frames = tween.duration;
  weatherTween.wind_direction = tween.wind_direction;
  weatherTween.wind_strength = tween.wind_strength;
  weatherTween.intensity = tween.intensity;
  Field::LiveSetWeatherWindAngles(tween.wind_direction, tween.wind_strength);
  Field::LiveSetWeatherIntensity(tween.intensity);
}

SplashTween LiveSplashTween(int layer) {
  if (layer < 0 || static_cast<std::size_t>(layer) >= kSplashTweenExtent) {
    return {};
  }
  return FromRecord(splashTweens[static_cast<std::size_t>(layer)]);
}

void SetLiveSplashTween(int layer, const SplashTween& tween) {
  if (layer < 0 || static_cast<std::size_t>(layer) >= kSplashTweenExtent) {
    return;
  }
  SplashTweenRecord& record = splashTweens[static_cast<std::size_t>(layer)];
  record.easing_mode = tween.easing_mode;
  record.elapsed_frames = tween.elapsed;
  record.duration_frames = tween.duration;
  record.start_x = tween.start_x;
  record.start_y = tween.start_y;
  record.delta_x = tween.delta_x;
  record.delta_y = tween.delta_y;
  record.start_scale_fixed12 = tween.start_scale;
  record.delta_scale_fixed12 = tween.delta_scale;
  record.start_brightness = tween.start_brightness;
  record.delta_brightness = tween.delta_brightness;
}

WeatherTween LiveWeatherTween() { return FromRecord(weatherTween); }

void StoreLiveWeatherTween(const WeatherTween& tween) {
  weatherTween.elapsed_frames = tween.elapsed;
  weatherTween.duration_frames = tween.duration;
  weatherTween.wind_direction = tween.wind_direction;
  weatherTween.start_wind_direction = tween.start_wind_direction;
  weatherTween.delta_wind_direction = tween.delta_wind_direction;
  weatherTween.wind_strength = tween.wind_strength;
  weatherTween.start_wind_strength = tween.start_wind_strength;
  weatherTween.delta_wind_strength = tween.delta_wind_strength;
  weatherTween.intensity = tween.intensity;
  weatherTween.start_intensity = tween.start_intensity;
  weatherTween.delta_intensity = tween.delta_intensity;
}

void ResetLiveEventImageTweens() {
  weatherTween = {};
  for (SplashTweenRecord& record : splashTweens) record = {};
}

}  // namespace VS::Event

// decomp: vs_battle_script_A0 (src/BATTLE/BATTLE.PRG/4DEA8.c:3102; was
// func_800BA8BC), opcode 0xA0
VS::Event::ScriptFlow VS::Event::CommandPlayActorEffectOpcode(
    const ScriptInstruction& instruction, ScriptVmHost&) {
  return RunCommand(event::CommandPlayActorEffect, instruction);
}

// decomp: vs_battle_script_A1 (src/BATTLE/BATTLE.PRG/4DEA8.c:3108; was
// func_800BA90C), opcode 0xA1
VS::Event::ScriptFlow VS::Event::CommandAdvanceEffectStageOpcode(
    const ScriptInstruction& instruction, ScriptVmHost&) {
  return RunCommand(event::CommandAdvanceEffectStage, instruction);
}

// decomp: vs_battle_script_A2 (src/BATTLE/BATTLE.PRG/4DEA8.c:3117; was
// func_800BA94C), opcode 0xA2
VS::Event::ScriptFlow VS::Event::CommandWaitEffectStateOpcode(
    const ScriptInstruction& instruction, ScriptVmHost&) {
  return RunCommand(event::CommandWaitEffectState, instruction);
}

// decomp: vs_battle_script_A3 (src/BATTLE/BATTLE.PRG/4DEA8.c:3134; was
// func_800BAA04), opcode 0xA3
VS::Event::ScriptFlow VS::Event::CommandYieldEffectReleaseOpcode(
    const ScriptInstruction& instruction, ScriptVmHost&) {
  return RunCommand(event::CommandYieldEffectRelease, instruction);
}

// decomp: vs_battle_script_A4 (src/BATTLE/BATTLE.PRG/4DEA8.c:3140; was
// func_800BAA34), opcode 0xA4
VS::Event::ScriptFlow VS::Event::CommandWaitEffectContinuationOpcode(
    const ScriptInstruction& instruction, ScriptVmHost&) {
  return RunCommand(event::CommandWaitEffectContinuation, instruction);
}

// decomp: vs_battle_script_A5 (src/BATTLE/BATTLE.PRG/4DEA8.c:3145; was
// func_800BAA58), opcode 0xA5
VS::Event::ScriptFlow VS::Event::CommandWaitEffectReleaseOpcode(
    const ScriptInstruction& instruction, ScriptVmHost&) {
  return RunCommand(event::CommandWaitEffectRelease, instruction);
}

// decomp: vs_battle_script_A6 (src/BATTLE/BATTLE.PRG/4DEA8.c:3157; was
// func_800BAACC), opcode 0xA6
VS::Event::ScriptFlow VS::Event::CommandMarkEffectStageReadyOpcode(
    const ScriptInstruction& instruction, ScriptVmHost&) {
  return RunCommand(event::CommandMarkEffectStageReady, instruction);
}

// decomp: vs_battle_script_A9 (src/BATTLE/BATTLE.PRG/4DEA8.c:3169; was
// func_800BAB14), opcode 0xA9
VS::Event::ScriptFlow VS::Event::CommandPlayVibrationPatternOpcode(
    const ScriptInstruction& instruction, ScriptVmHost&) {
  return RunCommand(event::CommandPlayVibrationPattern, instruction);
}

// decomp: vs_battle_script_AA (src/BATTLE/BATTLE.PRG/4DEA8.c:3187; was
// func_800BABCC), opcode 0xAA
VS::Event::ScriptFlow VS::Event::CommandSetActorTrailOpcode(
    const ScriptInstruction& instruction, ScriptVmHost&) {
  return RunCommand(event::CommandSetActorTrail, instruction);
}

// decomp: vs_battle_script_B8 (src/BATTLE/BATTLE.PRG/4DEA8.c:3382; was
// func_800BB288), opcode 0xB8
VS::Event::ScriptFlow VS::Event::CommandWaitScreenEffectLoadOpcode(
    const ScriptInstruction& instruction, ScriptVmHost&) {
  return RunCommand(event::CommandWaitScreenEffectLoad, instruction);
}

// decomp: vs_battle_script_BB (src/BATTLE/BATTLE.PRG/4DEA8.c:3390; was
// func_800BB2B8), opcode 0xBB
VS::Event::ScriptFlow VS::Event::CommandSetScreenDistortionOpcode(
    const ScriptInstruction& instruction, ScriptVmHost&) {
  return RunCommand(event::CommandSetScreenDistortion, instruction);
}

// decomp: vs_battle_script_BC (src/BATTLE/BATTLE.PRG/4DEA8.c:3396; was
// func_800BB2E4), opcode 0xBC
VS::Event::ScriptFlow VS::Event::CommandLoadScreenEffectsOpcode(
    const ScriptInstruction& instruction, ScriptVmHost&) {
  return RunCommand(event::CommandLoadScreenEffects, instruction);
}

// decomp: vs_battle_script_BD (src/BATTLE/BATTLE.PRG/4DEA8.c:3402; was
// func_800BB304), opcode 0xBD
VS::Event::ScriptFlow VS::Event::CommandReservedScreenEffectOpcode(
    const ScriptInstruction& instruction, ScriptVmHost&) {
  return RunCommand(event::CommandReservedScreenEffect, instruction);
}

// decomp: vs_battle_script_BE (src/BATTLE/BATTLE.PRG/4DEA8.c:3404; was
// func_800BB30C), opcode 0xBE
VS::Event::ScriptFlow VS::Event::CommandFreeScreenEffectsOpcode(
    const ScriptInstruction& instruction, ScriptVmHost&) {
  return RunCommand(event::CommandFreeScreenEffects, instruction);
}

// decomp: vs_battle_script_F3 (src/BATTLE/BATTLE.PRG/4DEA8.c:3470; was
// func_800BB4F0), opcode 0xF3
VS::Event::ScriptFlow VS::Event::CommandSetScanlineOverlayOpcode(
    const ScriptInstruction& instruction, ScriptVmHost&) {
  return RunCommand(event::CommandSetScanlineOverlay, instruction);
}
