// The room gimmick globals (Gimmicks.hpp).
#include "Field/Gimmicks.hpp"

namespace VS::Field {
namespace {
// Each group of four materials is a face-up choice followed by yaw turns.
constexpr CubeAngles CubeRotations() {
  constexpr auto kFaces = std::to_array<GimmickOrientationRow>({
      {0, 2, 0},
      {3, 0, 0},
      {0, 1, 3},
      {0, 3, 1},
      {1, 2, 0},
      {2, 0, 0},
  });
  CubeAngles rotations{};
  for (std::size_t i = 0; i < rotations.size(); ++i) {
    auto row = kFaces.at(i / kGimmickRollColumns);
    row.quarter_y =
        static_cast<std::uint8_t>((row.quarter_y + i) % kGimmickRollColumns);
    rotations[i] = row;
  }
  return rotations;
}

// The signed local axes seen along world X, Y and Z.
struct Basis {
  int x = 1;
  int y = 2;
  int z = 3;
  constexpr bool operator==(const Basis&) const = default;
};

constexpr Basis Orientation(GimmickOrientationRow row) {
  Basis axes;
  for (int i = 0; i < row.quarter_x; ++i) {
    axes = {axes.x, -axes.z, axes.y};
  }
  for (int i = 0; i < row.quarter_z; ++i) {
    axes = {-axes.y, axes.x, axes.z};
  }
  for (int i = 0; i < row.quarter_y; ++i) {
    axes = {axes.z, axes.y, -axes.x};
  }
  return axes;
}

constexpr RollTable CubeRolls(const CubeAngles& rotations) {
  RollTable rolls{};
  std::array<Basis, kGimmickOrientationCount> axes{};
  for (std::size_t i = 0; i < axes.size(); ++i) {
    axes[i] = Orientation(rotations[i]);
  }
  std::size_t next = 0;
  for (auto [x, y, z] : axes) {
    // Push directions are -Z, -X, +Z, +X.
    for (auto target :
         {Basis{x, -z, y}, Basis{y, -x, z}, Basis{x, z, -y}, Basis{-y, x, z}}) {
      std::size_t index = 0;
      while (axes.at(index) != target) ++index;
      rolls.at(next++) = static_cast<std::uint8_t>(index);
    }
  }
  return rolls;
}
}  // namespace
// decomp: D_800E85A0 (D_800E85A0@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
std::array<char, kTriggerMarkerRecordTailBytes> triggerMarkerRecordTail;

// decomp: D_800E8FA8 (D_800E8FA8@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
GimmickBytes<kGimmickPaletteParametersBytes> gimmickPaletteParameters;

// decomp: D_800E8FB4 (D_800E8FB4@BATTLE/BATTLE.PRG); contents: module image,
// relocated (ModulePointers.cpp)
std::array<void*, kGimmickModelTemplateCount> gimmickModelTemplates;

// decomp: D_800E8FD0 (D_800E8FD0@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
constexpr RollTable kGimmickRollOrientations = CubeRolls(CubeRotations());

// decomp: D_800E9030 (D_800E9030@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
constexpr CubeAngles kGimmickOrientationRotations = CubeRotations();

// decomp: D_800E90A8 (D_800E90A8@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
std::int32_t interactingGimmickId;

// decomp: D_800E919C (D_800E919C@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
GimmickBytes<kGimmickTemplateIndicesBytes> gimmickTemplateIndices;

// decomp: D_800E91AC (D_800E91AC@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
GimmickBytes<kSpinHeightStepsBytes> kGimmickSpinHeightSteps;

// decomp: D_800E91BC (D_800E91BC@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
GimmickBytes<kSpinPitchStepsBytes> kGimmickSpinPitchSteps;

// decomp: D_800E91CC (D_800E91CC@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
GimmickBytes<kSpinYawStepsBytes> kGimmickSpinYawSteps;

// decomp: D_800E91DC (D_800E91DC@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
GimmickBytes<kSpinRollStepsBytes> kGimmickSpinRollSteps;

// decomp: D_800E91EC (D_800E91EC@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
GimmickBytes<kBounceHeightStepsBytes> kGimmickBounceHeightSteps;

// decomp: D_800E91F0 (D_800E91F0@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
GimmickBytes<kTiltDepthStepsBytes> kGimmickTiltDepthSteps;

// decomp: D_800E91FC (D_800E91FC@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
GimmickBytes<kTiltAngleStepsBytes> kGimmickTiltAngleSteps;

// decomp: D_800E9208 (D_800E9208@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
GimmickBytes<kRollHeightStepsBytes> kGimmickRollHeightSteps;

// decomp: D_800E9218 (D_800E9218@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
GimmickBytes<kRollDisplacementStepsBytes> kGimmickRollDisplacementSteps;

// decomp: D_800E9228 (D_800E9228@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
GimmickBytes<kRollAngleStepsBytes> kGimmickRollAngleSteps;

// decomp: D_800E9238 (D_800E9238@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
GimmickBytes<kSquashHeightStepsBytes> kGimmickSquashHeightSteps;

// decomp: D_800E9248 (D_800E9248@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
GimmickBytes<kSquashScaleXBytes> kGimmickSquashScaleX;

// decomp: D_800E9258 (D_800E9258@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
GimmickBytes<kSquashScaleYBytes> kGimmickSquashScaleY;

// decomp: D_800E9268 (D_800E9268@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
GimmickBytes<kSquashScaleZBytes> kGimmickSquashScaleZ;

// decomp: D_800F1CDC (D_800F1CDC@BATTLE/BATTLE.PRG)
std::uint16_t roomAnimationTicks;

// decomp: D_800F1D28 (D_800F1D28@BATTLE/BATTLE.PRG)
std::array<GimmickAnimationJob, kGimmickJobCount> gimmickAnimationQueue;

// decomp: D_800F1D68 (D_800F1D68@BATTLE/BATTLE.PRG)
std::int16_t platformFreezeFrames;

// decomp: D_800F1D6A (D_800F1D6A@BATTLE/BATTLE.PRG)
std::int16_t pendingGimmickAnimationCount;

// decomp: D_800F1D6C (D_800F1D6C@BATTLE/BATTLE.PRG)
std::uint16_t triggerMarkerFrameTicks;

// decomp: D_800F1D6E (D_800F1D6E@BATTLE/BATTLE.PRG)
std::uint8_t areMovingPlatformsPaused;

// decomp: D_800F1D6F (D_800F1D6F@BATTLE/BATTLE.PRG)
char isPlatformFreezeTintActive;

// decomp: D_800F1D70 (D_800F1D70@BATTLE/BATTLE.PRG)
GimmickBytes<kPlatformBounceFramesBytes> platformBounceFrames;

// decomp: D_800F4448 (D_800F4448@BATTLE/BATTLE.PRG)
std::array<char, kGimmickPaletteColorsBytes> gimmickPaletteColors;

// decomp: D_800F45E0 (D_800F45E0@BATTLE/BATTLE.PRG)
std::array<GimmickInstance*, kGimmickInstanceCount> gimmickInstances;

// decomp: D_800F49E8 (D_800F49E8@BATTLE/BATTLE.PRG)
std::int32_t gimmickInteractionDirection;

// decomp: D_80068BEC (D_80068BEC@src/BATTLE/BATTLE.PRG/146C.c)
const BounceOffsetTable kPlatformBounceOffsets = {8, 14, 16, 11, 7, 3, 1};
}  // namespace VS::Field
