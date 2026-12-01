#pragma once

#include <cstdint>

#include "Menu/Loot/LootTerminal.hpp"

namespace VS::Menu::Loot {
int UpdateLiveInventoryTransition(int initialize_category);
int UpdateLiveDisassembly(int initialize_row);
int UpdateLiveStackConsolidation(int initialize_row);
int UpdateLiveLootSelection(int initialize);
int UpdateLiveLootScreen(unsigned char* step);
// The menu framework's loot screen: one step of `step` on the controllers it
// owns instead of the module's statics.
int UpdateLiveOwnedLootScreen(std::uint8_t& step, LootControllers& owned);

// Restores file-backed controllers without releasing the owned workspace.
void ResetLootTerminalModuleData();
// Cold-session reset releases native-owned storage and invalidates its
// borrowed globals; never use this as the ordinary overlay reload hook.
void ResetLootTerminalSession();
[[nodiscard]] std::uint64_t LootTerminalLiveRefusalCount() noexcept;
}  // namespace VS::Menu::Loot
