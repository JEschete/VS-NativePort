#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "Items/ItemRecords.hpp"

namespace VS::Items {
class InventoryModel;
}

namespace VS::Menu::Framework {
struct MiscSortStats;
class SortingKeys {
 public:
  SortingKeys() = default;
  SortingKeys(const SortingKeys&) = delete;
  SortingKeys& operator=(const SortingKeys&) = delete;
  SortingKeys(SortingKeys&&) = delete;
  SortingKeys& operator=(SortingKeys&&) = delete;
  virtual ~SortingKeys() = default;

  [[nodiscard]] virtual std::int32_t WeaponValue(
      std::int32_t stat, const Items::WeaponLoadout& weapon) = 0;
  [[nodiscard]] virtual std::int32_t ShieldValue(
      std::int32_t stat, const Items::ShieldLoadout& shield) = 0;
  [[nodiscard]] virtual std::int32_t MiscValue(std::int32_t stat,
                                               const MiscSortStats& item) = 0;
  [[nodiscard]] virtual std::int32_t EquipmentValue(
      std::int32_t stat, const Items::EquipmentPart& part) = 0;
  [[noreturn]] virtual void Refuse(std::string_view reason) = 0;
};

class ItemSortingWorld : public SortingKeys {
 public:
  ItemSortingWorld() = default;
  ItemSortingWorld(const ItemSortingWorld&) = delete;
  ItemSortingWorld& operator=(const ItemSortingWorld&) = delete;
  ItemSortingWorld(ItemSortingWorld&&) = delete;
  ItemSortingWorld& operator=(ItemSortingWorld&&) = delete;
  ~ItemSortingWorld() override = default;

  [[nodiscard]] virtual const Items::InventoryModel& CurrentInventory() = 0;
  [[nodiscard]] virtual std::vector<Items::ItemHandle> Order(
      Items::ItemCategory category) = 0;
  virtual void SetOrder(Items::ItemCategory category,
                        std::span<const Items::ItemHandle> order) = 0;
};
}  // namespace VS::Menu::Framework
