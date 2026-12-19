#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "Items/ContainerGemCounts.hpp"
#include "Items/ContainerIndexing.hpp"
#include "Items/ContainerTestModels.hpp"
#include "Menu/Container/ContainerCapacity.hpp"

namespace container_capacity_tests {
namespace items = VS::Items;
namespace capacity = VS::Menu::container;
namespace framework = VS::Menu::Framework;

struct DrawEvent {
  bool number{};
  framework::NumberText value{};
  std::string text;
};

struct World final : capacity::StorageCapacityWorld,
                     capacity::CapacityTransferWorld {
  items::ContainerStorage source = container_test_models::Storage();
  items::ContainerStorage destination = container_test_models::Storage();
  items::ContainerStorage staged = container_test_models::Storage();
  items::ContainerStorage bag =
      container_test_models::Storage(items::kCarriedPolicy);
  items::ContainerWorld* active = &source;
  items::ContainerWorld* receiving = &destination;
  items::ContainerWorld* staging = &staged;
  items::ContainerWorld* summary_bag = &bag;
  items::ContainerWorld* summary_container = &destination;
  std::vector<items::ItemHandle> pending;
  items::ContainerCapacities limits = items::kContainerCapacities;
  items::ContainerCapacities bag_limits{};
  std::vector<DrawEvent> draws;
  std::vector<items::ItemCategory> checked_limits;
  std::function<void()> number_callback;
  std::function<void()> active_callback;
  std::function<void()> staging_callback;
  std::function<void()> receiving_callback;
  std::function<void()> limit_callback;
  unsigned active_queries{};
  unsigned staging_queries{};
  unsigned receiving_queries{};

  World() { std::ranges::copy(items::kCategoryCapacities, bag_limits.begin()); }
  void DrawNumber(const framework::NumberText& number) override {
    draws.push_back({.number = true, .value = number, .text = {}});
    if (number_callback) number_callback();
  }
  void DrawLabel(std::string_view text, std::uint32_t position,
                 std::uint32_t color) override {
    draws.push_back({.number = false,
                     .value = {.position = position, .color = color},
                     .text = std::string(text)});
  }
  std::int32_t Occupied(capacity::StorageArea area,
                        items::ItemCategory category) override {
    return items::CountContainerItems(category,
                                      area == capacity::StorageArea::kGadgetBag
                                          ? *summary_bag
                                          : *summary_container);
  }
  std::uint16_t Limit(capacity::StorageArea area,
                      items::ItemCategory category) override {
    const auto index = static_cast<std::size_t>(category);
    return area == capacity::StorageArea::kGadgetBag ? bag_limits.at(index)
                                                     : limits.at(index);
  }
  items::ContainerWorld& Active() override {
    ++active_queries;
    if (active_callback) active_callback();
    return *active;
  }
  items::ContainerWorld& Receiving() override {
    ++receiving_queries;
    if (receiving_callback) receiving_callback();
    return *receiving;
  }
  items::ContainerWorld& Staging() override {
    ++staging_queries;
    if (staging_callback) staging_callback();
    return *staging;
  }
  std::vector<items::ItemHandle>& PendingTransfers() override {
    return pending;
  }
  std::uint16_t ReceivingLimit(items::ItemCategory category) override {
    checked_limits.push_back(category);
    if (limit_callback) limit_callback();
    return limits.at(static_cast<std::size_t>(category));
  }
  [[noreturn]] void Refuse(std::string_view reason) override {
    throw std::out_of_range(std::string(reason));
  }
};

inline void Fill(items::InventoryModel& inventory, items::ItemCategory category,
                 std::size_t count) {
  namespace sample = container_test_models;
  while (items::ContainerItems(category, inventory).size() < count) {
    switch (category) {
      case items::ItemCategory::kWeapon:
        sample::Take(inventory.Deliver(sample::Weapon()));
        break;
      case items::ItemCategory::kBlade:
        sample::Take(inventory.Add(sample::Blade()));
        break;
      case items::ItemCategory::kGrip:
        sample::Take(inventory.Add(sample::Grip()));
        break;
      case items::ItemCategory::kShield:
        sample::Take(inventory.Deliver(sample::Shield()));
        break;
      case items::ItemCategory::kArmor:
        sample::Take(inventory.Add(sample::Armor()));
        break;
      case items::ItemCategory::kGem:
        sample::Take(inventory.Add(sample::Gem()));
        break;
      case items::ItemCategory::kMisc:
        sample::Take(inventory.Add(sample::Misc(100)));
        break;
      case items::ItemCategory::kManage:
        throw std::invalid_argument("manage has no native test items");
    }
  }
}

inline void Fill(items::ContainerStorage& storage, items::ItemCategory category,
                 std::size_t count) {
  Fill(storage.items, category, count);
}

inline items::ItemHandle ArmedWeapon(items::ContainerStorage& storage) {
  namespace sample = container_test_models;
  auto state = sample::SparseWeapon();
  state.gems.insert(state.gems.begin(), {0, sample::Gem(262)});
  state.weapons.front().item.gems = {191, std::nullopt, 0};
  storage = sample::Storage(items::kStoragePolicy, state);
  return sample::Handle(storage.items, items::InventoryTable::kWeapon, 31);
}
}  // namespace container_capacity_tests
