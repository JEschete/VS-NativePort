#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <type_traits>

#include <catch2/catch_test_macros.hpp>

#include "Actors/SequencePlayback.hpp"
#include "Content/ModuleData.hpp"
#include "Legacy/Psx.hpp"

int Tests_BlendSequencePose(int mode);
int Tests_ModelWorkspaceIsolation(void);
int Tests_ModelProjectionGroups(void);
int Tests_ModelPolygonPackets(int colored, int split);
int TestsModelGimmickOverridePackets(unsigned state, unsigned pulse_mask,
                                     int limb);
int TestsModelWeaponOverridePackets(unsigned state, unsigned pulse_mask,
                                    int limb);
int TestsModelLimbPalettePackets(int colored, int split, int limb,
                                 unsigned pulse_mask);
int TestsModelAppearancePackets(int colored, int split, unsigned state,
                                unsigned pulse_mask);
int Tests_ActorPoseHierarchy(void);
int Tests_ProjectedBoneEndpoints(void);
int TestBoneEndpointOwner(int owner, int endpoint);
int TestScriptedEffectTargetBinding(int scenario);
int TestOptionalActorScriptSlide(int present, int rate, int skip);
int TestOptionalMovementWrapper(int operation, int rate);
int TestGimmickStackTop(int scenario);
int Tests_RoomSpawnCountGuard(void);
int Tests_GimmickRoomScale(void);
int Tests_DirectMovementCommand(void);
int Tests_TargetSphereWireframe(void);
int Tests_TargetLabelStride(void);
int Tests_SparseIdlePoseReset(void);
int Tests_ActionCameraRecovery(void);

TEST_CASE(
    "Action recovery reads the owning camera state rather than detached "
    "aliases",
    "[targeting][recovery]") {
  REQUIRE(Tests_ActionCameraRecovery() == 1);
}

TEST_CASE(
    "Idle pose reset accepts empty actor slots and preserves protected "
    "transitions",
    "[actors][movement]") {
  REQUIRE(Tests_SparseIdlePoseReset() == 1);
}

TEST_CASE(
    "Target-label animation follows native label stride without damaging text "
    "pointers",
    "[targeting][labels]") {
  REQUIRE(Tests_TargetLabelStride() == 1);
}

TEST_CASE("Targeting wireframes project and link shaded segments natively",
          "[targeting][render]") {
  REQUIRE(Tests_TargetSphereWireframe() == 1);
}

TEST_CASE(
    "Direct movement writes direction and speed without changing unrelated "
    "actor state",
    "[actors][movement]") {
  REQUIRE(Tests_DirectMovementCommand() == 1);
}

TEST_CASE(
    "Gimmicks use the canonical room scale rather than detached scratch "
    "storage",
    "[gimmick][model]") {
  REQUIRE(Tests_GimmickRoomScale() == 1);
}

TEST_CASE(
    "Room actor spawning uses the owning MPD count with no stale spawn flag",
    "[actors][loading]") {
  REQUIRE(Tests_RoomSpawnCountGuard() == 1);
}

TEST_CASE(
    "Projected bone endpoints retain packed screen coordinates and full depth",
    "[actors][model]") {
  REQUIRE(Tests_ProjectedBoneEndpoints() == 1);
}

TEST_CASE("Live actor pose retains hierarchy and independent accumulated scale",
          "[actors][model]") {
  REQUIRE(Tests_ActorPoseHierarchy() == 1);
}

TEST_CASE("Flat and colored model polygons preserve UVs and native ordering",
          "[actors][model]") {
  CHECK(Tests_ModelPolygonPackets(0, 0) == 1);
  CHECK(Tests_ModelPolygonPackets(1, 0) == 1);
  CHECK(Tests_ModelPolygonPackets(0, 1) == 1);
  CHECK(Tests_ModelPolygonPackets(0, -1) == 1);
}

TEST_CASE(
    "Model projection applies each vertex group's bone and rejects invalid "
    "bounds",
    "[actors][model]") {
  REQUIRE(Tests_ModelProjectionGroups() == 1);
}

TEST_CASE(
    "Actor model workspace is independent of frame scratch and copies the "
    "camera pointee",
    "[actors][model]") {
  REQUIRE(Tests_ModelWorkspaceIsolation() == 1);
}

TEST_CASE("Pose blending preserves fixed-point branches and the copied pose",
          "[actors][sequence]") {
  CHECK(Tests_BlendSequencePose(0) == 1);
  CHECK(Tests_BlendSequencePose(1) == 1);
  CHECK(Tests_BlendSequencePose(2) == 1);
}

TEST_CASE("Selected limb polygons use only their own pulsed palette",
          "[actors][model][targeting][palette]") {
  for (int limb = 0; limb < 8; ++limb) {
    const unsigned selected = 0x80u >> limb;
    const unsigned other = 0x80u >> ((limb + 1) % 8);
    CHECK(TestsModelLimbPalettePackets(0, 0, limb, selected) == 1);
    CHECK(TestsModelLimbPalettePackets(1, 0, limb, selected) == 1);
    CHECK(TestsModelLimbPalettePackets(0, 1, limb, selected) == 1);
    CHECK(TestsModelLimbPalettePackets(0, -1, limb, selected) == 1);
    CHECK(TestsModelLimbPalettePackets(0, 0, limb, other) == 1);
    CHECK(TestsModelLimbPalettePackets(1, 0, limb, other) == 1);
  }
  CHECK(TestsModelLimbPalettePackets(0, 0, 8, 0xFF) == 1);
  CHECK(TestsModelLimbPalettePackets(1, 0, 8, 0xFF) == 1);
}
TEST_CASE("Actor appearance materials preserve original blend dispatch",
          "[actors][appearance][render]") {
  for (unsigned state = 0; state < 16; ++state) {
    for (unsigned pulse : {0U, 0xFFU}) {
      CAPTURE(state, pulse);
      CHECK(TestsModelAppearancePackets(0, 0, state, pulse) == 1);
      CHECK(TestsModelAppearancePackets(1, 0, state, pulse) == 1);
      CHECK(TestsModelAppearancePackets(0, 1, state, pulse) == 1);
      CHECK(TestsModelAppearancePackets(0, -1, state, pulse) == 1);
    }
  }
}

namespace {
void CheckGimmickOverride(unsigned state, unsigned pulse) {
  for (int limb = 0; limb < 9; ++limb) {
    CAPTURE(state, pulse, limb);
    CHECK(TestsModelGimmickOverridePackets(state, pulse, limb) == 1);
  }
}

void CheckWeaponOverride(unsigned state, unsigned pulse) {
  for (int limb = 0; limb < 9; ++limb) {
    CAPTURE(state, pulse, limb);
    CHECK(TestsModelWeaponOverridePackets(state, pulse, limb) == 1);
  }
}
}  // namespace

TEST_CASE("Gimmick overrides preserve every material state and limb palette",
          "[actors][appearance][render][gimmick-override]") {
  for (unsigned state = 0; state < 16; ++state) {
    for (unsigned pulse : {0U, 0x80U, 0xFFU}) {
      CheckGimmickOverride(state, pulse);
    }
  }
}

TEST_CASE("Original gimmick override address has no C entry after promotion",
          "[actors][appearance][render][gimmick-override]") {
  const auto symbols = VS::Content::ModuleSymbols();
  CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                          0x800B5C30u) == nullptr);
}

TEST_CASE("Weapon overrides preserve the source matrix-byte palette mask",
          "[actors][appearance][render][weapon-override]") {
  for (unsigned state = 0; state < 16; ++state) {
    for (unsigned pulse : {0U, 0x80U, 0xFFU}) {
      CheckWeaponOverride(state, pulse);
    }
  }
}

TEST_CASE("Original weapon override address has no C entry after promotion",
          "[actors][appearance][render][weapon-override]") {
  const auto symbols = VS::Content::ModuleSymbols();
  CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                          0x800B516Cu) == nullptr);
}

TEST_CASE(
    "Scripted effects retain required bindings and start absent targets "
    "on their empty slot",
    "[event][effects][effect-binding]") {
  for (int scenario = 0; scenario < 10; ++scenario) {
    CAPTURE(scenario);
    CHECK(TestScriptedEffectTargetBinding(scenario) == 1);
  }
}

// EVENT0014 plays effect 205 on direct slot 2 (offset 2210) before spawning
// slot 2 at offset 2349; the original starts the effect on the empty slot.
TEST_CASE("Direct-slot effect starts on an empty slot on repeat entry",
          "[event][effects][effect-binding]") {
  for (int repeat = 0; repeat < 2; ++repeat) {
    CAPTURE(repeat);
    CHECK(TestScriptedEffectTargetBinding(10) == 1);
  }
}

TEST_CASE(
    "Bone endpoints resolve actor and gimmick owners before reading models",
    "[actors][gimmick][model][bone-owner]") {
  for (int index = 0; index < 36; ++index) {
    const int owner = (index / 3) % 6;
    const int endpoint = index % 3;
    CAPTURE(index, owner, endpoint);
    CHECK(TestBoneEndpointOwner(owner, endpoint) == 1);
  }
}

TEST_CASE("Scripted world slides preserve optional actor bindings and rates",
          "[event][actors][optional-actor]") {
  constexpr int kRates[] = {-1, 0, 3};
  for (int index = 0; index < 12; ++index) {
    const int present = index < 6;
    const int rate = kRates[(index / 2) % 3];
    const int skip = index % 2;
    CAPTURE(present, rate, skip);
    CHECK(TestOptionalActorScriptSlide(present, rate, skip) == 1);
  }
}

TEST_CASE("Optional actor movement wrappers preserve absent binding no-ops",
          "[event][actors][optional-movement]") {
  constexpr int kRates[] = {-1, 0, 3};
  for (int index = 0; index < 24; ++index) {
    const int operation = index / 3;
    const int rate = kRates[index % 3];
    CAPTURE(operation, rate);
    CHECK(TestOptionalMovementWrapper(operation, rate) == 1);
  }
}

TEST_CASE(
    "Gimmick stack teardown accepts no top and retains supported fall behavior",
    "[gimmick][stack-top]") {
  CHECK(TestGimmickStackTop(0) == 1);
  CHECK(TestGimmickStackTop(1) == 1);
  CHECK(TestGimmickStackTop(2) == 1);
}
