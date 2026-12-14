#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string_view>

#include "Content/EffectPackage.hpp"
#include "Effects/EffectResources.hpp"

// The effect script loop of BATTLE.PRG (5BF94.c:7506-7826). An effect
// instance runs its package's effect script (Content::EffectInstruction)
// from a 16-bit instruction index, one instruction at a time, through a
// 49-entry handler table. Each instruction carries its operands in its
// opcode's operand order (Content::FindEffectOpcode), and branch targets are
// instruction indexes. The original read operand bytes through the bare
// program pointer; the cursor bounds every fetch by the script, and a refused
// fetch ends the instance.
namespace VS::Effects {
inline constexpr std::size_t kEffectScriptOpcodes = 49;

// What an opcode handler tells the loop: kYield (the original's 0, and any
// value other than 1 or 2) stops for the frame, kContinue (1) runs the next
// opcode and kEnd (2) ends the instance.
enum class ScriptStep : std::uint8_t { kYield, kContinue, kEnd };

// How a frame's run left the instance: the original returned 0 for kEnded
// (the caller frees it) and 1 for kYielded.
enum class ScriptRun : std::uint8_t { kEnded, kYielded };

// An instance's script and the index of its next instruction. While an
// opcode runs, the index is already past it: the running instruction is the
// one before.
struct ScriptCursor {
  std::span<const Content::EffectInstruction> script;
  std::uint16_t index = 0;
};

// The opcode of the instruction at the index, which then advances with
// 16-bit wrap. Refused, leaving the index, at or past the script's end.
[[nodiscard]] std::optional<std::uint8_t> FetchScriptOpcode(
    ScriptCursor& cursor);

// The running instruction, whose operands its opcode reads: the one before
// the index. None when the index is 0 or the instruction is past the
// script's end.
[[nodiscard]] std::optional<Content::EffectInstruction> CurrentInstruction(
    const ScriptCursor& cursor);

// func_800D4720 (5BF94.c:7515): moves to the target and yields the frame.
// Ends the instance when its operand is refused.
[[nodiscard]] ScriptStep YieldScriptAt(ScriptCursor& cursor);

// func_800D474C (5BF94.c:7521): moves to the target and continues. Ends the
// instance when its operand is refused.
[[nodiscard]] ScriptStep JumpScript(ScriptCursor& cursor);

// func_800D47C0 (5BF94.c:7538): the end opcode.
[[nodiscard]] ScriptStep EndScript();

// func_800D4DA8 (5BF94.c:7711): the no-operation opcode.
[[nodiscard]] ScriptStep ContinueScript();

// The step a handler's integer result means, and the integer a step returns
// through the original handler table.
[[nodiscard]] ScriptStep StepFromHandlerResult(std::int32_t result);
[[nodiscard]] std::int32_t HandlerResult(ScriptStep step);

// The instance a frame's run reads and dispatches for.
class ScriptMachine {
 public:
  ScriptMachine() = default;
  ScriptMachine(const ScriptMachine&) = delete;
  ScriptMachine& operator=(const ScriptMachine&) = delete;
  ScriptMachine(ScriptMachine&&) = delete;
  ScriptMachine& operator=(ScriptMachine&&) = delete;
  virtual ~ScriptMachine() = default;

  // The next instruction's opcode; none when the fetch is refused.
  [[nodiscard]] virtual std::optional<std::uint8_t> NextOpcode() = 0;
  // Runs the opcode's handler; none when the table has no handler for it.
  [[nodiscard]] virtual std::optional<ScriptStep> Execute(
      std::uint8_t opcode) = 0;
};

// func_800D51D8 (5BF94.c:7813): runs opcodes until one yields or ends the
// instance. A refused opcode fetch or handler ends it.
[[nodiscard]] ScriptRun RunScript(ScriptMachine& machine);

// An instance's four script registers (instance + 0x10), which opcodes set,
// test and read operands from.
inline constexpr std::size_t kScriptRegisters = 4;
using ScriptRegisters = std::array<std::uint8_t, kScriptRegisters>;

// The register the action-variant opcode loads, and the values it loads for
// the four action variants (D_800EC32C).
inline constexpr std::size_t kActionVariantRegister = 3;
inline constexpr std::size_t kActionVariantValues = 4;
using ActionVariantValues = std::array<std::uint8_t, kActionVariantValues>;

// Why an operand opcode refused: no running instruction or a target past the
// 16-bit index, a register operand past the four registers, a particle
// definition past the package's definitions, a colour preset past the seven
// presets, a timeline opcode run before the instance has a timeline, or a
// renderer past the script's renderers. The original wrote and read whatever
// followed, or read through the null timeline; no shipped program reaches one
// (the effect packages only name registers 0, 1 and 3, and every colour
// opcode names definitions its package has).
enum class ScriptRefusal : std::uint8_t {
  kOperand,
  kRegister,
  kDefinition,
  kColorPreset,
  kTimeline,
  kRenderer,
};

using OpcodeStep = std::expected<ScriptStep, ScriptRefusal>;

// func_800D47C8 (5BF94.c:7540): stores the 8-bit selector operand in the
// selector.
[[nodiscard]] OpcodeStep SetScriptSelector(ScriptCursor& cursor,
                                           std::int32_t& selector);

// func_800D487C (5BF94.c:7563): branches to the target once no renderer is
// attached.
[[nodiscard]] OpcodeStep BranchIfRenderersFinished(bool renderers_attached,
                                                   ScriptCursor& cursor);

// func_800D48E4 (5BF94.c:7576): branches to the target when the action
// variant is 0.
[[nodiscard]] OpcodeStep BranchIfActionVariantCleared(std::uint8_t variant,
                                                      ScriptCursor& cursor);

// func_800D4AB4 (5BF94.c:7625): loads the variant's value into register 3;
// a variant past the four keeps the register.
[[nodiscard]] ScriptStep LoadActionVariantRegister(
    std::uint8_t variant, const ActionVariantValues& values,
    ScriptRegisters& registers);

// func_800D4AEC (5BF94.c:7633): stores the 16-bit value operand's low byte
// in the register its register operand names.
[[nodiscard]] OpcodeStep SetScriptRegister(ScriptCursor& cursor,
                                           ScriptRegisters& registers);

// func_800D4B34 (5BF94.c:7639): branches to the target when the named
// register equals the whole 16-bit value operand, so a value past 0xFF never
// branches.
[[nodiscard]] OpcodeStep BranchIfScriptRegisterEqual(
    ScriptCursor& cursor, const ScriptRegisters& registers);

// func_800D4B90 (5BF94.c:7645): branches to the target when the count
// operand equals the instance's particle count.
[[nodiscard]] OpcodeStep BranchIfParticleCountEqual(std::uint8_t particle_count,
                                                    ScriptCursor& cursor);

// func_800D4D98 (5BF94.c:7705): clears the action variant.
[[nodiscard]] ScriptStep ClearActionVariant(std::uint8_t& variant);

// The heights func_800D49A4 gives an action effect's transforms.
inline constexpr std::int32_t kLoweredEffectHeight = -0x80;
inline constexpr std::int32_t kRaisedEffectHeight = 0x80;

// func_800D49A4 (5BF94.c:7602): lowers every transform of action effects
// 6-21, 0x21 and 0x24, and raises effect 0x38's when register 3 holds 0x2B;
// other effects keep their heights. `heights` are the package's transforms'
// Y positions.
[[nodiscard]] ScriptStep SetActionEffectVerticalOffset(
    std::uint16_t effect_id, const ScriptRegisters& registers,
    std::span<std::int32_t> heights);

// func_800D4D64 (5BF94.c:7697): the actor whose effect animation the signal
// opcode advances: the source's actor when the source is an actor part.
[[nodiscard]] std::optional<std::uint8_t> SourceActorToSignal(
    std::uint16_t source_type, std::uint8_t actor);

// A particle definition's three colour curve indexes (definition + 0xC4).
struct ParticleColorCurves {
  std::uint8_t red = 0;
  std::uint8_t green = 0;
  std::uint8_t blue = 0;

  friend bool operator==(const ParticleColorCurves&,
                         const ParticleColorCurves&) = default;
};

// func_800D4F00 (5BF94.c:7749): gives the particle operand's definition the
// red, green and blue curve operands, stored as the curve index + 1 (0 for
// none). A definition past `curves` is refused.
[[nodiscard]] OpcodeStep SetParticleColorCurves(
    ScriptCursor& cursor, std::span<ParticleColorCurves> curves);

// The colour presets an action target selects (one per element), each the
// curves of definitions 0 and 1 (D_800EC330).
inline constexpr std::size_t kParticleColorPresets = 7;
inline constexpr std::size_t kPairedDefinitions = 2;
using PairedColorPreset = std::array<ParticleColorCurves, kPairedDefinitions>;

// func_800D4FB4 (5BF94.c:7762): gives definitions 0 and 1 the preset's
// curves.
[[nodiscard]] OpcodeStep ApplyPairedColorPreset(
    std::uint16_t preset, std::span<const PairedColorPreset> presets,
    std::span<ParticleColorCurves> curves);

// A preset's five definition and curve entries (D_800EC368).
struct ColorPresetEntry {
  ParticleColorCurves curves;
  std::uint8_t definition = 0;
};
inline constexpr std::size_t kColorPresetEntries = 5;
using ColorPresetTable = std::array<ColorPresetEntry, kColorPresetEntries>;

// func_800D5088 (5BF94.c:7785): gives each entry's definition its curves,
// in entry order. Every entry is checked before any is applied.
[[nodiscard]] OpcodeStep ApplyColorPresetTable(
    std::uint16_t preset, std::span<const ColorPresetTable> tables,
    std::span<ParticleColorCurves> curves);

// func_800D5048 (5BF94.c:7776): the parent's running-child count once a
// child's script completes, wrapping in its 5-bit field as the original
// did; none without a parent.
inline constexpr std::uint8_t kChildCountMask = 0x1F;
[[nodiscard]] std::optional<std::uint8_t> CompleteChildScript(
    std::optional<std::uint8_t> parent_children);

// The codes the original passed to its empty diagnostic hook func_800CE644
// (5BF94.c:5045).
enum class EffectDiagnostic : std::uint8_t {
  kParticlePoolExhausted = 0x14,
  kInvalidInstruction = 0x1E,
};

// What a diagnostic code reports; empty for a code the original never
// passed.
[[nodiscard]] std::string_view DescribeEffectDiagnostic(std::int32_t code);

struct ScriptDiagnosticStep {
  EffectDiagnostic diagnostic;
  ScriptStep step;
};

// func_800D5150 (5BF94.c:7799): the handler of opcodes without an
// instruction reports kInvalidInstruction and yields. The original returned
// the hook's untouched v0, which held the handler's own address (the
// dispatcher's jalr target), a yield result.
[[nodiscard]] ScriptDiagnosticStep ReportInvalidInstruction();

// The effect runtime the timeline, transform, particle, renderer and spawn
// opcodes run for their instance.
class ScriptEffectHost {
 public:
  ScriptEffectHost() = default;
  ScriptEffectHost(const ScriptEffectHost&) = delete;
  ScriptEffectHost& operator=(const ScriptEffectHost&) = delete;
  ScriptEffectHost(ScriptEffectHost&&) = delete;
  ScriptEffectHost& operator=(ScriptEffectHost&&) = delete;
  virtual ~ScriptEffectHost() = default;

  // func_800D55A4 (5BF94.c:6879): replaces the instance's timeline with the
  // package's timeline `index`.
  virtual void LoadTimeline(std::uint8_t index) = 0;
  // func_800D6AEC (5BF94.c:7436): runs a frame of the instance's timeline;
  // the child effects its tracks start run from instruction
  // `child_script_index`.
  virtual void TickTimeline(std::uint16_t child_script_index) = 0;
  // Frees the instance's timeline (func_80043C60) and clears it.
  virtual void FreeTimeline() = 0;
  // func_800D0D08 (5BF94.c:6227): advances the instance's transforms.
  virtual void UpdateTransforms() = 0;
  // func_800CFEF0 (5BF94.c:5940): sets up the instance's transforms.
  virtual void InitializeTransforms() = 0;
  // func_800D78F0 (6F014.c:477): applies the package's particle gravity and
  // drag.
  virtual void UpdateParticleEnvironment() = 0;
  // func_800CE83C (5BF94.c:5114): starts a primary instance running the
  // instance's script from instruction `script_index`, with the instance's
  // source.
  virtual void SpawnScript(std::uint16_t script_index) = 0;
  // func_800CF694 (5BF94.c:5636): attaches the script renderer `index`
  // (below kScriptRenderers), started with `parameters`.
  virtual void AttachRenderer(std::uint8_t index, std::int32_t parameters) = 0;
  // UpdateEffectRenderers (EffectInstances.hpp) over the instance's
  // renderers.
  virtual void UpdateRenderers() = 0;
  // func_800D2ADC (5BF94.c:6935): emits the particles of `event` without a
  // transparency override, variant or parent.
  virtual void EmitParticles(std::uint8_t event) = 0;
};

// func_800D48A4 (5BF94.c:7569): loads the timeline operand's timeline, then
// moves to the loop operand. The original moved to the fixed byte 0xB7
// (Content::kEffectFixedLoopOffset), where E000.P, the only package whose
// script loads a timeline by immediate, runs its timeline loop; the loop
// operand holds the index of the instruction there.
[[nodiscard]] OpcodeStep LoadTimelineImmediate(ScriptCursor& cursor,
                                               ScriptEffectHost& host);

// What func_800D4DB0 maps a root instance's register value 0-3 through: the
// package parameters' timeline map (each the mapped timeline, none for an
// unmapped value), and the package's timeline count, none when it has no
// timelines.
struct TimelineRemap {
  std::array<std::optional<std::uint8_t>, kParameterTimelineCount> map{};
  std::optional<std::int32_t> timeline_count;
};

// func_800D4DB0 (5BF94.c:7713): loads the timeline the register operand's
// register value names. An instance without a parent loads the map entry of
// a value 0-3 when the entry is set and the entry + 1 (the package's
// timeline id) is below the timeline count; as in the original, an entry for
// the last timeline loads the value.
[[nodiscard]] OpcodeStep LoadRegisterTimeline(ScriptCursor& cursor,
                                              const ScriptRegisters& registers,
                                              bool has_parent,
                                              const TimelineRemap& remap,
                                              ScriptEffectHost& host);

// func_800D4E5C (5BF94.c:7728): runs a frame of the instance's timeline,
// whose child effects start at the child script operand.
[[nodiscard]] OpcodeStep TickTimelineFromScript(ScriptCursor& cursor,
                                                bool has_timeline,
                                                ScriptEffectHost& host);

// func_800D4E90 (5BF94.c:7734): branches to the target once no track of the
// timeline is active; `active_tracks` is its track mask, none without a
// timeline.
[[nodiscard]] OpcodeStep BranchIfTimelineFinished(
    std::optional<std::uint32_t> active_tracks, ScriptCursor& cursor);

// func_800D4EC0 (5BF94.c:7740): frees the instance's timeline, if any.
[[nodiscard]] ScriptStep FreeScriptTimeline(bool has_timeline,
                                            ScriptEffectHost& host);

// func_800D4984 (5BF94.c:7596): advances the instance's transforms.
[[nodiscard]] ScriptStep TickScriptTransforms(ScriptEffectHost& host);

// func_800D4A94 (5BF94.c:7619): sets up the instance's transforms.
[[nodiscard]] ScriptStep InitializeScriptTransforms(ScriptEffectHost& host);

// func_800D4D44 (5BF94.c:7691): applies the package's particle gravity and
// drag.
[[nodiscard]] ScriptStep RefreshParticleEnvironment(ScriptEffectHost& host);

// func_800D4778 (5BF94.c:7527): starts a primary instance running the
// instance's script from the script operand's instruction. No shipped script
// uses the opcode.
[[nodiscard]] OpcodeStep SpawnChildScript(ScriptCursor& cursor,
                                          ScriptEffectHost& host);

// The renderers func_800D47F4 attaches (kScriptBehaviors).
inline constexpr std::size_t kScriptRenderers = 2;

// func_800D47F4 (5BF94.c:7546): attaches the renderer operand's renderer
// with the 32-bit parameter operand, or with the instance's parameter when
// that is nonzero. A renderer past the kScriptRenderers is refused; the
// original read past the table.
[[nodiscard]] OpcodeStep AttachScriptRenderer(ScriptCursor& cursor,
                                              std::int32_t instance_parameter,
                                              ScriptEffectHost& host);

// func_800D4910 (5BF94.c:7582): updates the instance's renderers.
[[nodiscard]] ScriptStep TickScriptRenderers(ScriptEffectHost& host);

// func_800D4BD0 (5BF94.c:7651): emits the particles of the event the
// register operand's register holds, read unsigned as the original did.
[[nodiscard]] OpcodeStep EmitRegisterParticles(ScriptCursor& cursor,
                                               const ScriptRegisters& registers,
                                               ScriptEffectHost& host);
}  // namespace VS::Effects
