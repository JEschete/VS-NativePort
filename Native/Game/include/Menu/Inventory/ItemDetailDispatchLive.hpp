#pragma once

namespace VS::Menu::Framework {
struct Context;
}  // namespace VS::Menu::Framework

namespace VS::Menu::Inventory {
void DrawLiveItemCategoryIcons(int animation_step, int highlight_selected);
int UpdateLiveArmorDetails(int item_info);
int UpdateLiveGemDetails(int item_info);
int UpdateLiveItemDetails(int item_info);
// The entries above on a screen's framework context.
void DrawOwnedItemCategoryIcons(Framework::Context& framework,
                                int animation_step, int highlight_selected);
int UpdateOwnedArmorDetails(Framework::Context& framework, int item_info);
int UpdateOwnedGemDetails(Framework::Context& framework, int item_info);
int UpdateOwnedItemDetailDispatch(Framework::Context& framework, int item_info);
// Explicit cold-session/test reset only; ordinary overlay loads retain BSS.
void ResetLiveItemDetailDispatch();
}  // namespace VS::Menu::Inventory
