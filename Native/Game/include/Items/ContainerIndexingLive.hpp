#pragma once

#include <vector>

#include "Items/ContainerIndexing.hpp"

namespace VS::Items {
class LiveContainerWorld final : public ContainerWorld {
 public:
  explicit LiveContainerWorld(InventoryModel* owner = nullptr);
  [[nodiscard]] InventoryModel& Inventory() override;
  [[noreturn]] void Refuse(std::string_view reason) override;

 private:
  InventoryModel* const owner_;
};

[[nodiscard]] std::vector<ItemHandle>& LiveContainerCategoryIndices(
    int category, ContainerStorage* container);
[[nodiscard]] int FindLiveContainerItemRow(ItemHandle item,
                                           ContainerStorage* container);
void AppendLiveContainerItemIndex(ItemHandle item, ContainerStorage* container);
void ClearLiveContainerItem(ItemHandle item, InventoryModel* container);
[[nodiscard]] std::optional<ItemHandle> LiveContainerItemId(
    int category, std::size_t slot, InventoryModel* container);
[[nodiscard]] int CountLiveContainerItems(int category,
                                          InventoryModel* container);
[[nodiscard]] int FindLiveEmptyContainerSlot(int category,
                                             InventoryModel* container);
}  // namespace VS::Items
