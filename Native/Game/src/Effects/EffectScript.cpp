// Hand-maintained (tools/port/owned.csv).
#include "Effects/EffectScript.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <span>
#include <string_view>

#include "Content/EffectPackage.hpp"
#include "Effects/Transforms.hpp"

namespace VS::Effects {
namespace {
constexpr std::int32_t kYieldResult = 0;
constexpr std::int32_t kContinueResult = 1;
constexpr std::int32_t kEndResult = 2;

// Operand positions, in each opcode's operand order
// (Content::FindEffectOpcode).
constexpr std::size_t kTargetOperand = 0;
constexpr std::size_t kSelectorOperand = 0;
constexpr std::size_t kRegisterOperand = 0;
constexpr std::size_t kRegisterValueOperand = 1;
constexpr std::size_t kRegisterTargetOperand = 2;
constexpr std::size_t kCountOperand = 0;
constexpr std::size_t kCountTargetOperand = 1;
constexpr std::size_t kTimelineOperand = 0;
constexpr std::size_t kLoopOperand = 1;
constexpr std::size_t kChildScriptOperand = 0;
constexpr std::size_t kScriptOperand = 0;
constexpr std::size_t kRendererOperand = 0;
constexpr std::size_t kRendererParameterOperand = 1;
constexpr std::size_t kParticleOperand = 0;
constexpr std::size_t kRedOperand = 1;
constexpr std::size_t kGreenOperand = 2;
constexpr std::size_t kBlueOperand = 3;

using Instruction = Content::EffectInstruction;
using OperandResult = std::expected<Instruction, ScriptRefusal>;

// The running instruction, or the operand refusal.
[[nodiscard]] OperandResult RunningInstruction(const ScriptCursor& cursor) {
  const auto instruction = CurrentInstruction(cursor);
  if (!instruction) return std::unexpected(ScriptRefusal::kOperand);
  return *instruction;
}

// The instruction index operand `slot` names; refused past the cursor's
// 16-bit index.
template <std::size_t Slot>
[[nodiscard]] std::expected<std::uint16_t, ScriptRefusal> IndexOperand(
    const Instruction& instruction) {
  const std::uint32_t index = std::get<Slot>(instruction.operands);
  if (index > std::numeric_limits<std::uint16_t>::max()) {
    return std::unexpected(ScriptRefusal::kOperand);
  }
  return static_cast<std::uint16_t>(index);
}

// Moves the cursor to the running instruction's target `Slot` when
// `condition` holds; otherwise it stays on the next instruction.
template <std::size_t Slot>
[[nodiscard]] OpcodeStep Branch(bool condition, ScriptCursor& cursor) {
  if (!condition) return ScriptStep::kContinue;
  return RunningInstruction(cursor)
      .and_then(IndexOperand<Slot>)
      .transform([&cursor](std::uint16_t target) {
        cursor.index = target;
        return ScriptStep::kContinue;
      });
}

// The register the running instruction's register operand names; refused
// past the four registers.
[[nodiscard]] std::expected<std::size_t, ScriptRefusal> RegisterOperand(
    const Instruction& instruction) {
  const std::uint32_t index = std::get<kRegisterOperand>(instruction.operands);
  if (index >= kScriptRegisters) {
    return std::unexpected(ScriptRefusal::kRegister);
  }
  return std::size_t{index};
}

// The action effects func_800D49A4 lowers (6-21, 0x21 and 0x24) and the one
// it raises for a register-3 value.
constexpr std::uint16_t kFirstLoweredEffect = 6;
constexpr std::uint16_t kLoweredEffectRun = 16;
constexpr std::uint16_t kLoweredEffect = 0x21;
constexpr std::uint16_t kOtherLoweredEffect = 0x24;
constexpr std::uint16_t kRaisedEffect = 0x38;
constexpr std::uint8_t kRaisedVariant = 0x2B;

[[nodiscard]] bool IsLoweredEffect(std::uint16_t effect_id) {
  return static_cast<std::uint16_t>(effect_id - kFirstLoweredEffect) <
             kLoweredEffectRun ||
         effect_id == kLoweredEffect || effect_id == kOtherLoweredEffect;
}
}  // namespace

std::optional<std::uint8_t> FetchScriptOpcode(ScriptCursor& cursor) {
  const std::size_t at = cursor.index;
  if (at >= cursor.script.size()) return std::nullopt;
  ++cursor.index;
  return cursor.script[at].opcode;
}

std::optional<Content::EffectInstruction> CurrentInstruction(
    const ScriptCursor& cursor) {
  if (cursor.index == 0) return std::nullopt;
  const std::size_t at = cursor.index - std::size_t{1};
  if (at >= cursor.script.size()) return std::nullopt;
  return cursor.script[at];
}

// decomp: func_800D4720 (src/BATTLE/BATTLE.PRG/5BF94.c:6508)
ScriptStep YieldScriptAt(ScriptCursor& cursor) {
  const OpcodeStep moved = Branch<kTargetOperand>(true, cursor);
  return moved ? ScriptStep::kYield : ScriptStep::kEnd;
}

// decomp: func_800D474C (src/BATTLE/BATTLE.PRG/5BF94.c:6514)
ScriptStep JumpScript(ScriptCursor& cursor) {
  return Branch<kTargetOperand>(true, cursor).value_or(ScriptStep::kEnd);
}

// decomp: func_800D47C0 (src/BATTLE/BATTLE.PRG/5BF94.c:6531)
ScriptStep EndScript() { return ScriptStep::kEnd; }

// decomp: func_800D4DA8 (src/BATTLE/BATTLE.PRG/5BF94.c:6706)
ScriptStep ContinueScript() { return ScriptStep::kContinue; }

ScriptStep StepFromHandlerResult(std::int32_t result) {
  switch (result) {
    case kContinueResult:
      return ScriptStep::kContinue;
    case kEndResult:
      return ScriptStep::kEnd;
    default:
      return ScriptStep::kYield;
  }
}

std::int32_t HandlerResult(ScriptStep step) {
  switch (step) {
    case ScriptStep::kContinue:
      return kContinueResult;
    case ScriptStep::kEnd:
      return kEndResult;
    case ScriptStep::kYield:
      break;
  }
  return kYieldResult;
}

// decomp: func_800D51D8 (src/BATTLE/BATTLE.PRG/5BF94.c:6805)
ScriptRun RunScript(ScriptMachine& machine) {
  for (;;) {
    const auto opcode = machine.NextOpcode();
    if (!opcode) return ScriptRun::kEnded;
    const auto step = machine.Execute(*opcode);
    if (!step || *step == ScriptStep::kEnd) return ScriptRun::kEnded;
    if (*step != ScriptStep::kContinue) return ScriptRun::kYielded;
  }
}

// decomp: func_800D47C8 (src/BATTLE/BATTLE.PRG/5BF94.c:6533)
OpcodeStep SetScriptSelector(ScriptCursor& cursor, std::int32_t& selector) {
  return RunningInstruction(cursor).transform(
      [&selector](const Instruction& instruction) {
        selector = static_cast<std::uint8_t>(
            std::get<kSelectorOperand>(instruction.operands));
        return ScriptStep::kContinue;
      });
}

// decomp: func_800D487C (src/BATTLE/BATTLE.PRG/5BF94.c:6556)
OpcodeStep BranchIfRenderersFinished(bool renderers_attached,
                                     ScriptCursor& cursor) {
  return Branch<kTargetOperand>(!renderers_attached, cursor);
}

// decomp: func_800D48E4 (src/BATTLE/BATTLE.PRG/5BF94.c:6569)
OpcodeStep BranchIfActionVariantCleared(std::uint8_t variant,
                                        ScriptCursor& cursor) {
  return Branch<kTargetOperand>(variant == 0, cursor);
}

// decomp: func_800D4AB4 (src/BATTLE/BATTLE.PRG/5BF94.c:6618)
ScriptStep LoadActionVariantRegister(std::uint8_t variant,
                                     const ActionVariantValues& values,
                                     ScriptRegisters& registers) {
  if (variant < values.size()) {
    std::get<kActionVariantRegister>(registers) = values.at(variant);
  }
  return ScriptStep::kContinue;
}

// decomp: func_800D4AEC (src/BATTLE/BATTLE.PRG/5BF94.c:6626)
OpcodeStep SetScriptRegister(ScriptCursor& cursor, ScriptRegisters& registers) {
  return RunningInstruction(cursor).and_then(
      [&registers](const Instruction& instruction) {
        return RegisterOperand(instruction)
            .transform([&registers, &instruction](std::size_t index) {
              registers.at(index) = static_cast<std::uint8_t>(
                  std::get<kRegisterValueOperand>(instruction.operands));
              return ScriptStep::kContinue;
            });
      });
}

// decomp: func_800D4B34 (src/BATTLE/BATTLE.PRG/5BF94.c:6632)
OpcodeStep BranchIfScriptRegisterEqual(ScriptCursor& cursor,
                                       const ScriptRegisters& registers) {
  return RunningInstruction(cursor).and_then(
      [&registers, &cursor](const Instruction& instruction) {
        return RegisterOperand(instruction)
            .and_then([&registers, &cursor, &instruction](std::size_t index) {
              const std::uint32_t value =
                  std::get<kRegisterValueOperand>(instruction.operands);
              return Branch<kRegisterTargetOperand>(
                  std::uint32_t{registers.at(index)} == value, cursor);
            });
      });
}

// decomp: func_800D4B90 (src/BATTLE/BATTLE.PRG/5BF94.c:6638)
OpcodeStep BranchIfParticleCountEqual(std::uint8_t particle_count,
                                      ScriptCursor& cursor) {
  return RunningInstruction(cursor).and_then(
      [particle_count, &cursor](const Instruction& instruction) {
        const std::uint32_t count =
            std::get<kCountOperand>(instruction.operands);
        return Branch<kCountTargetOperand>(
            count == std::uint32_t{particle_count}, cursor);
      });
}

// decomp: func_800D4D98 (src/BATTLE/BATTLE.PRG/5BF94.c:6700)
ScriptStep ClearActionVariant(std::uint8_t& variant) {
  variant = 0;
  return ScriptStep::kContinue;
}

// decomp: func_800D49A4 (src/BATTLE/BATTLE.PRG/5BF94.c:6595)
ScriptStep SetActionEffectVerticalOffset(std::uint16_t effect_id,
                                         const ScriptRegisters& registers,
                                         std::span<std::int32_t> heights) {
  std::optional<std::int32_t> height;
  if (IsLoweredEffect(effect_id)) {
    height = kLoweredEffectHeight;
  } else if (effect_id == kRaisedEffect &&
             std::get<kActionVariantRegister>(registers) == kRaisedVariant) {
    height = kRaisedEffectHeight;
  }
  if (height) std::ranges::fill(heights, *height);
  return ScriptStep::kContinue;
}

// decomp: func_800D4D64 (src/BATTLE/BATTLE.PRG/5BF94.c:6692)
std::optional<std::uint8_t> SourceActorToSignal(std::uint16_t source_type,
                                                std::uint8_t actor) {
  if (source_type != kActorPartEndpoint) return std::nullopt;
  return actor;
}

// decomp: func_800D4F00 (src/BATTLE/BATTLE.PRG/5BF94.c:6744)
OpcodeStep SetParticleColorCurves(ScriptCursor& cursor,
                                  std::span<ParticleColorCurves> curves) {
  return RunningInstruction(cursor).and_then(
      [curves](const Instruction& instruction) -> OpcodeStep {
        const auto& operands = instruction.operands;
        const std::uint32_t definition = std::get<kParticleOperand>(operands);
        if (definition >= curves.size()) {
          return std::unexpected(ScriptRefusal::kDefinition);
        }
        curves[definition] = ParticleColorCurves{
            .red = static_cast<std::uint8_t>(std::get<kRedOperand>(operands)),
            .green =
                static_cast<std::uint8_t>(std::get<kGreenOperand>(operands)),
            .blue = static_cast<std::uint8_t>(std::get<kBlueOperand>(operands)),
        };
        return ScriptStep::kContinue;
      });
}

// decomp: func_800D4FB4 (src/BATTLE/BATTLE.PRG/5BF94.c:6757)
OpcodeStep ApplyPairedColorPreset(std::uint16_t preset,
                                  std::span<const PairedColorPreset> presets,
                                  std::span<ParticleColorCurves> curves) {
  if (preset >= presets.size()) {
    return std::unexpected(ScriptRefusal::kColorPreset);
  }
  if (curves.size() < kPairedDefinitions) {
    return std::unexpected(ScriptRefusal::kDefinition);
  }
  std::ranges::copy(presets[preset], curves.begin());
  return ScriptStep::kContinue;
}

// decomp: func_800D5088 (src/BATTLE/BATTLE.PRG/5BF94.c:6780)
OpcodeStep ApplyColorPresetTable(std::uint16_t preset,
                                 std::span<const ColorPresetTable> tables,
                                 std::span<ParticleColorCurves> curves) {
  if (preset >= tables.size()) {
    return std::unexpected(ScriptRefusal::kColorPreset);
  }
  const ColorPresetTable& table = tables[preset];
  const auto names_definition = [&curves](const ColorPresetEntry& entry) {
    return entry.definition < curves.size();
  };
  if (!std::ranges::all_of(table, names_definition)) {
    return std::unexpected(ScriptRefusal::kDefinition);
  }
  for (const ColorPresetEntry& entry : table) {
    curves[entry.definition] = entry.curves;
  }
  return ScriptStep::kContinue;
}

// decomp: func_800D5048 (src/BATTLE/BATTLE.PRG/5BF94.c:6771)
std::optional<std::uint8_t> CompleteChildScript(
    std::optional<std::uint8_t> parent_children) {
  return parent_children.transform([](std::uint8_t children) {
    return static_cast<std::uint8_t>((children - 1) & kChildCountMask);
  });
}

// decomp: func_800CE644 (src/BATTLE/BATTLE.PRG/5BF94.c:4610)
std::string_view DescribeEffectDiagnostic(std::int32_t code) {
  switch (code) {
    case static_cast<std::int32_t>(EffectDiagnostic::kParticlePoolExhausted):
      return "particle pool exhausted";
    case static_cast<std::int32_t>(EffectDiagnostic::kInvalidInstruction):
      return "invalid effect script instruction";
    default:
      return {};
  }
}

// decomp: func_800D5150 (src/BATTLE/BATTLE.PRG/5BF94.c:6794)
ScriptDiagnosticStep ReportInvalidInstruction() {
  return {.diagnostic = EffectDiagnostic::kInvalidInstruction,
          .step = ScriptStep::kYield};
}

// decomp: func_800D48A4 (src/BATTLE/BATTLE.PRG/5BF94.c:6562)
OpcodeStep LoadTimelineImmediate(ScriptCursor& cursor, ScriptEffectHost& host) {
  return RunningInstruction(cursor).and_then(
      [&cursor, &host](const Instruction& instruction) {
        return IndexOperand<kLoopOperand>(instruction)
            .transform([&cursor, &host, &instruction](std::uint16_t loop) {
              host.LoadTimeline(static_cast<std::uint8_t>(
                  std::get<kTimelineOperand>(instruction.operands)));
              cursor.index = loop;
              return ScriptStep::kContinue;
            });
      });
}

// decomp: func_800D4DB0 (src/BATTLE/BATTLE.PRG/5BF94.c:6708)
OpcodeStep LoadRegisterTimeline(ScriptCursor& cursor,
                                const ScriptRegisters& registers,
                                bool has_parent, const TimelineRemap& remap,
                                ScriptEffectHost& host) {
  return RunningInstruction(cursor)
      .and_then(RegisterOperand)
      .transform([&registers, has_parent, &remap, &host](std::size_t index) {
        std::uint8_t timeline = registers.at(index);
        if (!has_parent && timeline < remap.map.size()) {
          const std::optional<std::uint8_t> mapped = remap.map.at(timeline);
          if (mapped && remap.timeline_count &&
              std::int32_t{*mapped} + 1 < *remap.timeline_count) {
            timeline = *mapped;
          }
        }
        host.LoadTimeline(timeline);
        return ScriptStep::kContinue;
      });
}

// decomp: func_800D4E5C (src/BATTLE/BATTLE.PRG/5BF94.c:6723)
OpcodeStep TickTimelineFromScript(ScriptCursor& cursor, bool has_timeline,
                                  ScriptEffectHost& host) {
  return RunningInstruction(cursor)
      .and_then(IndexOperand<kChildScriptOperand>)
      .and_then([has_timeline, &host](std::uint16_t child) -> OpcodeStep {
        if (!has_timeline) return std::unexpected(ScriptRefusal::kTimeline);
        host.TickTimeline(child);
        return ScriptStep::kContinue;
      });
}

// decomp: func_800D4E90 (src/BATTLE/BATTLE.PRG/5BF94.c:6729)
OpcodeStep BranchIfTimelineFinished(std::optional<std::uint32_t> active_tracks,
                                    ScriptCursor& cursor) {
  if (!active_tracks) return std::unexpected(ScriptRefusal::kTimeline);
  return Branch<kTargetOperand>(*active_tracks == 0, cursor);
}

// decomp: func_800D4EC0 (src/BATTLE/BATTLE.PRG/5BF94.c:6735)
ScriptStep FreeScriptTimeline(bool has_timeline, ScriptEffectHost& host) {
  if (has_timeline) host.FreeTimeline();
  return ScriptStep::kContinue;
}

// decomp: func_800D4984 (src/BATTLE/BATTLE.PRG/5BF94.c:6589)
ScriptStep TickScriptTransforms(ScriptEffectHost& host) {
  host.UpdateTransforms();
  return ScriptStep::kContinue;
}

// decomp: func_800D4A94 (src/BATTLE/BATTLE.PRG/5BF94.c:6612)
ScriptStep InitializeScriptTransforms(ScriptEffectHost& host) {
  host.InitializeTransforms();
  return ScriptStep::kContinue;
}

// decomp: func_800D4D44 (src/BATTLE/BATTLE.PRG/5BF94.c:6686)
ScriptStep RefreshParticleEnvironment(ScriptEffectHost& host) {
  host.UpdateParticleEnvironment();
  return ScriptStep::kContinue;
}

// decomp: func_800D4778 (src/BATTLE/BATTLE.PRG/5BF94.c:6520)
OpcodeStep SpawnChildScript(ScriptCursor& cursor, ScriptEffectHost& host) {
  return RunningInstruction(cursor)
      .and_then(IndexOperand<kScriptOperand>)
      .transform([&host](std::uint16_t script_index) {
        host.SpawnScript(script_index);
        return ScriptStep::kContinue;
      });
}

// decomp: func_800D47F4 (src/BATTLE/BATTLE.PRG/5BF94.c:6539)
OpcodeStep AttachScriptRenderer(ScriptCursor& cursor,
                                std::int32_t instance_parameter,
                                ScriptEffectHost& host) {
  return RunningInstruction(cursor).and_then(
      [instance_parameter,
       &host](const Instruction& instruction) -> OpcodeStep {
        const std::uint32_t index =
            std::get<kRendererOperand>(instruction.operands);
        if (index >= kScriptRenderers) {
          return std::unexpected(ScriptRefusal::kRenderer);
        }
        const std::int32_t parameters =
            instance_parameter != 0 ? instance_parameter
                                    : std::bit_cast<std::int32_t>(
                                          std::get<kRendererParameterOperand>(
                                              instruction.operands));
        host.AttachRenderer(static_cast<std::uint8_t>(index), parameters);
        return ScriptStep::kContinue;
      });
}

// decomp: func_800D4910 (src/BATTLE/BATTLE.PRG/5BF94.c:6575)
ScriptStep TickScriptRenderers(ScriptEffectHost& host) {
  host.UpdateRenderers();
  return ScriptStep::kContinue;
}

// decomp: func_800D4BD0 (src/BATTLE/BATTLE.PRG/5BF94.c:6644)
OpcodeStep EmitRegisterParticles(ScriptCursor& cursor,
                                 const ScriptRegisters& registers,
                                 ScriptEffectHost& host) {
  return RunningInstruction(cursor)
      .and_then(RegisterOperand)
      .transform([&registers, &host](std::size_t index) {
        host.EmitParticles(registers.at(index));
        return ScriptStep::kContinue;
      });
}
}  // namespace VS::Effects
