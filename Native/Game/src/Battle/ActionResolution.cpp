// Action resolution's shared state (ActionResolution.hpp).
#include "Battle/ActionResolution.hpp"

namespace VS::Battle {
// decomp: D_800E8200 (D_800E8200@BATTLE/BATTLE.PRG); contents: module image
// (ModuleData.cpp)
std::array<std::uint8_t, kLimbInjuryStatusBytes> limbInjuryStatusIds;
// decomp: _actionEffectMediators (_actionEffectMediators@BATTLE/BATTLE.PRG);
// contents: module image, relocated (ModulePointers.cpp)
ActionEffectMediatorTable actionEffectMediators;
}  // namespace VS::Battle
