#pragma once
// Hand-maintained (tools/port/owned.csv).

#include "Items/ItemRecords.hpp"

// Binds the equipment details (EquipmentDetails.hpp) to the session's details
// (EquipmentDetailsLiveState.hpp), the screen's MAINMENU.PRG display state,
// the item tables and texts (ItemRowsLive.hpp), Ashley's equipment, the
// battle actors, the controller, the menu rows and the frame's ordering
// tables, in the shapes the copied menus call. Each entry runs the typed
// function over the session's details and the display state. A reference
// outside the bound table, a missing actor or loadout and a draw outside the
// frame's table are refused and reported.
namespace VS::Menu::Framework {
struct Context;

// MAINMENU.PRG 2D10.c: the stats of the 1-based item of each table.
void ResetLiveEquipmentStats();
void SetLiveWeaponStats(int weapon_index);
void SetLiveBladeStats(int blade_index);
void SetLiveGripStats(int grip_index);
void SetLiveShieldStats(int shield_index);
void SetLiveArmorStats(int armor_index);
void SetLiveGemStats(int gem_index);
void ResetLiveItemDetailCursor();
void UpdateLiveItemDetails();
// UpdateLiveItemDetails on a screen's framework context.
void UpdateOwnedItemDetails(Context& framework);

// MAINMENU.PRG C48.c.
void DrawLiveEquipmentStatPage(int x_offset);
void DrawOwnedEquipmentStatPage(Context& framework, int x_offset);
void SetLiveEnabledStatPages(int enabled);
void UpdateLiveEquipmentStatPages(int command);
void UpdateOwnedEquipmentStatPages(Context& framework, int command);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
void SetLiveRangeAndRisk(int range, int risk, int unused, int shown);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
void SetLivePrimaryStats(int strength, int intelligence, int agility,
                         int known);
void SetLiveActorComparisonStats(int actor);
void UpdateLivePrimaryStatPanel(int animate);
void UpdateOwnedPrimaryStatPanel(Context& framework, int animate);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
void SetLiveDpPp(int current_dp, int max_dp, int current_pp, int max_pp);
void UpdateLiveDpPpBars(int flags);

// MENU4.PRG 120.c: populate the battle equipment's status detail panels.
void PopulateLiveWeaponStats(const VS::Items::WeaponLoadout* weapon);
void PopulateLiveShieldStats(const VS::Items::ShieldLoadout* shield);
void PopulateLiveArmorStats(const VS::Items::ArmorLoadout* armor);
void PopulateLiveAccessoryStats(
    const VS::Items::AccessorySpawnLoadout* accessory);
void PopulateLiveBladeStats(const VS::Items::WeaponLoadout* weapon);
void PopulateLiveGripStats(const VS::Items::EquipmentPart* grip);
void PopulateLiveGemStats(const VS::Items::EquipmentPart* gem);
}  // namespace VS::Menu::Framework
