#pragma once

#include <expected>
#include <span>
#include <string>
#include <vector>

#include "Items/ContainerIndexing.hpp"

namespace VS::Items {
[[nodiscard]] std::expected<void, std::string> CanTransferContainerItem(
    const InventoryModel& target, ItemHandle item,
    const InventoryModel& source);
[[nodiscard]] std::expected<ItemHandle, std::string> CopyContainerItem(
    InventoryModel& target, ItemHandle item, const InventoryModel& source);
[[nodiscard]] std::expected<ItemHandle, std::string> TransferContainerItem(
    InventoryModel& target, ItemHandle item, InventoryModel& source);
[[nodiscard]] std::expected<InventoryModel, std::string>
PreviewContainerTransfers(const InventoryModel& target,
                          const InventoryModel& source,
                          std::span<const ItemHandle> pending);
[[nodiscard]] std::expected<void, std::string> CommitContainerTransfers(
    InventoryModel& target, InventoryModel& source,
    std::span<const ItemHandle> pending);
void RebuildPendingContainerItems(const InventoryModel& inventory,
                                  std::vector<ItemHandle>& pending);
void PreviewTransferredMisc(ContainerWorld& preview, ContainerWorld& other,
                            ContainerWorld& staged,
                            std::span<const ItemHandle> pending);
[[nodiscard]] std::uint16_t RefreshMiscTransferCount(
    ContainerWorld& preview, ContainerWorld& other, ContainerWorld& staged,
    std::span<const ItemHandle> pending);
void RebuildContainerCategoryIndices(ItemCategory category,
                                     ContainerStorage& storage);

class GadgetBagWorld {
 public:
  virtual ~GadgetBagWorld() = default;
  [[nodiscard]] virtual ContainerStorage& Bag() = 0;
  [[nodiscard]] virtual InventoryModel& Carried() = 0;
  virtual void ReplaceCarried(InventoryModel inventory) = 0;
};

void SnapshotGadgetBag(GadgetBagWorld& world);
void CommitGadgetBag(GadgetBagWorld& world);
[[nodiscard]] std::optional<ItemHandle> ContainerParentWeaponIndex(
    ItemHandle item, ContainerWorld& world);
[[nodiscard]] std::optional<ItemHandle> ContainerParentShieldIndex(
    ItemHandle item, ContainerWorld& world);
}  // namespace VS::Items
