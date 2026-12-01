#pragma once

#include <cstdint>

#include "Menu/BattleAbilitiesTerminal.hpp"

namespace VS::Menu::Framework {
struct Context;
}

namespace VS::Menu::BattleAbilities {  // NOLINT(readability-identifier-naming)
void LiveToggleButtonAssignment(int type, int button, int ability_index);
int LiveUpdateAssignments();
int LiveUpdateChainAbilityMenu(int initialize);
int LiveUpdateDefenseAbilityMenu(int initialize);
void LiveDrawNextUnlockPoints(int x_offset);
int LiveUpdateOwnedAbilityScreen(AbilityScreenState& state,
                                 Framework::Context* context = nullptr);
int LiveUpdateAbilityScreen(std::uint8_t* phase);

// Reload and cold reset restore image-backed statics. Owned screens discard
// their row records when the module generation changes.
void ResetLiveAbilityTerminalModuleState();
void ResetLiveAbilityTerminalColdState();
}  // namespace VS::Menu::BattleAbilities
