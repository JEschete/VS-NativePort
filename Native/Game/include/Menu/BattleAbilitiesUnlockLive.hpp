#pragma once

#include <cstdint>
#include <span>

#include "Menu/BattleAbilities.hpp"

namespace VS::Menu::Framework {
struct Context;
}

namespace VS::Menu::BattleAbilities {  // NOLINT(readability-identifier-naming)
struct AbilityScreenState;

int LiveUpdateBreakArtUnlock(int initialize);
[[nodiscard]] char* LiveUnlockDescription(int ability);
int LiveUpdateAbilityUnlock(int initialize);
int LiveUpdateUnlockNotifications(char* state);
int LiveUpdateUnlockNotificationScreen(UnlockNotificationScreen& screen);
void LiveSetRiskCost(int action);
void LiveSetRiskCostInContext(int action, Framework::Context& context);
int LiveCreateAbilityRows(int count, int type,
                          std::span<std::uint16_t* const> menu_text,
                          Framework::Context* context = nullptr,
                          AbilityScreenState* screen_state = nullptr);
// Original 0x80102928 entry: callers supply two text pointers per row.
int LiveCreateAbilityRowsEntry(int count, int type, std::uint16_t** menu_text);

// MENU2 reload resets these transient values; the menu/heap owner frees rows.
void ResetLiveAbilityFoundationState();
}  // namespace VS::Menu::BattleAbilities
