#pragma once

#include <cstdint>
#include <span>

namespace VS::Menu::Framework {
struct Context;
}  // namespace VS::Menu::Framework

namespace VS::Menu::Inventory {
struct InventoryScreenState;
struct InventoryTerminalContextState;

// MENUB.PRG's 644-byte menuText asset (module-relative +0x7A80).
// The accessor loads it on first use after a cold reset unless already bound.
// The bytes are checked and copied, not borrowed.
void BindLiveLootInventoryText(std::span<const std::uint8_t> bytes);
[[nodiscard]] std::span<const std::uint8_t> LiveLootInventoryText();
// MENU3.PRG (_ITEMMENU) and MENUB.PRG have independent static controllers.
int UpdateLiveSortMenu(int initialize_category);
int UpdateLiveLootSortMenu(int initialize_category);
int UpdateLiveDiscardMenu(int packed_entry);
int UpdateLiveLootDiscardMenu(int packed_entry);
int UpdateLiveItemList(int initialize);
int UpdateLiveLootItemList(int initialize);
void UpdateLiveMiscItemShortcut(int initialize);
int UpdateLiveInventoryScreen(unsigned char* step);
// The owned screen runs on the framework context's State; each call into
// copied code is a Framework::LiveCallOut.
int UpdateLiveOwnedInventoryScreen(Framework::Context& framework,
                                   InventoryScreenState& screen,
                                   InventoryTerminalContextState& context,
                                   std::uint8_t& step);

// Each overlay restores its own file-backed controller state.
void ResetInventoryTerminalModuleData();
void ResetLootInventoryTerminalModuleData();
void ResetMiscItemShortcutModuleData();
// Explicit cold-session/test reset, not an ordinary overlay-load hook.
void ResetInventoryTerminalSession();
[[nodiscard]] std::uint64_t InventoryTerminalLiveRefusalCount() noexcept;
}  // namespace VS::Menu::Inventory
