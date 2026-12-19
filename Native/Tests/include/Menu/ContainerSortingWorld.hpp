#pragma once

#include <array>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

#include "Items/ContainerTestModels.hpp"
#include "Menu/Container/ContainerSorting.hpp"
#include "Menu/Framework/Framework.hpp"

namespace VS::Menu::container::sort_test {
enum class Operation : std::uint8_t {
  kCurrent,
  kOrder,
  kCommit,
  kWeapon,
  kShield,
  kMisc,
  kEquipment
};
struct Event {
  Operation operation{};
  std::int32_t stat{};
  std::int32_t value{};
  std::size_t owner{};
};

class World : public SortingWorld {
 public:
  std::array<Items::ContainerStorage, 2> owners{
      container_test_models::Storage(), container_test_models::Storage()};
  std::size_t owner = 0;
  bool use_keys = false;
  std::array<std::int32_t, 1024> keys{};
  std::function<void(World&, Operation)> hook;
  std::vector<Event> events;

  const Items::InventoryModel& CurrentInventory() override {
    Observe(Operation::kCurrent);
    return owners.at(owner).items;
  }
  std::vector<Items::ItemHandle> Order(Items::ItemCategory category) override {
    auto result = owners.at(owner).Order(category);
    Observe(Operation::kOrder);
    return result;
  }
  void SetOrder(Items::ItemCategory category,
                std::span<const Items::ItemHandle> rows) override {
    Observe(Operation::kCommit);
    owners.at(owner).SetOrder(category, rows);
  }
  std::int32_t WeaponValue(std::int32_t stat,
                           const Items::WeaponLoadout& weapon) override {
    if (!weapon.inventory_item) {
      Refuse("sort weapon is missing its native handle");
    }
    const auto key = use_keys ? keys.at(weapon.inventory_item->slot)
                              : weapon.attributes.current_strength;
    return Observe(Operation::kWeapon, stat, key);
  }
  std::int32_t ShieldValue(std::int32_t stat,
                           const Items::ShieldLoadout& shield) override {
    if (!shield.inventory_item) {
      Refuse("sort shield is missing its native handle");
    }
    const auto key = use_keys ? keys.at(shield.inventory_item->slot)
                              : shield.attributes.current_strength;
    return Observe(Operation::kShield, stat, key);
  }
  std::int32_t MiscValue(std::int32_t stat,
                         const Framework::MiscSortStats& item) override {
    return Observe(Operation::kMisc, stat, item.count);
  }
  std::int32_t EquipmentValue(std::int32_t stat,
                              const Items::EquipmentPart& part) override {
    return Observe(Operation::kEquipment, stat, part.strength);
  }
  [[noreturn]] void Refuse(std::string_view reason) override {
    throw std::runtime_error(std::string(reason));
  }
  std::int32_t Observe(Operation operation, std::int32_t stat = 0,
                       std::int32_t value = 0) {
    events.push_back({operation, stat, value, owner});
    if (hook) hook(*this, operation);
    return value;
  }
};
}  // namespace VS::Menu::container::sort_test
