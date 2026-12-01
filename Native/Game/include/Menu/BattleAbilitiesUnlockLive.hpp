#pragma once

#include <cstdint>
#include <span>

#include "Menu/BattleAbilities.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/Screen.hpp"

// Binds the unlock notifications and the ability row builder
// (BattleAbilities.hpp) to the caller's menu framework context, the action
// table, the learning progress and the information box.
namespace VS::Menu::BattleAbilities {  // NOLINT(readability-identifier-naming)
struct AbilityScreenState;

// MENU2.PRG vs_menu2_actionUnlock (143C.c:426) through one framework-owned
// screen.
int RunLiveUnlockNotifications(
    Framework::Context& ctx,
    Framework::OwnedScreen<UnlockNotificationScreen>& screen, int state_index);
// MENU2.PRG setRiskCost (64.c:22): the action's Risk into the cost panel.
void SetLiveRiskCost(Framework::Context& ctx, int action);
// MENU2.PRG initAbilityMenu (64.c:73): the learned rows into the screen's
// storage, from two text pointers per row (name, then description).
int CreateLiveAbilityRows(Framework::Context& ctx, AbilityScreenState& screen,
                          int count, AbilityMenuType type,
                          std::span<std::uint16_t* const> menu_text);
}  // namespace VS::Menu::BattleAbilities
