#pragma once
#include "Items/ItemRecords.hpp"

namespace VS::Menu::Framework {
struct Context;
}  // namespace VS::Menu::Framework

namespace VS::Menu::container {
void BuildLiveWeaponStats(VS::Items::WeaponLoadout* target,
                          const VS::Items::InventoryWeapon* source,
                          VS::Items::ContainerData* container);
void BuildLiveShieldStats(VS::Items::ShieldLoadout* target,
                          const VS::Items::InventoryShield* source,
                          VS::Items::ContainerData* container);
void SetLivePanelVisibility(char visibility);
[[nodiscard]] int PollLiveDetailsPaging(int category, int page);
void BeginLiveDetailsTransition(int selected_row);
void InitializeLiveDetailsLayout(int selected_row, int stat_pages);
[[nodiscard]] int SelectLiveDetailsItem(int category, int page);
void ExitLiveDetailsView(int hide_dp_pp);

// The detail helpers on the screen's framework context.
[[nodiscard]] int PollOwnedDetailsPaging(Framework::Context& framework,
                                         int category, int page);
void BeginOwnedDetailsTransition(Framework::Context& framework,
                                 int selected_row);
void InitializeOwnedDetailsLayout(Framework::Context& framework,
                                  int selected_row, int stat_pages);
[[nodiscard]] int SelectOwnedDetailsItem(Framework::Context& framework,
                                         int category, int page);
void ExitOwnedDetailsView(Framework::Context& framework, bool hide_dp_pp);
}  // namespace VS::Menu::container
