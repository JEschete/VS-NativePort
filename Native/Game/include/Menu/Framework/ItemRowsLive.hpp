#pragma once
#include "Items/InventoryModel.hpp"
#include "Items/ItemRecords.hpp"
// Hand-maintained (tools/port/owned.csv).

// Binds the item rows (ItemRows.hpp) to their texts (ItemRowsLiveState.hpp),
// the inventory or container model the menus show, the battle string
// context, vs_battle_stringBuf, the menu rows and the disc queue, in the shapes
// the menus call. A null item or text array, an unbound model and a stale or
// foreign handle are refused and reported. An explicit model bypasses the
// session binding for local inventory and loot formatting.
namespace VS::Menu::Framework {
struct Context;
struct MenuRow;
struct TextRef;
// Names are borrowed from the current model instance and must be resolved
// again after model mutations. A stale or foreign name handle is refused.
[[nodiscard]] char* ResolveLiveItemRowText(
    TextRef text, void* buffer,
    const Items::InventoryModel* inventory = nullptr);
// MAINMENU.PRG (2D10.c). The description buffer is
// kRowDescriptionBufferBytes long.
MenuRow* CreateLiveWeaponComponentRow(int row, Items::ItemHandle weapon,
                                      int slide);
MenuRow* CreateLiveShieldGemRow(int row, Items::ItemHandle shield, int slide);
// The two above on a screen's framework context.
MenuRow* CreateOwnedWeaponComponentRow(Context& framework, int row,
                                       Items::ItemHandle weapon, int slide);
MenuRow* CreateOwnedShieldGemRow(Context& framework, int row,
                                 Items::ItemHandle shield, int slide);
void FormatLiveWeaponRow(const Items::WeaponLoadout* weapon, char* menu_text[],
                         int* row_type, void* buffer);
void FormatLiveInventoryWeaponRow(
    Items::ItemHandle weapon, char* menu_text[], int* row_type, void* buffer,
    const Items::InventoryModel* inventory = nullptr);
void FormatLiveBladeRow(const Items::BladeItem* blade, char* menu_text[],
                        int* row_type, void* buffer,
                        const Items::InventoryModel* inventory = nullptr);
void FormatLiveGripRow(const Items::GripItem* grip, char* menu_text[],
                       int* row_type, void* buffer,
                       const Items::InventoryModel* inventory = nullptr);
void FormatLiveShieldRow(const Items::ShieldLoadout* shield, char* menu_text[],
                         int* row_type, void* buffer);
void FormatLiveInventoryShieldRow(
    Items::ItemHandle shield, char* menu_text[], int* row_type, void* buffer,
    const Items::InventoryModel* inventory = nullptr);
void FormatLiveArmorRow(const Items::ArmorLoadout* armor, char* menu_text[],
                        int* row_type, void* buffer);
void FormatLiveInventoryArmorRow(
    const Items::ArmorItem* armor, char* menu_text[], int* row_type,
    void* buffer, const Items::InventoryModel* inventory = nullptr);
void FormatLiveGemRow(const Items::GemItem* gem, char* menu_text[],
                      int* row_type, void* buffer,
                      const Items::InventoryModel* inventory = nullptr);
void FormatLiveMiscItemRow(const Items::MiscItem* misc, char* menu_text[],
                           int* row_type, void* buffer,
                           const Items::InventoryModel* inventory = nullptr);
int LoadLiveItemText(int load);
int UnloadLiveItemTextWhenReady();
}  // namespace VS::Menu::Framework
