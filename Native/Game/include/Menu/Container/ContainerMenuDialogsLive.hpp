#pragma once

#include "Menu/Container/ContainerMenuDialogs.hpp"

namespace VS::Menu::Framework {
struct Context;
}  // namespace VS::Menu::Framework

namespace VS::Menu::container {
int UpdateLiveSortMenu(int category_selection);
int UpdateLiveDiscardMenu(std::optional<DiscardEntry> selection = std::nullopt);
void RestoreLiveItemRows(int category);
int UpdateLiveTransferConfirmation(int initialize);
// The dialogs on a screen's framework context.
int UpdateOwnedSortMenu(Framework::Context& framework, int category_selection);
int UpdateOwnedDiscardMenu(
    Framework::Context& framework,
    std::optional<DiscardEntry> selection = std::nullopt);
void RestoreOwnedItemRows(Framework::Context& framework, int category);
int UpdateOwnedTransferConfirmation(Framework::Context& framework,
                                    int initialize);

// Cold session/test initialization; never an ordinary overlay-reset hook.
void ResetLiveContainerDialogSession();
}  // namespace VS::Menu::container
