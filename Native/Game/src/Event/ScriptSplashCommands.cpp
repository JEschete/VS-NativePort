// Hand-maintained (tools/port/owned.csv).
#include "Event/ScriptSplashCommands.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>

#include "Event/ScriptCommand.hpp"
#include "Event/ScriptEffectCommands.hpp"
#include "Event/ScriptVm.hpp"

namespace VS::Event {
namespace {

constexpr EventOperationSlots kLoadImageOp{"load_splash_image"};
constexpr std::size_t kImageId = kLoadImageOp("image");
constexpr std::size_t kFirstPage = kLoadImageOp("first_texture_page");
constexpr EventOperationSlots kConfigureOp{"configure_splash_layer"};
constexpr std::size_t kConfigureLayer = kConfigureOp("layer");
constexpr std::size_t kConfigureRoutine = kConfigureOp("routine");
constexpr std::size_t kConfigureX = kConfigureOp("x");
constexpr std::size_t kConfigureY = kConfigureOp("y");
constexpr std::size_t kConfigureScale = kConfigureOp("scale");
constexpr std::size_t kConfigureBrightness = kConfigureOp("brightness");
constexpr EventOperationSlots kTweenOp{"tween_splash_layer"};
constexpr std::size_t kTweenX = kTweenOp("x");
constexpr std::size_t kTweenY = kTweenOp("y");
constexpr std::size_t kTweenScale = kTweenOp("scale");
constexpr std::size_t kTweenBrightness = kTweenOp("brightness");
constexpr std::size_t kTweenLayer = kTweenOp("layer");
constexpr std::size_t kTweenEasing = kTweenOp("easing");
constexpr std::size_t kTweenDuration = kTweenOp("duration");

[[nodiscard]] constexpr ScriptFlow HoldWhen(bool hold) {
  return ScriptFlow::Of(hold ? ScriptFlowKind::kHold
                             : ScriptFlowKind::kAdvance);
}

// A signed operand byte doubled, as the original's lb/sll pairs computed it.
[[nodiscard]] constexpr int Offset(std::int32_t operand) {
  return static_cast<std::int8_t>(operand) * kSplashOffsetScale;
}

[[nodiscard]] constexpr int Scale(std::int32_t operand) {
  return static_cast<int>(static_cast<unsigned>(operand) << kSplashScaleShift);
}

// The 16-bit difference the original stored with sh.
[[nodiscard]] constexpr std::int16_t Delta(int target, std::int16_t start) {
  return static_cast<std::int16_t>(target - start);
}

}  // namespace

// decomp: BATTLE.PRG vs_battle_script_0C_waitGimLoad
// (src/BATTLE/BATTLE.PRG/4DEA8.c:390; was func_800B6724). The original read the
// set's loading bit through a missing set; the host answers false and reports
// it.
ScriptFlow ScriptWaitForSplashFile(const ScriptInstruction& /*instruction*/,
                                   ScriptVmHost& host) {
  return HoldWhen(host.SplashImageLoading());
}

// decomp: BATTLE.PRG vs_battle_script_16_loadGim
// (src/BATTLE/BATTLE.PRG/4DEA8.c:708; was vs_battle_script_loadGim). The image
// id halfword is sign-extended; the host refuses an unknown id.
ScriptFlow ScriptLoadSplashImage(const ScriptInstruction& instruction,
                                 ScriptVmHost& host) {
  const ScriptCommand& command = instruction.command;
  host.QueueSplashImage(static_cast<std::int16_t>(command[kImageId]),
                        static_cast<std::uint8_t>(command[kFirstPage]));
  return HoldWhen(false);
}

// decomp: BATTLE.PRG vs_battle_script_17_showGimImage
// (src/BATTLE/BATTLE.PRG/4DEA8.c:725; was func_800B7014). The tween stops
// before the layer changes, so the frame update cannot overwrite the new
// placement.
ScriptFlow ScriptConfigureSplashLayer(const ScriptInstruction& instruction,
                                      ScriptVmHost& host) {
  if (!host.SplashImagesPresent()) {
    return HoldWhen(false);
  }
  const ScriptCommand& command = instruction.command;
  const int layer = command[kConfigureLayer];
  SplashTween tween = host.SplashImageTween(layer);
  tween.duration = 0;
  host.SetSplashImageTween(layer, tween);
  host.ConfigureSplashLayer(layer, command[kConfigureRoutine],
                            {.x = Offset(command[kConfigureX]),
                             .y = Offset(command[kConfigureY]),
                             .scale = Scale(command[kConfigureScale]),
                             .brightness = command[kConfigureBrightness]});
  return HoldWhen(false);
}

// decomp: BATTLE.PRG vs_battle_script_18_tweenGimImage
// (src/BATTLE/BATTLE.PRG/4DEA8.c:762; was func_800B70E8). The start values are
// the layer's halfwords and brightness byte; the deltas wrap to 16 bits as the
// original's stores did.
ScriptFlow ScriptTweenSplashLayer(const ScriptInstruction& instruction,
                                  ScriptVmHost& host) {
  const ScriptCommand& command = instruction.command;
  const int layer = command[kTweenLayer];
  const std::optional<ImageLayerPlacement> placement =
      host.SplashLayerPlacement(layer);
  if (!placement.has_value()) {
    return HoldWhen(false);
  }
  if (host.SplashImageTween(layer).duration != 0) {
    return HoldWhen(true);
  }
  const auto start_x = static_cast<std::int16_t>(placement->x);
  const auto start_y = static_cast<std::int16_t>(placement->y);
  const auto start_scale = static_cast<std::int16_t>(placement->scale);
  const auto start_brightness = static_cast<std::int16_t>(
      static_cast<std::uint8_t>(placement->brightness));
  const SplashTween tween{
      .easing_mode = static_cast<std::uint8_t>(command[kTweenEasing]),
      .elapsed = 0,
      .duration = static_cast<std::uint8_t>(command[kTweenDuration]),
      .start_x = start_x,
      .start_y = start_y,
      .delta_x = Delta(Offset(command[kTweenX]), start_x),
      .delta_y = Delta(Offset(command[kTweenY]), start_y),
      .start_scale = start_scale,
      .delta_scale = Delta(Scale(command[kTweenScale]), start_scale),
      .start_brightness = start_brightness,
      .delta_brightness = Delta(command[kTweenBrightness], start_brightness)};
  host.SetSplashImageTween(layer, tween);
  return HoldWhen(false);
}

// decomp: BATTLE.PRG vs_battle_script_19_unloadGim
// (src/BATTLE/BATTLE.PRG/4DEA8.c:791; was func_800B71C4).
ScriptFlow ScriptFreeSplashImage(const ScriptInstruction& /*instruction*/,
                                 ScriptVmHost& host) {
  host.ReleaseSplashImages();
  return host.SkipState() == CutsceneSkip::kSkipping
             ? ScriptFlow::Of(ScriptFlowKind::kAdvanceAndYield)
             : HoldWhen(false);
}

// decomp: BATTLE.PRG vs_battle_script_1A_waitGimTweens
// (src/BATTLE/BATTLE.PRG/4DEA8.c:801; was func_800B71F4).
ScriptFlow ScriptWaitForSplashTween(const ScriptInstruction& /*instruction*/,
                                    ScriptVmHost& host) {
  for (int layer = 0; layer < static_cast<int>(kImageTweenCount); ++layer) {
    if (host.SplashImageTween(layer).duration != 0) {
      return HoldWhen(true);
    }
  }
  return HoldWhen(false);
}

}  // namespace VS::Event
