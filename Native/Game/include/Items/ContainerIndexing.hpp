#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "Items/InventoryModel.hpp"

namespace VS::Items {
using ContainerCapacities = std::array<std::uint16_t, kItemCategoryCount>;
inline constexpr ContainerCapacities kContainerCapacities{
    kStoragePolicy
        .capacities[static_cast<std::size_t>(InventoryTable::kWeapon)],
    kStoragePolicy.capacities[static_cast<std::size_t>(InventoryTable::kBlade)],
    kStoragePolicy.capacities[static_cast<std::size_t>(InventoryTable::kGrip)],
    kStoragePolicy
        .capacities[static_cast<std::size_t>(InventoryTable::kShield)],
    kStoragePolicy.capacities[static_cast<std::size_t>(InventoryTable::kArmor)],
    kStoragePolicy.capacities[static_cast<std::size_t>(InventoryTable::kGem)],
    kStoragePolicy.capacities[static_cast<std::size_t>(InventoryTable::kMisc)],
    2,
};

[[nodiscard]] ItemCategory ContainerCategory(ItemHandle item);
[[nodiscard]] std::uint16_t ContainerCapacity(ItemCategory category,
                                              const InventoryModel& inventory);
[[nodiscard]] std::vector<ItemHandle> ContainerItems(
    ItemCategory category, const InventoryModel& inventory);

class ContainerWorld {
 public:
  virtual ~ContainerWorld() = default;
  [[nodiscard]] virtual InventoryModel& Inventory() = 0;
  [[noreturn]] virtual void Refuse(std::string_view reason) = 0;
  [[nodiscard]] std::uint16_t Capacity(ItemCategory category) {
    return ContainerCapacity(category, Inventory());
  }
};

// Storage has no persistent list order. Each screen keeps its own handles;
// copying the model creates a new owner and rebinds only that screen's rows.
class ContainerStorage final : public ContainerWorld {
 public:
  explicit ContainerStorage(InventoryModel inventory);
  ContainerStorage(const ContainerStorage& other);
  ContainerStorage& operator=(const ContainerStorage& other);
  ContainerStorage(ContainerStorage&&) noexcept = default;
  ContainerStorage& operator=(ContainerStorage&&) noexcept = default;
  ~ContainerStorage() override = default;

  InventoryModel items;
  std::array<std::vector<ItemHandle>, kInventoryTableCount> order;

  [[nodiscard]] InventoryModel& Inventory() override { return items; }
  [[nodiscard]] std::vector<ItemHandle>& Order(ItemCategory category);
  [[nodiscard]] const std::vector<ItemHandle>& Order(
      ItemCategory category) const;
  void SetOrder(ItemCategory category, std::span<const ItemHandle> rows);
  void RebuildOrder(ItemCategory category);
  void RebuildOrders();
  [[noreturn]] void Refuse(std::string_view reason) override;
};

[[nodiscard]] std::vector<ItemHandle>& ContainerCategoryIndices(
    ItemCategory category, ContainerStorage& storage);
[[nodiscard]] std::int32_t FindContainerItemRow(
    ItemHandle item, std::span<const ItemHandle> order, ContainerWorld& world);
void AppendContainerItemIndex(ItemHandle item, std::vector<ItemHandle>& order,
                              ContainerWorld& world);
void ClearContainerItem(ItemHandle item, ContainerWorld& world);
[[nodiscard]] std::optional<ItemHandle> ContainerItemId(ItemCategory category,
                                                        std::size_t slot,
                                                        ContainerWorld& world);
[[nodiscard]] std::int32_t CountContainerItems(ItemCategory category,
                                               ContainerWorld& world);
[[nodiscard]] std::int32_t FindEmptyContainerSlot(ItemCategory category,
                                                  ContainerWorld& world);
}  // namespace VS::Items
