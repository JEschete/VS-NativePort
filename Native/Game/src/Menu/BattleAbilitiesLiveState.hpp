#pragma once
// The battle ability screens' string tables (MENU2.PRG), filled from the disc
// by ModuleData.cpp. The rows, cursor and learned-ability lists the original
// kept beside them are owned by the framework's Battle Abilities screen
// (BattleAbilitiesTerminal.hpp AbilityScreenState).
#include <cstddef>
#include <cstdint>

namespace VS::Menu::BattleAbilities {  // NOLINT(readability-identifier-naming)
inline constexpr std::size_t kBattleAbilityStringWords = 1060;
inline constexpr std::size_t kBattleAbilityMenuStringWords = 292;

// decomp: battleAbilityStrings (src/MENU/MENU2.PRG/64.c:49): halfword
// offsets, then the strings; ModuleData.cpp fills it from the disc.
extern std::uint16_t battleAbilityStrings[kBattleAbilityStringWords];
// decomp: battleAbilityMenuStrings (src/MENU/MENU2.PRG/143C.c:16): the unlock
// screens' string table, filled the same way.
extern std::uint16_t battleAbilityMenuStrings[kBattleAbilityMenuStringWords];
}  // namespace VS::Menu::BattleAbilities
