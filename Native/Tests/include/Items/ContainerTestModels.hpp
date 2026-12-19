#pragma once

#include <expected>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "Items/ContainerIndexing.hpp"
#include "TestSupport/ItemCatalogRoot.hpp"

namespace container_test_models {
namespace items = VS::Items;
using Table = items::InventoryTable;

template <typename T>
T Take(std::expected<T, std::string> result) {
  if (!result) throw std::runtime_error(result.error());
  return std::move(*result);
}

inline void Accept(const std::expected<void, std::string>& result) {
  if (!result) throw std::runtime_error(result.error());
}

inline const items::InventoryModel::Catalog& Catalog() {
  static const auto catalog = VS::test_support::AllItemCatalog();
  return catalog;
}

inline items::InventoryModel Model(
    const items::InventoryPolicy& policy = items::kStoragePolicy,
    items::InventoryState state = {}) {
  return Take(
      items::InventoryModel::FromState(Catalog(), policy, std::move(state)));
}

inline items::ContainerStorage Storage(
    const items::InventoryPolicy& policy = items::kStoragePolicy,
    items::InventoryState state = {}) {
  return items::ContainerStorage(Model(policy, std::move(state)));
}

inline items::ItemHandle Handle(const items::InventoryModel& inventory,
                                Table table, std::uint16_t slot = 0) {
  const auto item = inventory.HandleAt(table, slot);
  if (!item) throw std::runtime_error("missing container test item");
  return *item;
}

inline items::BladeItem Blade(int id = 1) {
  return {.definition = "blade.item-" + std::to_string(id),
          .category = 1,
          .durability = {.dp = 40, .max_dp = 50, .pp = 10, .max_pp = 100},
          .attributes = {.strength = 3, .intelligence = -2, .agility = 1},
          .damage_type = 2,
          .material = "material.bronze"};
}

inline items::GripItem Grip(int id = 96) {
  return {.definition = "grip.item-" + std::to_string(id),
          .category = 1,
          .gem_capacity = 3,
          .attributes = {.strength = 1, .agility = -1}};
}

inline items::ArmorItem Armor() {
  return {.definition = "helm.item-143",
          .category = 2,
          .durability = {.dp = 10, .max_dp = 20},
          .attributes = {.strength = 4, .intelligence = -1},
          .material = "material.iron"};
}

inline items::GemItem Gem(int id = 261) {
  return {.definition = "gem.item-" + std::to_string(id),
          .attributes = {.strength = -2, .intelligence = 5}};
}

inline items::MiscItem Misc(std::uint8_t count = 3, int id = 323) {
  return {.definition = "consumable.item-" + std::to_string(id),
          .count = count};
}

inline items::WeaponDelivery Weapon(
    std::vector<std::optional<items::GemItem>> gems = {}) {
  return {.blade = Blade(), .grip = Grip(), .gems = std::move(gems)};
}

inline items::ShieldDelivery Shield(
    std::vector<std::optional<items::GemItem>> gems = {}) {
  auto base = Armor();
  base.definition = "shield.item-127";
  base.category = 1;
  base.gem_capacity = 3;
  return {.base = std::move(base), .gems = std::move(gems)};
}

inline items::InventoryState SparseWeapon(std::uint16_t weapon = 31,
                                          std::uint16_t part = 63,
                                          std::uint16_t gem = 191) {
  items::InventoryState state;
  state.blades.push_back({part, Blade()});
  state.grips.push_back({part, Grip()});
  state.gems.push_back({gem, Gem()});
  state.weapons.push_back(
      {weapon, {.blade = part, .grip = part, .gems = {gem}}});
  return state;
}
}  // namespace container_test_models
