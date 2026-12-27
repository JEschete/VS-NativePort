#pragma once
#include "Items/InventoryModel.hpp"
#include "Items/ItemRecords.hpp"
// Hand-maintained (tools/port/owned.csv).

// Binds item roles to the current model, catalog and menu workspace.
namespace VS::Menu::Framework {
struct Context;
struct MenuRow;
MenuRow* CreateLiveWeaponComponentRow(int row, Items::ItemHandle weapon,
                                      int slide);
MenuRow* CreateLiveShieldGemRow(int row, Items::ItemHandle shield, int slide);
// The two above on a screen's framework context.
MenuRow* CreateOwnedWeaponComponentRow(Context& framework, int row,
                                       Items::ItemHandle weapon, int slide);
MenuRow* CreateOwnedShieldGemRow(Context& framework, int row,
                                 Items::ItemHandle shield, int slide);
[[nodiscard]] bool LiveItemTextBound();
[[nodiscard]] bool LiveItemTextReady();
void AdvanceItemMenuEntrance();
int LoadLiveItemText(int load);
int UnloadLiveItemTextWhenReady();
}  // namespace VS::Menu::Framework
