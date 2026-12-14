#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <iterator>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/EffectPackage.hpp"
#include "Effects/EffectScript.hpp"
#include "Effects/EffectScriptLive.hpp"
#include "Effects/Package.hpp"
#include "Effects/Runtime.hpp"
#include "Effects/SpawnRequest.hpp"
#include "Effects/Timeline.hpp"
#include "TestSupport/EffectProgramScope.hpp"

namespace {
namespace fx = VS::Effects;
using fx::ScriptCursor;
using fx::ScriptRun;
using fx::ScriptStep;
using Script = fx::LiveEffectScript;
using Program = VS::test_support::EffectProgramScope;
using Operands = std::array<std::uint32_t, VS::Content::kEffectOperandLimit>;

// An instruction with its operands in its opcode's operand order.
VS::Content::EffectInstruction Op(std::uint8_t opcode, Operands operands = {}) {
  return {.opcode = opcode, .operands = operands};
}

// The opcodes of the instructions these tests run directly, as the effect
// packages number them.
constexpr std::uint8_t kSpawnScript = 2;
constexpr std::uint8_t kSetSelector = 4;
constexpr std::uint8_t kAttachRenderer = 5;
constexpr std::uint8_t kBranchIfRenderersFinished = 6;
constexpr std::uint8_t kLoadTimeline = 7;
constexpr std::uint8_t kBranchIfVariantCleared = 8;
constexpr std::uint8_t kSetRegister = 16;
constexpr std::uint8_t kBranchIfRegisterEqual = 17;
constexpr std::uint8_t kBranchIfParticleCount = 22;
constexpr std::uint8_t kEmitParticles = 32;
constexpr std::uint8_t kLoadRegisterTimeline = 41;
constexpr std::uint8_t kTickTimeline = 42;
constexpr std::uint8_t kBranchIfTimelineFinished = 43;
constexpr std::uint8_t kSetColorCurves = 45;

// The first instruction index past the cursor's 16 bits.
constexpr std::uint32_t kPastIndex = 0x10000;

// Opcodes are their read order; each executes the next scripted step, and
// the program holds `readable` opcodes.
class ScriptedMachine final : public fx::ScriptMachine {
 public:
  ScriptedMachine(std::vector<std::optional<ScriptStep>> steps,
                  std::size_t readable)
      : steps_(std::move(steps)), readable_(readable) {}

  std::optional<std::uint8_t> NextOpcode() override {
    if (reads_ >= readable_) return std::nullopt;
    return static_cast<std::uint8_t>(reads_++);
  }

  std::optional<ScriptStep> Execute(std::uint8_t opcode) override {
    executed.push_back(opcode);
    return steps_.at(opcode);
  }

  std::vector<std::uint8_t> executed;

 private:
  std::vector<std::optional<ScriptStep>> steps_;
  std::size_t readable_;
  std::size_t reads_ = 0;
};

fx::LiveEffectInstance* AsInstance(void* instance) {
  return static_cast<fx::LiveEffectInstance*>(instance);
}

int YieldHandler(void* /*instance*/) { return 0; }
int OddHandler(void* /*instance*/) { return 7; }
int ContinueHandler(void* instance) {
  return fx::LiveContinueEffectScript(AsInstance(instance));
}
int EndHandler(void* instance) {
  return fx::LiveEndEffectScript(AsInstance(instance));
}
int JumpHandler(void* instance) {
  return fx::LiveJumpEffectScript(AsInstance(instance));
}
int YieldAtHandler(void* instance) {
  return fx::LiveYieldEffectScriptAtOffset(AsInstance(instance));
}

constexpr std::uint8_t kOpYield = 0;
constexpr std::uint8_t kOpContinue = 1;
constexpr std::uint8_t kOpEnd = 2;
constexpr std::uint8_t kOpJump = 3;
constexpr std::uint8_t kOpYieldAt = 4;
constexpr std::uint8_t kOpOdd = 5;
constexpr std::uint8_t kOpMissing = 6;
constexpr std::uint8_t kOpPastTable = 49;

// Installs test handlers in the production handler table while it lives.
class HandlerTableScope {
 public:
  HandlerTableScope() : saved_(std::to_array(fx::scriptOpcodeHandlers)) {
    std::ranges::fill(fx::scriptOpcodeHandlers, nullptr);
    fx::scriptOpcodeHandlers[kOpYield] = YieldHandler;
    fx::scriptOpcodeHandlers[kOpContinue] = ContinueHandler;
    fx::scriptOpcodeHandlers[kOpEnd] = EndHandler;
    fx::scriptOpcodeHandlers[kOpJump] = JumpHandler;
    fx::scriptOpcodeHandlers[kOpYieldAt] = YieldAtHandler;
    fx::scriptOpcodeHandlers[kOpOdd] = OddHandler;
  }
  HandlerTableScope(const HandlerTableScope&) = delete;
  HandlerTableScope& operator=(const HandlerTableScope&) = delete;
  HandlerTableScope(HandlerTableScope&&) = delete;
  HandlerTableScope& operator=(HandlerTableScope&&) = delete;
  ~HandlerTableScope() {
    std::ranges::copy(saved_, std::begin(fx::scriptOpcodeHandlers));
  }

 private:
  decltype(std::to_array(fx::scriptOpcodeHandlers)) saved_;
};

using Refusal = fx::ScriptRefusal;
constexpr fx::OpcodeStep kContinued{ScriptStep::kContinue};
constexpr fx::OpcodeStep kOperandRefused{std::unexpect, Refusal::kOperand};
constexpr fx::OpcodeStep kRegisterRefused{std::unexpect, Refusal::kRegister};

// Restores the selector, the action variant and its four values.
class ScriptGlobalsScope {
 public:
  ScriptGlobalsScope()
      : selector_(fx::scriptSelector),
        variant_(fx::actionVariant),
        values_(VariantValues()) {}
  ScriptGlobalsScope(const ScriptGlobalsScope&) = delete;
  ScriptGlobalsScope& operator=(const ScriptGlobalsScope&) = delete;
  ScriptGlobalsScope(ScriptGlobalsScope&&) = delete;
  ScriptGlobalsScope& operator=(ScriptGlobalsScope&&) = delete;
  ~ScriptGlobalsScope() {
    fx::scriptSelector = selector_;
    fx::actionVariant = variant_;
    std::ranges::copy(values_, std::begin(fx::actionVariantValues));
  }

  static void SetVariantValues(std::array<char, fx::kActionVariantValues> to) {
    std::ranges::copy(to, std::begin(fx::actionVariantValues));
  }

 private:
  static std::array<char, fx::kActionVariantValues> VariantValues() {
    std::array<char, fx::kActionVariantValues> values{};
    std::ranges::copy_n(std::begin(fx::actionVariantValues), values.size(),
                        values.begin());
    return values;
  }

  int selector_;
  std::uint8_t variant_;
  std::array<char, fx::kActionVariantValues> values_;
};
}  // namespace

TEST_CASE("Effect script fetches advance one instruction and stop at the end",
          "[effect-script]") {
  const Script script{Op(0x12), Op(0x2E)};
  ScriptCursor cursor{.script = script, .index = 0};
  CHECK(fx::FetchScriptOpcode(cursor) == std::optional<std::uint8_t>{0x12});
  CHECK(cursor.index == 1);
  CHECK(fx::FetchScriptOpcode(cursor) == std::optional<std::uint8_t>{0x2E});
  CHECK(cursor.index == 2);
  CHECK_FALSE(fx::FetchScriptOpcode(cursor));
  CHECK(cursor.index == 2);

  ScriptCursor empty{};
  CHECK_FALSE(fx::FetchScriptOpcode(empty));
  CHECK(empty.index == 0);
}

TEST_CASE("Effect script fetches wrap the 16-bit index as the original did",
          "[effect-script]") {
  Script script(std::size_t{kPastIndex});
  script.back().opcode = 0xAB;
  ScriptCursor cursor{.script = script, .index = 0xFFFF};
  CHECK(fx::FetchScriptOpcode(cursor) == std::optional<std::uint8_t>{0xAB});
  CHECK(cursor.index == 0);
}

TEST_CASE("Effect script operands are the instruction before the index",
          "[effect-script]") {
  const Script script{Op(kSetRegister, {1, 0x34}),
                      Op(kBranchIfRegisterEqual, {2, 0x80, 5})};
  ScriptCursor cursor{.script = script, .index = 0};
  CHECK_FALSE(fx::CurrentInstruction(cursor));
  cursor.index = 1;
  CHECK(fx::CurrentInstruction(cursor) == std::optional{script[0]});
  cursor.index = 2;
  CHECK(fx::CurrentInstruction(cursor) == std::optional{script[1]});
  cursor.index = 3;
  CHECK_FALSE(fx::CurrentInstruction(cursor));
  CHECK_FALSE(fx::CurrentInstruction(ScriptCursor{.script = {}, .index = 1}));
}

TEST_CASE("Effect script branches refuse a target only when taken",
          "[effect-script]") {
  const Script script{Op(kBranchIfRenderersFinished, {kPastIndex})};
  ScriptCursor cursor{.script = script, .index = 1};
  CHECK(fx::BranchIfRenderersFinished(false, cursor) == kOperandRefused);
  CHECK(cursor.index == 1);

  // An untaken branch reads no operand, even without a running instruction.
  CHECK(fx::BranchIfRenderersFinished(true, cursor) == kContinued);
  CHECK(cursor.index == 1);
  cursor.index = 0;
  CHECK(fx::BranchIfRenderersFinished(true, cursor) == kContinued);
  CHECK(cursor.index == 0);
  CHECK(fx::BranchIfRenderersFinished(false, cursor) == kOperandRefused);
  CHECK(cursor.index == 0);
}

TEST_CASE("Effect script jumps continue and yields stop at the target",
          "[effect-script]") {
  const Script script{Op(kOpJump, {0x10})};
  ScriptCursor cursor{.script = script, .index = 1};
  CHECK(fx::JumpScript(cursor) == ScriptStep::kContinue);
  CHECK(cursor.index == 0x10);

  cursor.index = 1;
  CHECK(fx::YieldScriptAt(cursor) == ScriptStep::kYield);
  CHECK(cursor.index == 0x10);

  CHECK(fx::EndScript() == ScriptStep::kEnd);
  CHECK(fx::ContinueScript() == ScriptStep::kContinue);
}

TEST_CASE("Effect script jumps and yields end on a refused operand",
          "[effect-script]") {
  const Script script{Op(kOpJump, {0x10}), Op(kOpYieldAt, {kPastIndex})};
  ScriptCursor cursor{.script = script, .index = 3};
  CHECK(fx::JumpScript(cursor) == ScriptStep::kEnd);
  CHECK(cursor.index == 3);
  CHECK(fx::YieldScriptAt(cursor) == ScriptStep::kEnd);
  CHECK(cursor.index == 3);

  // A target past the 16-bit index is refused.
  cursor.index = 2;
  CHECK(fx::JumpScript(cursor) == ScriptStep::kEnd);
  CHECK(cursor.index == 2);
  CHECK(fx::YieldScriptAt(cursor) == ScriptStep::kEnd);
  CHECK(cursor.index == 2);
}

TEST_CASE("Effect script handler results map to steps as the loop reads them",
          "[effect-script]") {
  CHECK(fx::StepFromHandlerResult(0) == ScriptStep::kYield);
  CHECK(fx::StepFromHandlerResult(1) == ScriptStep::kContinue);
  CHECK(fx::StepFromHandlerResult(2) == ScriptStep::kEnd);
  CHECK(fx::StepFromHandlerResult(3) == ScriptStep::kYield);
  CHECK(fx::StepFromHandlerResult(-1) == ScriptStep::kYield);
  for (const auto step :
       {ScriptStep::kYield, ScriptStep::kContinue, ScriptStep::kEnd}) {
    CHECK(fx::StepFromHandlerResult(fx::HandlerResult(step)) == step);
  }
}

TEST_CASE("Effect script runs continue until a handler yields or ends",
          "[effect-script]") {
  const auto [last, run] =
      GENERATE(std::pair{ScriptStep::kYield, ScriptRun::kYielded},
               std::pair{ScriptStep::kEnd, ScriptRun::kEnded});
  ScriptedMachine machine{
      {ScriptStep::kContinue, ScriptStep::kContinue, last, ScriptStep::kEnd},
      4};
  CHECK(fx::RunScript(machine) == run);
  CHECK(machine.executed == std::vector<std::uint8_t>{0, 1, 2});
}

TEST_CASE("Effect script runs end on a refused opcode or a missing handler",
          "[effect-script]") {
  ScriptedMachine past_end{{ScriptStep::kContinue, ScriptStep::kContinue}, 2};
  CHECK(fx::RunScript(past_end) == ScriptRun::kEnded);
  CHECK(past_end.executed == std::vector<std::uint8_t>{0, 1});

  ScriptedMachine missing{{ScriptStep::kContinue, std::nullopt}, 4};
  CHECK(fx::RunScript(missing) == ScriptRun::kEnded);
  CHECK(missing.executed == std::vector<std::uint8_t>{0, 1});
}

TEST_CASE("Live effect script runs dispatch the production handler table",
          "[effect-script]") {
  const HandlerTableScope handlers;
  const Program program{Op(kOpContinue), Op(kOpJump, {4}),    Op(kOpEnd),
                        Op(kOpEnd),      Op(kOpYieldAt, {5}), Op(kOpOdd),
                        Op(kOpYield),    Op(kOpEnd)};
  auto instance = program.InstanceAt(0);

  CHECK(fx::LiveRunEffectScript(&instance) == 1);
  CHECK(instance.script_index == 5);
  CHECK(fx::LiveRunEffectScript(&instance) == 1);
  CHECK(instance.script_index == 6);
  CHECK(fx::LiveRunEffectScript(&instance) == 1);
  CHECK(instance.script_index == 7);
  CHECK(fx::LiveRunEffectScript(&instance) == 0);
  CHECK(instance.script_index == 8);
}

TEST_CASE("Live effect script runs end on opcodes the table cannot run",
          "[effect-script]") {
  const HandlerTableScope handlers;
  const auto opcode = GENERATE(kOpMissing, kOpPastTable, std::uint8_t{0xFF});
  const Program program{Op(kOpContinue), Op(opcode), Op(kOpYield)};
  auto instance = program.InstanceAt(0);
  CHECK(fx::LiveRunEffectScript(&instance) == 0);
  CHECK(instance.script_index == 2);
}

TEST_CASE("Live effect script runs end without a script or past its end",
          "[effect-script]") {
  const HandlerTableScope handlers;
  fx::LiveEffectInstance unscripted{};
  CHECK(fx::LiveRunEffectScript(&unscripted) == 0);
  CHECK(unscripted.script_index == 0);

  const Program program{Op(kOpContinue), Op(kOpContinue)};
  auto instance = program.InstanceAt(0);
  CHECK(fx::LiveRunEffectScript(&instance) == 0);
  CHECK(instance.script_index == 2);

  auto past = program.InstanceAt(5);
  CHECK(fx::LiveRunEffectScript(&past) == 0);
  CHECK(past.script_index == 5);
}

TEST_CASE("Live effect script runs end where a target was refused",
          "[effect-script]") {
  const HandlerTableScope handlers;
  const Program program{Op(kOpContinue), Op(kOpJump, {kPastIndex})};
  auto instance = program.InstanceAt(0);
  CHECK(fx::LiveRunEffectScript(&instance) == 0);
  CHECK(instance.script_index == 2);
}

TEST_CASE("Live effect script targets store the moved index",
          "[effect-script]") {
  const Program program{Op(kOpJump, {0x1234}), Op(kOpYieldAt, {7})};
  auto instance = program.InstanceAt(1);
  CHECK(fx::LiveJumpEffectScript(&instance) == 1);
  CHECK(instance.script_index == 0x1234);

  instance.script_index = 2;
  CHECK(fx::LiveYieldEffectScriptAtOffset(&instance) == 0);
  CHECK(instance.script_index == 7);

  instance.script_index = 3;
  CHECK(fx::LiveJumpEffectScript(&instance) == 2);
  CHECK(instance.script_index == 3);
}

TEST_CASE("Live effect script entries refuse a null instance",
          "[effect-script]") {
  CHECK(fx::LiveRunEffectScript(nullptr) == 0);
  CHECK(fx::LiveJumpEffectScript(nullptr) == 2);
  CHECK(fx::LiveYieldEffectScriptAtOffset(nullptr) == 2);
  CHECK(fx::LiveEndEffectScript(nullptr) == 2);
  CHECK(fx::LiveContinueEffectScript(nullptr) == 1);
}

TEST_CASE("Effect script selectors store the zero-extended operand byte",
          "[effect-script]") {
  const Script script{Op(kSetSelector, {0xFF})};
  ScriptCursor cursor{.script = script, .index = 1};
  std::int32_t selector = -1;
  CHECK(fx::SetScriptSelector(cursor, selector) == kContinued);
  CHECK(selector == 0xFF);
  CHECK(cursor.index == 1);

  selector = 7;
  cursor.index = 0;
  CHECK(fx::SetScriptSelector(cursor, selector) == kOperandRefused);
  cursor.index = 2;
  CHECK(fx::SetScriptSelector(cursor, selector) == kOperandRefused);
  CHECK(selector == 7);
  CHECK(cursor.index == 2);
}

TEST_CASE("Effect script renderer branches wait for the renderers to finish",
          "[effect-script]") {
  const Script script{Op(kBranchIfRenderersFinished, {0x1234})};
  ScriptCursor cursor{.script = script, .index = 1};
  CHECK(fx::BranchIfRenderersFinished(false, cursor) == kContinued);
  CHECK(cursor.index == 0x1234);
  cursor.index = 1;
  CHECK(fx::BranchIfRenderersFinished(true, cursor) == kContinued);
  CHECK(cursor.index == 1);
}

TEST_CASE("Effect script variant branches wait for a cleared action variant",
          "[effect-script]") {
  const Script script{Op(kBranchIfVariantCleared, {0x1234})};
  ScriptCursor cursor{.script = script, .index = 1};
  CHECK(fx::BranchIfActionVariantCleared(0, cursor) == kContinued);
  CHECK(cursor.index == 0x1234);
  cursor.index = 1;
  CHECK(fx::BranchIfActionVariantCleared(1, cursor) == kContinued);
  CHECK(cursor.index == 1);

  cursor.index = 0;
  CHECK(fx::BranchIfActionVariantCleared(0, cursor) == kOperandRefused);
  CHECK(cursor.index == 0);
}

TEST_CASE("Effect script particle-count branches compare the count operand",
          "[effect-script]") {
  const Script script{Op(kBranchIfParticleCount, {0x90, 0x1234})};
  ScriptCursor cursor{.script = script, .index = 1};
  CHECK(fx::BranchIfParticleCountEqual(0x90, cursor) == kContinued);
  CHECK(cursor.index == 0x1234);
  cursor.index = 1;
  CHECK(fx::BranchIfParticleCountEqual(0x10, cursor) == kContinued);
  CHECK(cursor.index == 1);

  // The count is an operand, so a missing instruction refuses either way.
  cursor.index = 0;
  CHECK(fx::BranchIfParticleCountEqual(0x10, cursor) == kOperandRefused);
  CHECK(cursor.index == 0);
}

TEST_CASE("Effect script action variants below four load register 3",
          "[effect-script]") {
  constexpr fx::ActionVariantValues kValues{10, 20, 30, 40};
  for (const std::uint8_t variant : std::to_array<std::uint8_t>({0, 1, 2, 3})) {
    fx::ScriptRegisters registers{1, 2, 3, 4};
    CHECK(fx::LoadActionVariantRegister(variant, kValues, registers) ==
          ScriptStep::kContinue);
    CHECK(registers == fx::ScriptRegisters{1, 2, 3, kValues.at(variant)});
  }
  for (const std::uint8_t variant : std::to_array<std::uint8_t>({4, 5, 0xFF})) {
    fx::ScriptRegisters registers{1, 2, 3, 4};
    CHECK(fx::LoadActionVariantRegister(variant, kValues, registers) ==
          ScriptStep::kContinue);
    CHECK(registers == fx::ScriptRegisters{1, 2, 3, 4});
  }

  std::uint8_t variant = 3;
  CHECK(fx::ClearActionVariant(variant) == ScriptStep::kContinue);
  CHECK(variant == 0);
}

TEST_CASE("Effect script register writes keep the value's low byte",
          "[effect-script]") {
  const Script script{Op(kSetRegister, {1, 0x1234}),
                      Op(kSetRegister, {3, 0xFF})};
  ScriptCursor cursor{.script = script, .index = 1};
  fx::ScriptRegisters registers{1, 2, 3, 4};
  CHECK(fx::SetScriptRegister(cursor, registers) == kContinued);
  CHECK(registers == fx::ScriptRegisters{1, 0x34, 3, 4});
  CHECK(cursor.index == 1);
  cursor.index = 2;
  CHECK(fx::SetScriptRegister(cursor, registers) == kContinued);
  CHECK(registers == fx::ScriptRegisters{1, 0x34, 3, 0xFF});
  CHECK(cursor.index == 2);
}

TEST_CASE("Effect script register branches compare the whole value",
          "[effect-script]") {
  const Script script{Op(kBranchIfRegisterEqual, {2, 0x80, 0x5678}),
                      Op(kBranchIfRegisterEqual, {2, 0x180, 0x5678})};
  const fx::ScriptRegisters registers{0, 0, 0x80, 0};
  ScriptCursor cursor{.script = script, .index = 1};
  CHECK(fx::BranchIfScriptRegisterEqual(cursor, registers) == kContinued);
  CHECK(cursor.index == 0x5678);

  // 0x180 keeps the register's low byte but is not equal to it.
  cursor.index = 2;
  CHECK(fx::BranchIfScriptRegisterEqual(cursor, registers) == kContinued);
  CHECK(cursor.index == 2);
}

TEST_CASE("Effect script register operands refuse registers past the four",
          "[effect-script]") {
  const Script script{Op(kSetRegister, {4, 0x1234}),
                      Op(kBranchIfRegisterEqual, {4, 0x1234, 0x5678})};
  fx::ScriptRegisters registers{1, 2, 3, 4};
  ScriptCursor cursor{.script = script, .index = 1};
  CHECK(fx::SetScriptRegister(cursor, registers) == kRegisterRefused);
  CHECK(cursor.index == 1);
  cursor.index = 2;
  CHECK(fx::BranchIfScriptRegisterEqual(cursor, registers) == kRegisterRefused);
  CHECK(cursor.index == 2);
  CHECK(registers == fx::ScriptRegisters{1, 2, 3, 4});

  // Without a running instruction the operand is refused, whatever the
  // register.
  cursor.index = 0;
  CHECK(fx::SetScriptRegister(cursor, registers) == kOperandRefused);
  CHECK(cursor.index == 0);
  CHECK(fx::BranchIfScriptRegisterEqual(cursor, registers) == kOperandRefused);
  CHECK(registers == fx::ScriptRegisters{1, 2, 3, 4});
}

TEST_CASE("Live effect script register opcodes update the instance",
          "[effect-script]") {
  const Program program{Op(kSetRegister, {1, 0x1234}),
                        Op(kBranchIfRegisterEqual, {1, 0x34, 0x20})};
  auto instance = program.InstanceAt(1);
  CHECK(fx::LiveSetEffectScriptRegister(&instance) == 1);
  CHECK(std::bit_cast<std::uint8_t>(instance.registers[1]) == 0x34);
  CHECK(instance.script_index == 1);
  instance.script_index = 2;
  CHECK(fx::LiveBranchIfEffectRegisterEqual(&instance) == 1);
  CHECK(instance.script_index == 0x20);

  // The original compared the count as an unsigned byte.
  const Program counted{Op(kBranchIfParticleCount, {0x90, 0x40}),
                        Op(kBranchIfRenderersFinished, {0x40})};
  auto particles = counted.InstanceAt(1);
  particles.particle_count = std::bit_cast<char>(std::uint8_t{0x90});
  CHECK(fx::LiveBranchIfParticleCountEqual(&particles) == 1);
  CHECK(particles.script_index == 0x40);

  particles.script_index = 2;
  CHECK(fx::LiveBranchIfEffectRenderersFinished(&particles) == 1);
  CHECK(particles.script_index == 0x40);
}

TEST_CASE("Live effect script opcodes follow the selector and action variant",
          "[effect-script]") {
  const ScriptGlobalsScope globals;
  ScriptGlobalsScope::SetVariantValues({10, 20, 30, 40});
  const Program program{Op(kSetSelector, {0xC8}),
                        Op(kBranchIfVariantCleared, {0x1234})};
  auto instance = program.InstanceAt(1);

  CHECK(fx::LiveSetEffectScriptSelector(&instance) == 1);
  CHECK(fx::scriptSelector == 0xC8);

  fx::actionVariant = 2;
  CHECK(fx::LiveLoadActionVariantRegister(&instance) == 1);
  CHECK(instance.registers[3] == 30);
  instance.script_index = 2;
  CHECK(fx::LiveBranchIfActionVariantCleared(&instance) == 1);
  CHECK(instance.script_index == 2);
}

TEST_CASE("Live effect script variant clears release the variant branch",
          "[effect-script]") {
  const ScriptGlobalsScope globals;
  const Program program{Op(kBranchIfVariantCleared, {0x1234})};
  auto instance = program.InstanceAt(1);

  fx::actionVariant = 2;
  CHECK(fx::LiveClearScriptActionVariant(nullptr) == 1);
  CHECK(fx::actionVariant == 0);
  CHECK(fx::LiveBranchIfActionVariantCleared(&instance) == 1);
  CHECK(instance.script_index == 0x1234);
}

TEST_CASE("Live effect script register opcodes end on refused operands",
          "[effect-script]") {
  const Program program{Op(kSetRegister, {4, 0x1234}),
                        Op(kBranchIfRegisterEqual, {4, 0x1234, 0x5678})};
  auto instance = program.InstanceAt(1);
  instance.registers[1] = 9;
  CHECK(fx::LiveSetEffectScriptRegister(&instance) == 2);
  CHECK(instance.script_index == 1);
  instance.script_index = 3;
  CHECK(fx::LiveSetEffectScriptRegister(&instance) == 2);
  CHECK(instance.script_index == 3);
  CHECK(instance.registers[1] == 9);
  instance.script_index = 2;
  CHECK(fx::LiveBranchIfEffectRegisterEqual(&instance) == 2);
}

TEST_CASE("Live effect script operand opcodes refuse null instances",
          "[effect-script]") {
  CHECK(fx::LiveSetEffectScriptSelector(nullptr) == 2);
  CHECK(fx::LiveBranchIfEffectRenderersFinished(nullptr) == 2);
  CHECK(fx::LiveBranchIfActionVariantCleared(nullptr) == 2);
  CHECK(fx::LiveLoadActionVariantRegister(nullptr) == 2);
  CHECK(fx::LiveSetEffectScriptRegister(nullptr) == 2);
  CHECK(fx::LiveBranchIfEffectRegisterEqual(nullptr) == 2);
  CHECK(fx::LiveBranchIfParticleCountEqual(nullptr) == 2);
}

namespace {
using Heights = std::array<std::int32_t, 3>;
constexpr Heights Filled(std::int32_t height) {
  return {height, height, height};
}
constexpr Heights kLowered = Filled(fx::kLoweredEffectHeight);
constexpr Heights kRaised = Filled(fx::kRaisedEffectHeight);
constexpr Heights kKept{5, -6, 7};

Heights OffsetHeights(std::uint16_t effect_id, std::uint8_t register3 = 0) {
  Heights heights = kKept;
  fx::ScriptRegisters registers{};
  registers[fx::kActionVariantRegister] = register3;
  CHECK(fx::SetActionEffectVerticalOffset(effect_id, registers, heights) ==
        ScriptStep::kContinue);
  return heights;
}
}  // namespace

TEST_CASE("Effect script vertical offsets lower effects 6-21, 0x21 and 0x24",
          "[effect-script]") {
  CHECK(OffsetHeights(6) == kLowered);
  CHECK(OffsetHeights(21) == kLowered);
  CHECK(OffsetHeights(0x21) == kLowered);
  CHECK(OffsetHeights(0x24) == kLowered);
  CHECK(OffsetHeights(5) == kKept);
  CHECK(OffsetHeights(22) == kKept);
  CHECK(OffsetHeights(0xFFFF) == kKept);
}

TEST_CASE("Effect script vertical offsets raise effect 0x38 for variant 0x2B",
          "[effect-script]") {
  CHECK(OffsetHeights(0x38, 0x2B) == kRaised);
  CHECK(OffsetHeights(0x38, 0x2A) == kKept);
  CHECK(OffsetHeights(0x37, 0x2B) == kKept);
}

TEST_CASE("Effect script source signals name only actor-part sources",
          "[effect-script]") {
  CHECK(fx::SourceActorToSignal(4, 7) == std::optional<std::uint8_t>{7});
  CHECK(fx::SourceActorToSignal(4, 0xFF) == std::optional<std::uint8_t>{0xFF});
  CHECK_FALSE(fx::SourceActorToSignal(3, 7).has_value());
  CHECK_FALSE(fx::SourceActorToSignal(0x104, 7).has_value());
}

namespace {
using Curves = fx::ParticleColorCurves;
using Step = fx::OpcodeStep;
constexpr Step kDefinitionRefused{std::unexpect, Refusal::kDefinition};
constexpr Step kPresetRefused{std::unexpect, Refusal::kColorPreset};
// Definition 2 with red 45, green 51 and blue 38.
constexpr Operands kColorOperands{2, 45, 51, 38};
constexpr Curves kOperandCurves{.red = 45, .green = 51, .blue = 38};
constexpr Curves kOldCurves{.red = 1, .green = 2, .blue = 3};

// Binds a package with `definitions` as its particle definitions while it
// lives.
class DefinitionPackageScope {
 public:
  explicit DefinitionPackageScope(
      std::span<fx::LiveParticleDefinition> definitions)
      : saved_(fx::package) {
    package_.particle_definitions = definitions;
    fx::package = &package_;
  }
  DefinitionPackageScope(const DefinitionPackageScope&) = delete;
  DefinitionPackageScope& operator=(const DefinitionPackageScope&) = delete;
  DefinitionPackageScope(DefinitionPackageScope&&) = delete;
  DefinitionPackageScope& operator=(DefinitionPackageScope&&) = delete;
  ~DefinitionPackageScope() { fx::package = saved_; }

 private:
  fx::LiveEffectPackage package_{};
  fx::LiveEffectPackage* saved_;
};

[[nodiscard]] Curves CurvesOf(const fx::LiveParticleDefinition& definition) {
  return {.red = definition.r_curve,
          .green = definition.g_curve,
          .blue = definition.b_curve};
}
}  // namespace

TEST_CASE("Effect script colour curves set the particle operand's curves",
          "[effect-script]") {
  const Script script{Op(kSetColorCurves, kColorOperands)};
  std::vector<Curves> curves(3, kOldCurves);
  ScriptCursor cursor{.script = script, .index = 1};
  CHECK(fx::SetParticleColorCurves(cursor, curves) == kContinued);
  CHECK(cursor.index == 1);
  CHECK(curves == std::vector<Curves>{kOldCurves, kOldCurves, kOperandCurves});

  const Script full{Op(kSetColorCurves, {63, 63, 63, 63})};
  ScriptCursor top{.script = full, .index = 1};
  std::vector<Curves> many(64);
  CHECK(fx::SetParticleColorCurves(top, many) == kContinued);
  CHECK(many.back() == Curves{.red = 63, .green = 63, .blue = 63});
}

TEST_CASE("Effect script colour curves refuse definitions past the package",
          "[effect-script]") {
  const Script script{Op(kSetColorCurves, kColorOperands)};
  std::vector<Curves> curves(2, kOldCurves);
  ScriptCursor cursor{.script = script, .index = 1};
  CHECK(fx::SetParticleColorCurves(cursor, curves) == kDefinitionRefused);
  CHECK(cursor.index == 1);
  CHECK(curves == std::vector<Curves>(2, kOldCurves));

  // A refused operand refuses before any definition is chosen.
  ScriptCursor none{.script = script, .index = 0};
  std::vector<Curves> enough(3, kOldCurves);
  CHECK(fx::SetParticleColorCurves(none, enough) == kOperandRefused);
  CHECK(none.index == 0);
  CHECK(enough == std::vector<Curves>(3, kOldCurves));
}

TEST_CASE("Live effect script colour curves rewrite the bound definitions",
          "[effect-script]") {
  std::array<fx::LiveParticleDefinition, 3> definitions{};
  definitions[0].r_curve = kOldCurves.red;
  const DefinitionPackageScope bound{definitions};
  const Program program{Op(kSetColorCurves, kColorOperands),
                        Op(kSetColorCurves, {3, 9, 9, 9})};
  auto instance = program.InstanceAt(1);
  CHECK(fx::LiveSetParticleColorCurvesFromScript(&instance) == 1);
  CHECK(CurvesOf(definitions[2]) == kOperandCurves);
  CHECK(CurvesOf(definitions[0]) == Curves{.red = kOldCurves.red});

  // A definition past the package's ends the instance and keeps every curve.
  instance.script_index = 2;
  CHECK(fx::LiveSetParticleColorCurvesFromScript(&instance) == 2);
  CHECK(instance.script_index == 2);
  CHECK(CurvesOf(definitions[2]) == kOperandCurves);
  CHECK(CurvesOf(definitions[1]) == Curves{});
}

TEST_CASE("Effect script paired presets set definitions 0 and 1",
          "[effect-script]") {
  const std::array<fx::PairedColorPreset, 2> presets{{
      {Curves{1, 2, 3}, Curves{4, 3, 3}},
      {Curves{3, 1, 2}, Curves{3, 4, 3}},
  }};
  std::vector<Curves> curves(3, kOldCurves);
  CHECK(fx::ApplyPairedColorPreset(1, presets, curves) == kContinued);
  CHECK(curves ==
        std::vector<Curves>{Curves{3, 1, 2}, Curves{3, 4, 3}, kOldCurves});
  CHECK(fx::ApplyPairedColorPreset(2, presets, curves) == kPresetRefused);
  std::vector<Curves> single(1, kOldCurves);
  CHECK(fx::ApplyPairedColorPreset(0, presets, single) == kDefinitionRefused);
  CHECK(single == std::vector<Curves>(1, kOldCurves));
}

TEST_CASE("Effect script preset tables apply every entry in order",
          "[effect-script]") {
  const auto entry = [](std::uint8_t definition, std::uint8_t red) {
    return fx::ColorPresetEntry{.curves = Curves{red, 0, 0},
                                .definition = definition};
  };
  const std::array<fx::ColorPresetTable, 2> tables{{
      {entry(1, 10), entry(3, 11), entry(1, 12), entry(0, 13), entry(2, 14)},
      {entry(0, 20), entry(1, 21), entry(2, 22), entry(3, 23), entry(4, 24)},
  }};
  std::vector<Curves> curves(4, kOldCurves);
  CHECK(fx::ApplyColorPresetTable(0, tables, curves) == kContinued);
  CHECK(curves == std::vector<Curves>{Curves{13, 0, 0}, Curves{12, 0, 0},
                                      Curves{14, 0, 0}, Curves{11, 0, 0}});

  // An entry past the definitions refuses the whole table.
  std::vector<Curves> kept(4, kOldCurves);
  CHECK(fx::ApplyColorPresetTable(1, tables, kept) == kDefinitionRefused);
  CHECK(kept == std::vector<Curves>(4, kOldCurves));
  CHECK(fx::ApplyColorPresetTable(2, tables, kept) == kPresetRefused);
}

TEST_CASE("Effect script child completions keep the 5-bit count wrap",
          "[effect-script]") {
  using Count = std::optional<std::uint8_t>;
  CHECK(fx::CompleteChildScript(Count{3}) == Count{2});
  CHECK(fx::CompleteChildScript(Count{1}) == Count{0});
  CHECK(fx::CompleteChildScript(Count{0}) == Count{fx::kChildCountMask});
  CHECK_FALSE(fx::CompleteChildScript(std::nullopt).has_value());
}

TEST_CASE("Effect script invalid instructions report and yield",
          "[effect-script]") {
  const fx::ScriptDiagnosticStep report = fx::ReportInvalidInstruction();
  CHECK(report.diagnostic == fx::EffectDiagnostic::kInvalidInstruction);
  CHECK(report.step == ScriptStep::kYield);
  CHECK(fx::HandlerResult(report.step) == 0);
  CHECK_FALSE(fx::DescribeEffectDiagnostic(0x1E).empty());
  CHECK_FALSE(fx::DescribeEffectDiagnostic(0x14).empty());
  CHECK(fx::DescribeEffectDiagnostic(0).empty());
}

TEST_CASE("Live effect script child completions release the parent's child",
          "[effect-script]") {
  fx::LiveEffectInstance parent{};
  parent.child_count = 2;
  fx::LiveEffectInstance child{};
  child.parent = &parent;
  CHECK(fx::LiveCompleteChildEffectScript(&child) == 1);
  CHECK(parent.child_count == 1);
  parent.child_count = 0;
  parent.frame = 0x1234;
  CHECK(fx::LiveCompleteChildEffectScript(&child) == 1);
  CHECK(parent.child_count == fx::kChildCountMask);
  CHECK(parent.frame == 0x1234);
  child.parent = nullptr;
  CHECK(fx::LiveCompleteChildEffectScript(&child) == 1);
}

TEST_CASE("Live effect script signals skip sources that are not actor parts",
          "[effect-script]") {
  fx::LiveEffectInstance instance{};
  instance.context.source.type = 3;
  CHECK(fx::LiveSignalSourceActorFromScript(&instance) == 1);
  CHECK(fx::LiveReportInvalidEffectInstruction(nullptr) == 0);
  CHECK(fx::LiveReportInvalidEffectInstruction(&instance) == 0);
  fx::LiveReportEffectDiagnostic(0x55);
}

TEST_CASE(
    "Live effect script transform and colour opcodes refuse null "
    "instances",
    "[effect-script]") {
  CHECK(fx::LiveSetActionEffectVerticalOffset(nullptr) == 2);
  CHECK(fx::LiveSignalSourceActorFromScript(nullptr) == 2);
  CHECK(fx::LiveSetParticleColorCurvesFromScript(nullptr) == 2);
  CHECK(fx::LiveApplyPairedParticleColorPreset(nullptr) == 2);
  CHECK(fx::LiveCompleteChildEffectScript(nullptr) == 2);
  CHECK(fx::LiveApplyParticleColorPresetTable(nullptr) == 2);
}

namespace {
// Records the effect runtime calls the timeline, transform and environment
// opcodes make.
class RecordingHost final : public fx::ScriptEffectHost {
 public:
  void LoadTimeline(std::uint8_t index) override { loaded.push_back(index); }
  void TickTimeline(std::uint16_t child_script_index) override {
    ticked.push_back(child_script_index);
  }
  void FreeTimeline() override { ++freed; }
  void UpdateTransforms() override { ++updated; }
  void InitializeTransforms() override { ++initialized; }
  void UpdateParticleEnvironment() override { ++refreshed; }
  void SpawnScript(std::uint16_t script_index) override {
    spawned.push_back(script_index);
  }
  void AttachRenderer(std::uint8_t index, std::int32_t parameters) override {
    attached.emplace_back(index, parameters);
  }
  void UpdateRenderers() override { ++renderer_updates; }
  void EmitParticles(std::uint8_t event) override { emitted.push_back(event); }

  std::vector<std::uint8_t> loaded;
  std::vector<std::uint16_t> ticked;
  int freed = 0;
  int updated = 0;
  int initialized = 0;
  int refreshed = 0;
  std::vector<std::uint16_t> spawned;
  std::vector<std::pair<std::uint8_t, std::int32_t>> attached;
  int renderer_updates = 0;
  std::vector<std::uint8_t> emitted;
};

constexpr Step kTimelineRefused{std::unexpect, Refusal::kTimeline};

std::vector<std::uint8_t> LoadedFor(std::uint8_t value, bool has_parent,
                                    const fx::TimelineRemap& remap) {
  const Script script{Op(kLoadRegisterTimeline, {1})};
  fx::ScriptRegisters registers{};
  registers[1] = value;
  ScriptCursor cursor{.script = script, .index = 1};
  RecordingHost host;
  CHECK(fx::LoadRegisterTimeline(cursor, registers, has_parent, remap, host) ==
        kContinued);
  CHECK(cursor.index == 1);
  return host.loaded;
}
}  // namespace

TEST_CASE("Effect script immediate timelines load and move to E000's loop",
          "[effect-script]") {
  const Script script{Op(kLoadTimeline, {0x30, 0x2A})};
  ScriptCursor cursor{.script = script, .index = 1};
  RecordingHost host;
  CHECK(fx::LoadTimelineImmediate(cursor, host) == kContinued);
  CHECK(cursor.index == 0x2A);
  CHECK(host.loaded == std::vector<std::uint8_t>{0x30});

  ScriptCursor none{.script = script, .index = 0};
  CHECK(fx::LoadTimelineImmediate(none, host) == kOperandRefused);
  CHECK(host.loaded.size() == 1);

  // A loop past the 16-bit index refuses before the timeline loads.
  const Script far{Op(kLoadTimeline, {0x31, kPastIndex})};
  ScriptCursor past{.script = far, .index = 1};
  CHECK(fx::LoadTimelineImmediate(past, host) == kOperandRefused);
  CHECK(past.index == 1);
  CHECK(host.loaded.size() == 1);
}

TEST_CASE("Effect script register timelines map root values through the map",
          "[effect-script]") {
  const fx::TimelineRemap remap{.map = {0, 1, 4, std::nullopt},
                                .timeline_count = 5};
  using Loaded = std::vector<std::uint8_t>;
  CHECK(LoadedFor(0, false, remap) == Loaded{0});
  CHECK(LoadedFor(1, false, remap) == Loaded{1});
  // An entry for the last timeline is not remapped, as in the original.
  CHECK(LoadedFor(2, false, remap) == Loaded{2});
  CHECK(LoadedFor(3, false, remap) == Loaded{3});
  CHECK(LoadedFor(4, false, remap) == Loaded{4});
  CHECK(LoadedFor(0xFF, false, remap) == Loaded{0xFF});
}

TEST_CASE("Effect script register timelines load children's values unmapped",
          "[effect-script]") {
  using Loaded = std::vector<std::uint8_t>;
  CHECK(LoadedFor(1, true,
                  {.map = {0, 1, 4, std::nullopt}, .timeline_count = 5}) ==
        Loaded{1});
  // Without a timeline count, or below a negative one, values load as read.
  CHECK(LoadedFor(1, false,
                  {.map = {0, 1, 4, std::nullopt}, .timeline_count = {}}) ==
        Loaded{1});
  CHECK(LoadedFor(0, false, {.map = {8}, .timeline_count = -1}) == Loaded{0});
  CHECK(LoadedFor(0, false, {.map = {8}, .timeline_count = 10}) == Loaded{8});
}

TEST_CASE("Effect script register timelines refuse operands and registers",
          "[effect-script]") {
  const Script script{Op(kLoadRegisterTimeline, {4})};
  ScriptCursor cursor{.script = script, .index = 1};
  RecordingHost host;
  const fx::TimelineRemap remap{};
  CHECK(fx::LoadRegisterTimeline(cursor, {}, false, remap, host) ==
        kRegisterRefused);
  CHECK(cursor.index == 1);
  cursor.index = 0;
  CHECK(fx::LoadRegisterTimeline(cursor, {}, false, remap, host) ==
        kOperandRefused);
  CHECK(host.loaded.empty());
}

TEST_CASE("Effect script timeline ticks pass the child script operand",
          "[effect-script]") {
  const Script script{Op(kTickTimeline, {0x01D4})};
  ScriptCursor cursor{.script = script, .index = 1};
  RecordingHost host;
  CHECK(fx::TickTimelineFromScript(cursor, true, host) == kContinued);
  CHECK(cursor.index == 1);
  CHECK(host.ticked == std::vector<std::uint16_t>{0x01D4});

  CHECK(fx::TickTimelineFromScript(cursor, false, host) == kTimelineRefused);
  CHECK(cursor.index == 1);
  cursor.index = 0;
  CHECK(fx::TickTimelineFromScript(cursor, true, host) == kOperandRefused);

  // The operand is read before the missing timeline refuses.
  const Script far{Op(kTickTimeline, {kPastIndex})};
  ScriptCursor past{.script = far, .index = 1};
  CHECK(fx::TickTimelineFromScript(past, false, host) == kOperandRefused);
  CHECK(host.ticked.size() == 1);
}

TEST_CASE("Effect script timeline branches wait for every track to finish",
          "[effect-script]") {
  const Script script{Op(kBranchIfTimelineFinished, {0xC5})};
  ScriptCursor cursor{.script = script, .index = 1};
  CHECK(fx::BranchIfTimelineFinished(1U, cursor) == kContinued);
  CHECK(cursor.index == 1);
  CHECK(fx::BranchIfTimelineFinished(0x80000000U, cursor) == kContinued);
  CHECK(cursor.index == 1);
  CHECK(fx::BranchIfTimelineFinished(0U, cursor) == kContinued);
  CHECK(cursor.index == 0xC5);
  cursor.index = 1;
  CHECK(fx::BranchIfTimelineFinished(std::nullopt, cursor) == kTimelineRefused);
  CHECK(cursor.index == 1);
}

TEST_CASE("Effect script timeline frees run only for a loaded timeline",
          "[effect-script]") {
  RecordingHost host;
  CHECK(fx::FreeScriptTimeline(false, host) == ScriptStep::kContinue);
  CHECK(host.freed == 0);
  CHECK(fx::FreeScriptTimeline(true, host) == ScriptStep::kContinue);
  CHECK(host.freed == 1);
}

TEST_CASE("Effect script runtime opcodes call the effect host and continue",
          "[effect-script]") {
  RecordingHost host;
  CHECK(fx::TickScriptTransforms(host) == ScriptStep::kContinue);
  CHECK(fx::InitializeScriptTransforms(host) == ScriptStep::kContinue);
  CHECK(fx::RefreshParticleEnvironment(host) == ScriptStep::kContinue);
  const std::array<int, 4> calls{host.updated, host.initialized, host.refreshed,
                                 host.freed};
  constexpr std::array<int, 4> kExpectedCalls{1, 1, 1, 0};
  CHECK(calls == kExpectedCalls);
  CHECK(host.loaded.empty());
  CHECK(host.ticked.empty());
}

TEST_CASE("Live effect script timeline branches read the instance timeline",
          "[effect-script]") {
  const Program program{Op(kBranchIfTimelineFinished, {0xC5})};
  auto instance = program.InstanceAt(1);
  fx::LiveEffectTimeline timeline{};
  timeline.active_tracks = 0;
  instance.context.timeline = &timeline;
  CHECK(fx::LiveBranchIfEffectTimelineFinished(&instance) == 1);
  CHECK(instance.script_index == 0xC5);
}

TEST_CASE("Live effect script timeline opcodes end without a timeline",
          "[effect-script]") {
  const Program program{Op(kBranchIfTimelineFinished, {0xC5}),
                        Op(kTickTimeline, {0xD4}),
                        Op(kLoadRegisterTimeline, {4})};
  auto instance = program.InstanceAt(1);
  // The original read through the null timeline; the native ends.
  CHECK(fx::LiveBranchIfEffectTimelineFinished(&instance) == 2);
  CHECK(instance.script_index == 1);
  instance.script_index = 2;
  CHECK(fx::LiveTickEffectTimelineFromScript(&instance) == 2);
  CHECK(instance.script_index == 2);
  CHECK(fx::LiveFreeEffectScriptTimeline(&instance) == 1);
  instance.script_index = 3;
  CHECK(fx::LiveLoadEffectTimelineFromRegister(&instance) == 2);
  CHECK(instance.script_index == 3);
}

TEST_CASE(
    "Live effect script timeline and transform opcodes refuse null "
    "instances",
    "[effect-script]") {
  CHECK(fx::LiveLoadEffectTimelineImmediate(nullptr) == 2);
  CHECK(fx::LiveLoadEffectTimelineFromRegister(nullptr) == 2);
  CHECK(fx::LiveTickEffectTimelineFromScript(nullptr) == 2);
  CHECK(fx::LiveBranchIfEffectTimelineFinished(nullptr) == 2);
  CHECK(fx::LiveFreeEffectScriptTimeline(nullptr) == 2);
  CHECK(fx::LiveTickEffectTransforms(nullptr) == 2);
  CHECK(fx::LiveInitializeScriptEffectTransforms(nullptr) == 2);
  CHECK(fx::LiveRefreshScriptParticleEnvironment(nullptr) == 2);
}

namespace {
constexpr Step kRendererRefused{std::unexpect, Refusal::kRenderer};
}  // namespace

TEST_CASE("F01519 child script spawns pass the script operand's instruction",
          "[effect-script][F01519]") {
  const Script script{Op(kSpawnScript, {0x1234})};
  ScriptCursor cursor{.script = script, .index = 1};
  RecordingHost host;
  CHECK(fx::SpawnChildScript(cursor, host) == kContinued);
  CHECK(cursor.index == 1);
  CHECK(host.spawned == std::vector<std::uint16_t>{0x1234});

  ScriptCursor none{.script = script, .index = 0};
  CHECK(fx::SpawnChildScript(none, host) == kOperandRefused);
  const Script far{Op(kSpawnScript, {kPastIndex})};
  ScriptCursor past{.script = far, .index = 1};
  CHECK(fx::SpawnChildScript(past, host) == kOperandRefused);
  CHECK(host.spawned.size() == 1);
}

TEST_CASE("F01522 renderer attaches pass the 32-bit parameter operand",
          "[effect-script][F01522]") {
  const Script script{Op(kAttachRenderer, {1, 0xF6781234U})};
  using Attached = std::vector<std::pair<std::uint8_t, std::int32_t>>;
  RecordingHost host;
  ScriptCursor cursor{.script = script, .index = 1};
  CHECK(fx::AttachScriptRenderer(cursor, 0, host) == kContinued);
  CHECK(cursor.index == 1);
  CHECK(host.attached == Attached{{1, static_cast<std::int32_t>(0xF6781234U)}});

  // A nonzero instance parameter replaces the operand.
  CHECK(fx::AttachScriptRenderer(cursor, -7, host) == kContinued);
  CHECK(cursor.index == 1);
  CHECK(host.attached.back() == Attached::value_type{1, -7});
}

TEST_CASE("F01522 renderer attaches refuse operands and unknown renderers",
          "[effect-script][F01522]") {
  const Script script{Op(kAttachRenderer, {2, 0xF6781234U})};
  RecordingHost host;
  ScriptCursor cursor{.script = script, .index = 1};
  CHECK(fx::AttachScriptRenderer(cursor, 0, host) == kRendererRefused);
  CHECK(cursor.index == 1);
  const auto index = GENERATE(std::uint16_t{0}, std::uint16_t{2});
  const Script valid{Op(kAttachRenderer, {0, 0xF6781234U})};
  ScriptCursor refused{.script = valid, .index = index};
  CHECK(fx::AttachScriptRenderer(refused, 0, host) == kOperandRefused);
  CHECK(host.attached.empty());
}

TEST_CASE("F01526 renderer ticks update the instance's renderers",
          "[effect-script][F01526]") {
  RecordingHost host;
  CHECK(fx::TickScriptRenderers(host) == ScriptStep::kContinue);
  CHECK(host.renderer_updates == 1);
}

TEST_CASE("F01534 register particles emit the event the register holds",
          "[effect-script][F01534]") {
  const fx::ScriptRegisters registers{0x10, 0x80, 0xFF, 3};
  RecordingHost host;
  const auto index = GENERATE(0U, 1U, 2U, 3U);
  const Script script{Op(kEmitParticles, {index})};
  ScriptCursor cursor{.script = script, .index = 1};
  CHECK(fx::EmitRegisterParticles(cursor, registers, host) == kContinued);
  CHECK(cursor.index == 1);
  CHECK(host.emitted == std::vector<std::uint8_t>{registers.at(index)});
}

TEST_CASE("F01534 register particles refuse operands and registers",
          "[effect-script][F01534]") {
  const Script script{Op(kEmitParticles, {4})};
  RecordingHost host;
  ScriptCursor cursor{.script = script, .index = 1};
  CHECK(fx::EmitRegisterParticles(cursor, {}, host) == kRegisterRefused);
  CHECK(cursor.index == 1);
  cursor.index = 0;
  CHECK(fx::EmitRegisterParticles(cursor, {}, host) == kOperandRefused);
  CHECK(host.emitted.empty());
}

TEST_CASE("F01522 the Live attach ends on an unknown renderer",
          "[effect-script][F01522]") {
  const Program program{Op(kAttachRenderer, {2, 0xF6781234U})};
  auto instance = program.InstanceAt(1);
  CHECK(fx::LiveAttachScriptRenderer(&instance) == 2);
  CHECK(instance.script_index == 1);
  CHECK(instance.context.renderer == nullptr);
}

TEST_CASE(
    "Live effect script spawn, renderer and emit opcodes refuse null "
    "instances",
    "[effect-script][F01519][F01522][F01526][F01534]") {
  CHECK(fx::LiveSpawnEffectScript(nullptr) == 2);
  CHECK(fx::LiveAttachScriptRenderer(nullptr) == 2);
  CHECK(fx::LiveTickEffectRenderers(nullptr) == 2);
  CHECK(fx::LiveEmitParticlesFromScriptRegister(nullptr) == 2);
}
