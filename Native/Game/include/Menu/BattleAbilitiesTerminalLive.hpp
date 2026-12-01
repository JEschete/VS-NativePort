#pragma once

#include "Menu/BattleAbilitiesTerminal.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/Screen.hpp"

// Binds the Battle Abilities terminal (BattleAbilitiesTerminal.hpp) to the
// caller's menu framework context, the action table and the ability button
// mappings.
namespace VS::Menu::BattleAbilities {  // NOLINT(readability-identifier-naming)
// MENU2.PRG vs_menu2_exec (64.c:665) through one framework-owned screen.
int RunLiveAbilityScreen(Framework::Context& ctx,
                         Framework::OwnedScreen<AbilityScreenState>& screen,
                         int state_index);
}  // namespace VS::Menu::BattleAbilities
