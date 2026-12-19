#pragma once

#include <cstdint>
#include <optional>
#include <span>

#include "Menu/Inventory/InventoryTerminal.hpp"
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
int UpdateLiveDiscardMenu(
    std::optional<InventoryDiscardEntry> entry = std::nullopt);
int UpdateLiveLootDiscardMenu(
    std::optional<InventoryDiscardEntry> entry = std::nullopt);
int UpdateLiveItemList(int initialize);
int UpdateLiveLootItemList(int initialize);
// MENUB.PRG's loot item list on an owned screen's framework context.
int UpdateOwnedLootItemList(Framework::Context& framework, int initialize);
void UpdateLiveMiscItemShortcut(int initialize);
// MAINMENU.PRG's misc-items shortcut on the menu frame's framework context.
void UpdateOwnedMiscItemShortcut(Framework::Context& framework, int initialize);
int UpdateLiveInventoryScreen(unsigned char* step);
// The owned screen runs on the framework context's State.
int UpdateLiveOwnedInventoryScreen(Framework::Context& framework,
                                   InventoryScreenState& screen,
                                   InventoryTerminalContextState& context,
                                   std::uint8_t& step);

// MAINMENU.PRG's reload restarts the misc shortcut's controller; MENU3.PRG's
// and MENUB.PRG's restart their own (Menu/Framework/Program.hpp).
// Explicit cold-session/test reset, not an ordinary overlay-load hook.
void ResetInventoryTerminalSession();
[[nodiscard]] std::uint64_t InventoryTerminalLiveRefusalCount() noexcept;
}  // namespace VS::Menu::Inventory
