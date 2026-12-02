#pragma once
// Hand-maintained (tools/port/owned.csv).

#include "Menu/Loot/LootRows.hpp"

namespace VS::Menu::Framework {
struct Context;
}  // namespace VS::Menu::Framework

namespace VS::Menu::Loot::Live {  // NOLINT(readability-identifier-naming)
// decomp: MENUB.PRG _displayInventoryCapacities, 8010837C
void RenderBagCapacities(int edge_x);
// decomp: MENUB.PRG _displayCurrentLoot, 80108938
void RenderLootRows(int x);
// decomp: MENUB.PRG _populateLootItem, 80108E78
void ShowLootDescription(int loot_index);
// decomp: MENUB.PRG _discardItems, 801090A4
[[nodiscard]] int UpdateLeaveConfirmation(int init);
// decomp: MENUB.PRG _organizeInventory, 80109444
[[nodiscard]] int UpdateOrganizationMenu(LootRow* loot);

// The same steps on an owned screen's framework context.
void RenderOwnedBagCapacities(Framework::Context& framework, int edge_x);
void RenderOwnedLootRows(Framework::Context& framework, int x);
void ShowOwnedLootDescription(Framework::Context& framework, int loot_index);
[[nodiscard]] int UpdateOwnedLeaveConfirmation(Framework::Context& framework,
                                               int init);
[[nodiscard]] int UpdateOwnedOrganizationMenu(Framework::Context& framework,
                                              LootRow* loot);
}  // namespace VS::Menu::Loot::Live
