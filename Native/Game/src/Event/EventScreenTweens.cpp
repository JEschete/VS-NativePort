// Hand-maintained (tools/port/owned.csv).
#include "Event/EventScreenTweens.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "Core/Math/ScalarMath.hpp"

namespace VS::Event {
namespace {
using Core::Math::WrappingAdd;
using Core::Math::WrappingMultiply;
using Core::Math::WrappingSubtract;

constexpr std::int32_t kHalfTurn = 0x800;
constexpr unsigned kFractionBits = 12;
constexpr std::uint8_t kNegativeTurn = 0;
constexpr std::uint8_t kPositiveTurn = 2;
constexpr unsigned kScaleShift = 7;
constexpr unsigned kWarpScaleShift = 6;
constexpr std::int32_t kUnitScale = 0x1000;
constexpr std::uint8_t kNeutralTint = 0x80;
constexpr std::uint8_t kCaptureTint = 0x90;
constexpr std::int32_t kCaptureOffsetY = 2;

constexpr EventOperationSlots kCaptureOp{"set_screen_capture_enabled"};
constexpr std::size_t kCaptureEnabled = kCaptureOp("enabled");
constexpr EventOperationSlots kDepthOp{"set_captured_screen_depth"};
constexpr std::size_t kDepth = kDepthOp("depth");
constexpr EventOperationSlots kPreviousOp{"select_previous_captured_frame"};
constexpr std::size_t kPreviousFrame = kPreviousOp("use_previous_frame");
constexpr EventOperationSlots kFeedbackOp{"configure_screen_feedback_capture"};
constexpr std::size_t kCaptureMode = kFeedbackOp("mode_or_depth");
constexpr EventOperationSlots kBlendOp{"set_captured_screen_blend_mode"};
constexpr std::size_t kBlendMode = kBlendOp("blend_mode");
constexpr EventOperationSlots kScaleOp{"tween_captured_screen_scale"};
constexpr std::size_t kScaleX = kScaleOp("scale_x");
constexpr std::size_t kScaleY = kScaleOp("scale_y");
constexpr std::size_t kScaleEasing = kScaleOp("easing");
constexpr std::size_t kScaleDuration = kScaleOp("duration");
constexpr EventOperationSlots kTintOp{"tween_captured_screen_tint"};
constexpr std::size_t kTintRed = kTintOp("red");
constexpr std::size_t kTintGreen = kTintOp("green");
constexpr std::size_t kTintBlue = kTintOp("blue");
constexpr std::size_t kTintEasing = kTintOp("easing");
constexpr std::size_t kTintDuration = kTintOp("duration");
constexpr EventOperationSlots kOffsetOp{"tween_captured_screen_offset"};
constexpr std::size_t kOffsetX = kOffsetOp("offset_x");
constexpr std::size_t kOffsetY = kOffsetOp("offset_y");
constexpr std::size_t kOffsetEasing = kOffsetOp("easing");
constexpr std::size_t kOffsetDuration = kOffsetOp("duration");
constexpr EventOperationSlots kWarpOp{"tween_radial_screen_warp"};
constexpr std::size_t kWarpScale = kWarpOp("scale");
constexpr std::size_t kWarpGrowth = kWarpOp("growth");
constexpr std::size_t kWarpEasing = kWarpOp("easing");
constexpr std::size_t kWarpDuration = kWarpOp("duration");

// A roll opcode's argument slots.
struct RollSlots {
  std::size_t angle;
  std::size_t easing;
  std::size_t turn_direction;
  std::size_t duration;
};

consteval RollSlots RollSlotsOf(std::string_view operation) {
  return {.angle = EventArgumentSlot(operation, "angle"),
          .easing = EventArgumentSlot(operation, "easing"),
          .turn_direction = EventArgumentSlot(operation, "turn_direction"),
          .duration = EventArgumentSlot(operation, "duration")};
}

constexpr RollSlots kCameraRollArgs = RollSlotsOf("tween_camera_roll");
constexpr RollSlots kScreenRollArgs = RollSlotsOf("tween_captured_screen_roll");

std::int16_t Half(std::int32_t value) {
  return static_cast<std::int16_t>(value);
}

// An 8-bit argument, as the byte the original loaded.
std::uint8_t Byte(const ScriptCommand& command, std::size_t slot) {
  return static_cast<std::uint8_t>(command[slot]);
}

// The original added the halfword elapsed time to half the tick speed (sra).
std::int16_t Advanced(std::int16_t elapsed, std::int32_t tick_speed) {
  return Half(WrappingAdd(elapsed, tick_speed >> 1));
}

// start + delta * eased >> 12, kept to the stored halfword.
std::int16_t Eased(std::int16_t start, std::int16_t delta, std::int32_t eased) {
  return Half(
      WrappingAdd(start, WrappingMultiply(delta, eased) >> kFractionBits));
}

// Starts `tween` from `start` towards `target` on the values it lists.
void StartScreenTween(EventScreenTween& tween, std::uint8_t easing,
                      std::span<const std::int32_t> start,
                      std::span<const std::int32_t> target) {
  tween.elapsed = 0;
  for (std::size_t index = 0; index < start.size(); ++index) {
    tween.start.at(index) = Half(start[index]);
    tween.delta.at(index) = Half(WrappingSubtract(target[index], start[index]));
  }
  tween.easing = easing;
}

void TweenScale(const ScriptCommand& command, EventScreenTween& tween,
                EventScreenEffectPort& screen) {
  tween.duration = Byte(command, kScaleDuration);
  const std::array<std::int32_t, 2> target = {command[kScaleX] << kScaleShift,
                                              command[kScaleY] << kScaleShift};
  if (tween.duration == 0) {
    screen.SetScale({.x = target[0], .y = target[1]});
    return;
  }
  const EventScreenPair scale = screen.ReadScale();
  const std::array<std::int32_t, 2> start = {scale.x, scale.y};
  StartScreenTween(tween, Byte(command, kScaleEasing), start, target);
}

void TweenTint(const ScriptCommand& command, EventScreenTween& tween,
               EventScreenEffectPort& screen) {
  tween.duration = Byte(command, kTintDuration);
  if (tween.duration == 0) {
    screen.SetTint({.red = Byte(command, kTintRed),
                    .green = Byte(command, kTintGreen),
                    .blue = Byte(command, kTintBlue)});
    return;
  }
  const EventScreenTint tint = screen.ReadTint();
  const std::array<std::int32_t, kScreenTweenValues> start = {
      tint.red, tint.green, tint.blue};
  const std::array<std::int32_t, kScreenTweenValues> target = {
      command[kTintRed], command[kTintGreen], command[kTintBlue]};
  StartScreenTween(tween, Byte(command, kTintEasing), start, target);
}

void TweenOffset(const ScriptCommand& command, EventScreenTween& tween,
                 EventScreenEffectPort& screen) {
  tween.duration = Byte(command, kOffsetDuration);
  const std::array<std::int32_t, 2> target = {command[kOffsetX],
                                              command[kOffsetY]};
  if (tween.duration == 0) {
    screen.SetOffset({.x = target[0], .y = target[1]});
    return;
  }
  const EventScreenPair offset = screen.ReadOffset();
  const std::array<std::int32_t, 2> start = {offset.x, offset.y};
  StartScreenTween(tween, Byte(command, kOffsetEasing), start, target);
}

// Waits (1) while a radial warp tween runs; the tween starts from the warp
// it last set.
std::int32_t TweenRadialWarp(const ScriptCommand& command,
                             EventScreenTween& tween,
                             EventScreenEffectPort& screen) {
  if (tween.duration > 0) return 1;
  tween.duration = Byte(command, kWarpDuration);
  const std::array<std::int32_t, 2> target = {
      command[kWarpScale] << kWarpScaleShift, command[kWarpGrowth]};
  if (tween.duration == 0) {
    tween.current[0] = Half(target[0]);
    tween.current[1] = Half(target[1]);
    screen.SetRadialWarp({.scale = static_cast<std::uint16_t>(tween.current[0]),
                          .growth = tween.current[1]});
    return 0;
  }
  const std::array<std::int32_t, 2> start = {tween.current[0],
                                             tween.current[1]};
  StartScreenTween(tween, Byte(command, kWarpEasing), start, target);
  return 0;
}

// Mode 0 restores the plain screen; any other mode captures the previous
// frame, tinted and offset, at ordering depth `mode`.
void ConfigureCapture(std::int16_t mode, EventScreenEffectPort& screen) {
  if (mode == 0) {
    screen.SetBlendMode(0);
    screen.SetOffset({});
    screen.SetScale({.x = kUnitScale, .y = kUnitScale});
    screen.SetTint(
        {.red = kNeutralTint, .green = kNeutralTint, .blue = kNeutralTint});
    screen.SetDepth(0);
    screen.SetPreviousFrame(0);
    screen.SetCaptureEnabled(0);
    return;
  }
  screen.SetCaptureEnabled(1);
  screen.SetBlendMode(0);
  screen.SetOffset({.x = 0, .y = kCaptureOffsetY});
  screen.SetScale({.x = kUnitScale, .y = kUnitScale});
  screen.SetPreviousFrame(1);
  screen.SetTint(
      {.red = kCaptureTint, .green = kCaptureTint, .blue = kCaptureTint});
  screen.SetDepth(mode);
}
}  // namespace

bool IsScreenTransformOpcode(std::uint8_t opcode) noexcept {
  switch (static_cast<ScreenTransformOpcode>(opcode)) {
    case ScreenTransformOpcode::kSetDepth:
    case ScreenTransformOpcode::kSetPreviousFrame:
    case ScreenTransformOpcode::kConfigureCapture:
    case ScreenTransformOpcode::kTweenScale:
    case ScreenTransformOpcode::kTweenTint:
    case ScreenTransformOpcode::kTweenOffset:
    case ScreenTransformOpcode::kSetBlendMode:
    case ScreenTransformOpcode::kTweenRadialWarp:
      return true;
  }
  return false;
}

// decomp: BATTLE.PRG vs_battle_script_E1 (F01198,
// src/BATTLE/BATTLE.PRG/4DEA8.c:3442; was func_800BB450).
void CommandSetScreenCapture(const ScriptCommand& command,
                             EventScreenEffectPort& screen) {
  screen.SetCaptureEnabled(command[kCaptureEnabled]);
}

// decomp: BATTLE.PRG vs_battle_script_E2_E3_camera (F01226,
// src/BATTLE/BATTLE.PRG/4DEA8.c:4251; was func_800BD444).
bool CommandTweenCameraRoll(const ScriptCommand& command,
                            EventAngleTween& camera_roll,
                            EventAngleTween& screen_roll) {
  const std::uint8_t opcode = command.opcode;
  if (opcode != kTweenCameraRollOpcode && opcode != kTweenScreenRollOpcode) {
    return false;
  }
  const bool rolls_camera = opcode == kTweenCameraRollOpcode;
  EventAngleTween& tween = rolls_camera ? camera_roll : screen_roll;
  const RollSlots& slots = rolls_camera ? kCameraRollArgs : kScreenRollArgs;
  tween.duration = Byte(command, slots.duration);
  const auto target = static_cast<std::int16_t>(command[slots.angle]);
  if (tween.duration == 0) {
    tween.angle = target;
    tween.changed = 1;
    return true;
  }
  tween.start = tween.angle;
  std::int16_t delta = Half(WrappingSubtract(target, tween.angle));
  if (delta < -kHalfTurn) {
    delta = Half(delta + kFullTurn);
  } else if (delta > kHalfTurn) {
    delta = Half(delta - kFullTurn);
  }
  const std::uint8_t direction = Byte(command, slots.turn_direction);
  if (direction == kNegativeTurn && delta > 0) {
    delta = Half(delta - kFullTurn);
  } else if (direction == kPositiveTurn && delta < 0) {
    delta = Half(delta + kFullTurn);
  }
  tween.delta = delta;
  tween.easing = Byte(command, slots.easing);
  tween.elapsed = 0;
  return true;
}

// decomp: BATTLE.PRG func_800BD57C (F01227,
// src/BATTLE/BATTLE.PRG/4DEA8.c:4297).
void UpdateEventAngleTween(EventAngleTween& tween, std::int32_t tick_speed,
                           EventTweenEasing& easing) {
  if (tween.duration <= 0) return;
  tween.elapsed = Advanced(tween.elapsed, tick_speed);
  const std::int32_t eased =
      easing.EaseFraction(tween.easing, tween.elapsed, tween.duration);
  tween.angle = Eased(tween.start, tween.delta, eased);
  if (tween.elapsed >= tween.duration) tween.duration = 0;
  tween.changed = 1;
}

// decomp: BATTLE.PRG vs_battle_script_B9_BA_BF_E4_E5_E6_E7_ED (F01229,
// src/BATTLE/BATTLE.PRG/4DEA8.c:4341; was func_800BD6C4).
std::optional<std::int32_t> CommandScreenTransform(
    const ScriptCommand& command, EventScreenTweens& tweens,
    EventScreenEffectPort& screen) {
  const std::uint8_t opcode = command.opcode;
  if (!IsScreenTransformOpcode(opcode)) return std::nullopt;
  switch (static_cast<ScreenTransformOpcode>(opcode)) {
    case ScreenTransformOpcode::kSetDepth:
      screen.SetDepth(command[kDepth]);
      break;
    case ScreenTransformOpcode::kSetPreviousFrame:
      screen.SetPreviousFrame(command[kPreviousFrame]);
      break;
    case ScreenTransformOpcode::kTweenScale:
      TweenScale(command, tweens.scale, screen);
      break;
    case ScreenTransformOpcode::kTweenTint:
      TweenTint(command, tweens.tint, screen);
      break;
    case ScreenTransformOpcode::kTweenOffset:
      TweenOffset(command, tweens.translation, screen);
      break;
    case ScreenTransformOpcode::kSetBlendMode:
      screen.SetBlendMode(command[kBlendMode]);
      break;
    case ScreenTransformOpcode::kTweenRadialWarp:
      return TweenRadialWarp(command, tweens.radial_warp, screen);
    case ScreenTransformOpcode::kConfigureCapture:
      ConfigureCapture(static_cast<std::int16_t>(command[kCaptureMode]),
                       screen);
      break;
  }
  return 0;
}

// decomp: BATTLE.PRG func_800BDBB4 (F01231,
// src/BATTLE/BATTLE.PRG/4DEA8.c:4488).
std::optional<std::int32_t> UpdateEventTripleTween(EventScreenTween& tween,
                                                   std::int32_t tick_speed,
                                                   EventTweenEasing& easing) {
  if (tween.duration == 0) return std::nullopt;
  tween.elapsed = Advanced(tween.elapsed, tick_speed);
  const std::int32_t eased =
      easing.EaseFraction(tween.easing, tween.elapsed, tween.duration);
  easing.RecordEasedFraction(eased);
  for (std::size_t index = 0; index < tween.current.size(); ++index) {
    tween.current.at(index) =
        Eased(tween.start.at(index), tween.delta.at(index), eased);
  }
  if (tween.elapsed == tween.duration) tween.duration = 0;
  return eased;
}

// decomp: BATTLE.PRG func_800BDAB4 (F01230,
// src/BATTLE/BATTLE.PRG/4DEA8.c:4462).
void UpdateEventScreenTransforms(EventScreenTweens& tweens,
                                 std::int32_t tick_speed,
                                 EventTweenEasing& easing,
                                 EventScreenEffectPort& screen) {
  if (UpdateEventTripleTween(tweens.scale, tick_speed, easing).has_value()) {
    screen.SetScale(
        {.x = tweens.scale.current[0], .y = tweens.scale.current[1]});
  }
  if (UpdateEventTripleTween(tweens.tint, tick_speed, easing).has_value()) {
    const auto& current = tweens.tint.current;
    screen.SetTint({.red = static_cast<std::uint8_t>(current[0]),
                    .green = static_cast<std::uint8_t>(current[1]),
                    .blue = static_cast<std::uint8_t>(current[2])});
  }
  if (UpdateEventTripleTween(tweens.translation, tick_speed, easing)
          .has_value()) {
    screen.SetOffset({.x = tweens.translation.current[0],
                      .y = tweens.translation.current[1]});
  }
  if (UpdateEventTripleTween(tweens.radial_warp, tick_speed, easing)
          .has_value()) {
    screen.SetRadialWarp(
        {.scale = static_cast<std::uint16_t>(tweens.radial_warp.current[0]),
         .growth = tweens.radial_warp.current[1]});
  }
}
}  // namespace VS::Event
