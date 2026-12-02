#pragma once

namespace VS::Menu::Framework {
struct Context;
}  // namespace VS::Menu::Framework

namespace VS::Menu::Inventory {
int UpdateLiveWeaponDetails(int item_info);
int UpdateLiveBladeDetails(int item_info);
int UpdateLiveGripDetails(int item_info);
int UpdateLiveShieldDetails(int item_info);
// The controllers above on a screen's framework context.
int UpdateOwnedWeaponDetails(Framework::Context& framework, int item_info);
int UpdateOwnedBladeDetails(Framework::Context& framework, int item_info);
int UpdateOwnedGripDetails(Framework::Context& framework, int item_info);
int UpdateOwnedShieldDetails(Framework::Context& framework, int item_info);
// Explicit cold-session/test reset, not an ordinary overlay-reload hook.
void ResetLiveEquipmentDetailControllers();
}  // namespace VS::Menu::Inventory
