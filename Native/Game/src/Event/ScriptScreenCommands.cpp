// Hand-maintained (tools/port/owned.csv).
#include "Event/ScriptScreenCommands.hpp"

#include <cstdint>

#include "Event/ScriptActorCommands.hpp"
#include "Event/ScriptCommand.hpp"
#include "Event/ScriptVm.hpp"

namespace VS::Event {
namespace {

// The values of each two-bit switch of opcode 0x6D that change state.
constexpr unsigned kSwitchOff = 0;
constexpr unsigned kSwitchOn = 1;

// Opcode 0x70's targets.
constexpr unsigned kActorPaletteTarget = 0;
constexpr unsigned kScenePaletteTarget = 1;
constexpr unsigned kBackgroundPaletteTarget = 2;

[[nodiscard]] constexpr ScriptFlow Advance() {
  return ScriptFlow::Of(ScriptFlowKind::kAdvance);
}

[[nodiscard]] constexpr ScriptFlow Hold() {
  return ScriptFlow::Of(ScriptFlowKind::kHold);
}

[[nodiscard]] constexpr std::int16_t SignedOffset(std::int32_t value) {
  return static_cast<std::int16_t>(static_cast<std::int8_t>(value));
}

}  // namespace

// decomp: BATTLE.PRG vs_battle_script_69 (src/BATTLE/BATTLE.PRG/4DEA8.c:2636;
// was func_800B9A40). Phase 0 starts the fade-out, phase 5 (the covered screen)
// ends the wait and every other phase keeps waiting.
ScriptFlow ScriptFadeOutAndWait(const ScriptInstruction& instruction,
                                ScriptVmHost& host) {
  const int transition_phase = host.ScreenTransitionPhase();
  if (transition_phase == kScreenTransitionFadedOut) {
    return Advance();
  }
  if (transition_phase == kScreenTransitionIdle) {
    const ScriptCommand& command = instruction.command;
    host.BeginScreenFadeOut(
        {.effect = command[EventArgumentSlot("fade_out_and_wait", "effect")],
         .speed = command[EventArgumentSlot("fade_out_and_wait", "speed")],
         .wipe_angle =
             command[EventArgumentSlot("fade_out_and_wait", "wipe_angle")] *
             kWipeAngleStep});
  }
  return Hold();
}

// decomp: BATTLE.PRG vs_battle_script_6A (src/BATTLE/BATTLE.PRG/4DEA8.c:2648;
// was func_800B9A94).
ScriptFlow ScriptFadeIn(const ScriptInstruction& instruction,
                        ScriptVmHost& host) {
  const ScriptCommand& command = instruction.command;
  host.BeginScreenFadeIn(
      {.effect = command[EventArgumentSlot("fade_in", "effect")],
       .speed = command[EventArgumentSlot("fade_in", "speed")],
       .wipe_angle = command[EventArgumentSlot("fade_in", "wipe_angle")] *
                     kWipeAngleStep});
  return Advance();
}

// decomp: BATTLE.PRG vs_battle_script_6B (src/BATTLE/BATTLE.PRG/4DEA8.c:2654;
// was func_800B9AC4).
ScriptFlow ScriptSetWipeAngle(const ScriptInstruction& instruction,
                              ScriptVmHost& host) {
  host.SetTransitionWipeAngle(
      instruction.command[EventArgumentSlot("set_wipe_angle", "wipe_angle")] *
      kWipeAngleStep);
  return Advance();
}

// decomp: BATTLE.PRG vs_battle_script_6C (src/BATTLE/BATTLE.PRG/4DEA8.c:2660;
// was func_800B9AE8).
ScriptFlow ScriptConfigureScreenTransition(const ScriptInstruction& instruction,
                                           ScriptVmHost& host) {
  const ScriptCommand& command = instruction.command;
  host.ConfigureScreenTransition(
      {.effect =
           command[EventArgumentSlot("configure_screen_transition", "effect")],
       .speed =
           command[EventArgumentSlot("configure_screen_transition", "speed")],
       .wipe_angle = command[EventArgumentSlot("configure_screen_transition",
                                               "wipe_angle")] *
                     kWipeAngleStep});
  return Advance();
}

// decomp: BATTLE.PRG vs_battle_script_6D (src/BATTLE/BATTLE.PRG/4DEA8.c:2666;
// was func_800B9B18). Switch values 2 and 3 leave their system unchanged.
ScriptFlow ScriptSetRoomDisplayFlags(const ScriptInstruction& instruction,
                                     ScriptVmHost& host) {
  const ScriptCommand& command = instruction.command;
  switch (command[EventArgumentSlot("set_room_display_flags", "display")]) {
    case kSwitchOff:
      host.DisableDisplay();
      break;
    case kSwitchOn:
      host.EnableDisplay();
      break;
    default:
      break;
  }
  switch (
      command[EventArgumentSlot("set_room_display_flags", "room_geometry")]) {
    case kSwitchOff:
      host.HidePrimaryRoomGeometry();
      break;
    case kSwitchOn:
      host.ShowPrimaryRoomGeometry();
      break;
    default:
      break;
  }
  switch (
      command[EventArgumentSlot("set_room_display_flags", "actor_models")]) {
    case kSwitchOff:
      host.DisableAllActorModels();
      break;
    case kSwitchOn:
      host.EnableAllActorModels();
      break;
    default:
      break;
  }
  return Advance();
}

// decomp: BATTLE.PRG vs_battle_script_6E (src/BATTLE/BATTLE.PRG/4DEA8.c:2697;
// was func_800B9BF8).
ScriptFlow ScriptWaitForScreenTransition(
    const ScriptInstruction& /*instruction*/, ScriptVmHost& host) {
  return host.ScreenTransitionPhase() != kScreenTransitionIdle ? Hold()
                                                               : Advance();
}

// decomp: BATTLE.PRG vs_battle_script_6F (src/BATTLE/BATTLE.PRG/4DEA8.c:2702;
// was func_800B9C18).
ScriptFlow ScriptTogglePaletteHook(const ScriptInstruction& instruction,
                                   ScriptVmHost& host) {
  host.RunPaletteHook(
      instruction.command[EventArgumentSlot("run_palette_hook", "selector")] !=
              0
          ? PaletteHook::kNonzeroOperand
          : PaletteHook::kZeroOperand);
  return Advance();
}

// decomp: BATTLE.PRG vs_battle_script_70 (src/BATTLE/BATTLE.PRG/4DEA8.c:2712;
// was func_800B9C58). The selector halfword at operand 2 is read unaligned; the
// duration shift is the R3000's sllv, which uses the operand modulo 32.
ScriptFlow ScriptTransformPalettes(const ScriptInstruction& instruction,
                                   ScriptVmHost& host) {
  const ScriptCommand& command = instruction.command;
  const auto shift = static_cast<unsigned>(
      command[EventArgumentSlot("transform_palettes", "duration_shift")]);
  const PaletteTransform transform{
      .mode = command[EventArgumentSlot("transform_palettes", "mode")],
      .duration = static_cast<int>((1U << shift) & kPaletteDurationMask),
      .red_offset =
          SignedOffset(command[EventArgumentSlot("transform_palettes", "red")]),
      .green_offset = SignedOffset(
          command[EventArgumentSlot("transform_palettes", "green")]),
      .blue_offset = SignedOffset(
          command[EventArgumentSlot("transform_palettes", "blue")]),
  };
  switch (command[EventArgumentSlot("transform_palettes", "target")]) {
    case kActorPaletteTarget: {
      host.BeginScriptActorSelection(static_cast<std::uint16_t>(
          command[EventArgumentSlot("transform_palettes", "actors")]));
      for (std::uint16_t actor = host.NextScriptSelectedActor();
           actor != kSelectionEnd; actor = host.NextScriptSelectedActor()) {
        host.TransformActorColors(transform, actor);
      }
      break;
    }
    case kScenePaletteTarget:
      host.TransformSceneColors(transform);
      break;
    case kBackgroundPaletteTarget:
      host.TransformBackgroundColors(transform);
      break;
    default:
      break;
  }
  return Advance();
}

}  // namespace VS::Event
