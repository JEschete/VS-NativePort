#pragma once

namespace VS::Menu::Framework {
struct Context;
}  // namespace VS::Menu::Framework

// Entry signatures of the MENU3.PRG and MENUB.PRG header instantiations.
namespace VS::Menu::Inventory {
struct DetailRowId;

void SetLivePanelVisibility(char visibility);
[[nodiscard]] int PollLiveDetailsPaging(int category, int page);
void BeginLiveDetailsTransition(int selected_row);
void InitializeLiveDetailsLayout(int selected_row, int stat_pages);
[[nodiscard]] int SelectLiveDetailsItem(int category, int page);
void ExitLiveDetailsView(int clear_dp_pp);
// The entries above on a screen's framework context.
[[nodiscard]] int PollOwnedDetailsPaging(Framework::Context& framework,
                                         int category, int page);
void BeginOwnedDetailsTransition(Framework::Context& framework,
                                 int selected_row);
void InitializeOwnedDetailsLayout(Framework::Context& framework,
                                  int selected_row, int stat_pages);
[[nodiscard]] int SelectOwnedDetailsItem(Framework::Context& framework,
                                         int category, int page);
void ExitOwnedDetailsView(Framework::Context& framework, int clear_dp_pp);
// Abort unless the session's presentation workspace lends the menu rows, and
// the detail row is one of them.
void RequireLiveDetailRows();
void RequireLiveDetailRow(DetailRowId row);
}  // namespace VS::Menu::Inventory
