#pragma once
#include "Items/ItemRecords.hpp"
// Hand-maintained (tools/port/owned.csv).

// Binds the item rows (ItemRows.hpp) to their texts (ItemRowsLiveState.hpp),
// the inventory's or container's tables the menus show, the battle string
// context, vs_battle_stringBuf, the menu rows and the disc queue, in the shapes
// the copied menus call. A null record or text array, a reference outside the
// shown table and tables shown from neither the inventory nor the open
// container are refused and reported.
namespace VS::Menu::Framework {
struct Context;
struct MenuRow;
struct TextRef;
// Reuses the item formatters' resolver for caller-owned row buffers and names.
[[nodiscard]] char* ResolveLiveItemRowText(TextRef text, void* buffer,
                                           char* weapon_name);
// MAINMENU.PRG (2D10.c). The description buffer is
// kRowDescriptionBufferBytes long.
MenuRow* CreateLiveWeaponComponentRow(int row, int weapon_index, int slide);
MenuRow* CreateLiveShieldGemRow(int row, int shield_index, int slide);
// The two above on a screen's framework context.
MenuRow* CreateOwnedWeaponComponentRow(Context& framework, int row,
                                       int weapon_index, int slide);
MenuRow* CreateOwnedShieldGemRow(Context& framework, int row, int shield_index,
                                 int slide);
void FormatLiveWeaponRow(VS::Items::WeaponLoadout* weapon, char* menu_text[],
                         int* row_type, void* buffer);
void FormatLiveInventoryWeaponRow(VS::Items::InventoryWeapon* weapon,
                                  char* menu_text[], int* row_type,
                                  void* buffer);
void FormatLiveBladeRow(VS::Items::InventoryBlade* blade, char* menu_text[],
                        int* row_type, void* buffer);
void FormatLiveGripRow(VS::Items::InventoryGrip* grip, char* menu_text[],
                       int* row_type, void* buffer);
void FormatLiveShieldRow(VS::Items::ShieldLoadout* shield, char* menu_text[],
                         int* row_type, void* buffer);
void FormatLiveInventoryShieldRow(VS::Items::InventoryShield* shield,
                                  char* menu_text[], int* row_type,
                                  void* buffer);
void FormatLiveArmorRow(VS::Items::ArmorLoadout* armor, char* menu_text[],
                        int* row_type, void* buffer);
void FormatLiveInventoryArmorRow(VS::Items::InventoryArmor* armor,
                                 char* menu_text[], int* row_type,
                                 void* buffer);
void FormatLiveGemRow(VS::Items::InventoryGem* gem, char* menu_text[],
                      int* row_type, void* buffer);
void FormatLiveMiscItemRow(VS::Items::InventoryMisc* misc, char* menu_text[],
                           int* row_type, void* buffer);
int LoadLiveItemText(int load);
int UnloadLiveItemTextWhenReady();
}  // namespace VS::Menu::Framework
