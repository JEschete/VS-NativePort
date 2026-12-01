#include "Menu/BattleAbilitiesLiveState.hpp"

#include <cstdint>

namespace VS::Menu::BattleAbilities {  // NOLINT(readability-identifier-naming)
// decomp: battleAbilityStrings (src/MENU/MENU2.PRG/64.c:49): filled from the
// disc (ModuleData.cpp).
std::uint16_t battleAbilityStrings[kBattleAbilityStringWords];
// decomp: battleAbilityMenuStrings (src/MENU/MENU2.PRG/143C.c:16): filled from
// the disc (ModuleData.cpp).
std::uint16_t battleAbilityMenuStrings[kBattleAbilityMenuStringWords];
}  // namespace VS::Menu::BattleAbilities
