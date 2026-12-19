#pragma once

#include <string>
#include <vector>

#include "Items/ContainerTransfers.hpp"

namespace VS::Items {
[[nodiscard]] std::vector<ItemHandle>& LiveContainerCategoryOrder(
    ItemCategory category, ContainerStorage* container);
void PreviewLiveTransferredMisc();
void RefreshLiveMiscTransferCount();
[[nodiscard]] std::expected<ItemHandle, std::string> CopyLiveContainerItem(
    InventoryModel& target, ItemHandle item, const InventoryModel& source);
void RebuildLiveContainerCategoryIndices(int category,
                                         ContainerStorage* container);
void SnapshotLiveGadgetBag();
void CommitLiveGadgetBag();
// Reset/shutdown restore ownership without following actors being torn down.
void RestoreLiveGadgetBag(bool rebind_actor = true);
[[nodiscard]] std::optional<ItemHandle> LiveContainerParentWeaponIndex(
    ItemHandle item, InventoryModel* container);
[[nodiscard]] std::optional<ItemHandle> LiveContainerParentShieldIndex(
    ItemHandle item, InventoryModel* container);
}  // namespace VS::Items
