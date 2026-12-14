#include <cstdint>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/EffectPackage.hpp"
#include "Effects/EffectScriptLive.hpp"
#include "Effects/Runtime.hpp"
#include "Legacy/Psx.hpp"
#include "TestSupport/EffectProgramScope.hpp"

int Tests_LayoutAssertsLinked(void);
int Tests_AiViewsRoundTrip(void);
int Tests_EffectTimelineTrackStride(void);
int Tests_GimmickViewsRoundTrip(void);
int Tests_CollisionHeightPatterns(void);
int Tests_ActorConditionSnapshot(void);
int Tests_AiFrameCache(void);
int Tests_AiFrameStages(void);
int Tests_TargetSphereViews(void);
int Tests_AiMovementSetup(void);
int Tests_AiRelations(void);
int Tests_AiMovementDispatch(void);

TEST_CASE(
    "AI movement dispatch invokes the configured native decision callback",
    "[ai][frame]") {
  REQUIRE(Tests_AiMovementDispatch() == 1);
}

TEST_CASE(
    "AI relationships initialize sparse actors reciprocally and preserve saved "
    "fields",
    "[ai][relations]") {
  REQUIRE(Tests_AiRelations() == 1);
}

TEST_CASE(
    "AI decision timers and locomotion setup retain bounded state transitions",
    "[ai][frame]") {
  REQUIRE(Tests_AiMovementSetup() == 1);
}

TEST_CASE(
    "Targeting views preserve native lists, labels, and wireframe storage",
    "[targeting][layout]") {
  REQUIRE(Tests_TargetSphereViews() == 1);
}

TEST_CASE("AI frame stages gate on navigation and rotate perception targets",
          "[ai][frame]") {
  REQUIRE(Tests_AiFrameStages() == 1);
}

TEST_CASE("AI frame context keeps native pointers out of legacy scratch",
          "[ai][frame]") {
  REQUIRE(Tests_AiFrameCache() == 1);
}

TEST_CASE("AI condition snapshots populate the linked actor IDs before scoring",
          "[ai][condition]") {
  REQUIRE(Tests_ActorConditionSnapshot() == 1);
}

TEST_CASE("Collision height patterns retain layer offsets and surface flags",
          "[collision][room]") {
  REQUIRE(Tests_CollisionHeightPatterns() == 1);
}

TEST_CASE("Gimmick motion views retain native model and reaction fields",
          "[gimmick][layout]") {
  REQUIRE(Tests_GimmickViewsRoundTrip() == 1);
}

TEST_CASE("AI runtime views share native pointers and full state storage",
          "[ai][layout]") {
  REQUIRE(Tests_LayoutAssertsLinked() == 1);
  REQUIRE(Tests_AiViewsRoundTrip() == 1);
}

TEST_CASE("Effect timeline indexes native tracks rather than PS1-sized records",
          "[effects][layout]") {
  REQUIRE(Tests_EffectTimelineTrackStride() == 1);
}

TEST_CASE("Effect register instructions name the register before the value",
          "[effects][script]") {
  constexpr std::uint8_t kSetRegister = 16;
  const auto index = GENERATE(0U, 1U, 2U, 3U);
  const auto value = GENERATE(0U, 1U, 2U, 255U, 0x101U, 0x202U, 0x3FFU);
  const VS::test_support::EffectProgramScope program{
      VS::Content::EffectInstruction{.opcode = kSetRegister,
                                     .operands = {index, value}}};
  auto instance = program.InstanceAt(1);
  for (unsigned reg = 0; reg < 4; ++reg) {
    instance.registers[reg] = static_cast<char>(0x40 + reg);
  }
  REQUIRE(VS::Effects::LiveSetEffectScriptRegister(&instance) == 1);
  CHECK(instance.script_index == 1);
  for (unsigned reg = 0; reg < 4; ++reg) {
    CHECK(static_cast<std::uint8_t>(instance.registers[reg]) ==
          (reg == index ? static_cast<std::uint8_t>(value) : 0x40 + reg));
  }
}

TEST_CASE("Effect register branches compare operands in their spec order",
          "[effects][script]") {
  constexpr std::uint8_t kBranchIfRegisterEqual = 17;
  constexpr std::uint32_t kTarget = 0x1234;
  const auto index = GENERATE(0U, 1U, 2U, 3U);
  const auto value = GENERATE(0U, 1U, 2U, 255U, 0x101U);
  const bool equal = GENERATE(false, true);
  const VS::test_support::EffectProgramScope program{
      VS::Content::EffectInstruction{.opcode = kBranchIfRegisterEqual,
                                     .operands = {index, value, kTarget}}};
  auto instance = program.InstanceAt(1);
  instance.registers[index] = static_cast<char>(equal ? value : value ^ 1U);
  REQUIRE(VS::Effects::LiveBranchIfEffectRegisterEqual(&instance) == 1);
  CHECK(instance.script_index == (equal && value <= 255U ? kTarget : 1U));
}
