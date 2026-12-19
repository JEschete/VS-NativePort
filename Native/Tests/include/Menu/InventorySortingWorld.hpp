#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <utility>
#include <vector>

#include "Items/Inventory.hpp"
#include "Menu/Inventory/InventorySorting.hpp"
#include "Menu/SortingKeysFixture.hpp"
#include "TestSupport/Inventory.hpp"

namespace VS::Menu::Inventory::sorting_test {
enum class Operation : std::uint8_t {
  kInventory,
  kOrder,
  kSetOrder,
  kWeapon,
  kShield,
  kMisc,
  kEquipment
};
struct Event {
  Operation operation{};
  std::int32_t stat{};
  std::int32_t value{};
  Items::InventoryOrder order;
};

class World : public VS::Menu::sorting_test::KeyedWorld<SortingWorld, World,
                                                        Operation> {
 public:
  explicit World(Items::InventoryModel source = test_support::EmptyInventory())
      : inventory(std::move(source)) {}

  Items::InventoryModel inventory;
  std::size_t reads = 0;
  std::function<void(World&, Operation)> hook;
  std::vector<Event> events;

  const Items::InventoryModel& CurrentInventory() override {
    ++reads;
    Observe(Operation::kInventory);
    return inventory;
  }
  std::vector<Items::ItemHandle> Order(Items::ItemCategory category) override {
    const auto table = Items::Inventory::TableForCategory(category);
    if (!table) Refuse("sort category has no inventory");
    std::vector<Items::ItemHandle> rows;
    for (const auto slot : inventory.State().order.Rows(*table)) {
      const auto item = inventory.HandleAt(*table, slot);
      if (!item) Refuse("sort order references a missing instance");
      rows.push_back(*item);
    }
    Observe(Operation::kOrder);
    return rows;
  }
  void SetOrder(Items::ItemCategory category,
                std::span<const Items::ItemHandle> rows) override {
    const auto table = Items::Inventory::TableForCategory(category);
    if (!table) Refuse("sort category has no inventory");
    Observe(Operation::kSetOrder);
    const auto stored = inventory.SetOrder(*table, rows);
    if (!stored) Refuse(stored.error());
  }
  std::int32_t Observe(Operation operation, std::int32_t stat = 0,
                       std::int32_t value = 0) {
    events.push_back({operation, stat, value, inventory.State().order});
    if (hook) hook(*this, operation);
    return value;
  }
};
}  // namespace VS::Menu::Inventory::sorting_test
