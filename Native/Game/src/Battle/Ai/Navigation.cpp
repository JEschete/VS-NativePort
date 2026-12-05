// The room navigation bindings (Navigation.hpp).
#include "Battle/Ai/Navigation.hpp"

namespace VS::Battle::Ai {
// decomp: D_800F16EC (D_800F16EC@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
std::array<DirectionDelta, kDirectionDeltaCount> directionDeltas;
// decomp: D_800F175C (D_800F175C@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
std::array<std::uint8_t, kRouteStepDirectionCount> routeStepDirections;
// decomp: D_800F58B8 (D_800F58B8@BATTLE/BATTLE.PRG)
std::uint16_t (*tileFlagMap)[kNavigationGridSide];
// decomp: D_800F58D0 (D_800F58D0@BATTLE/BATTLE.PRG)
std::uint16_t (*specialTerrainHeights)[kNavigationGridSide];
}  // namespace VS::Battle::Ai
