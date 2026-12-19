#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Items/LootRecords.hpp"
#include "Menu/Loot/LootRows.hpp"
#include "Menu/Loot/LootStaging.hpp"
#include "TestSupport/ItemCatalogRoot.hpp"

namespace VS::tests::loot_support {
template <typename T>
T Take(std::expected<T, std::string> value) {
  if (!value) FAIL(value.error());
  return std::move(*value);
}

inline void Ok(const std::expected<void, std::string>& value) {
  if (!value) FAIL(value.error());
}

inline const Items::InventoryModel::Catalog& Catalog() {
  static const auto catalog = test_support::AllItemCatalog();
  return catalog;
}

inline Items::InventoryModel Model(
    Items::InventoryPolicy policy = Items::kCarriedPolicy) {
  return Take(Items::InventoryModel::Create(Catalog(), policy));
}

inline Items::BladeItem Blade(int id = 1) {
  return {.definition = "blade.item-" + std::to_string(id),
          .model = 2,
          .category = 1,
          .durability = {.dp = 40, .max_dp = 50, .pp = 10, .max_pp = 100},
          .attributes = {.strength = 513, .intelligence = -300, .agility = 256},
          .cost = 4,
          .damage_type = 1,
          .material = "material.bronze"};
}

inline Items::GripItem Grip() {
  return {.definition = "grip.item-96",
          .category = 1,
          .gem_capacity = 3,
          .attributes = {.strength = 400, .intelligence = -500}};
}

inline Items::ArmorItem Armor(int id = 143) {
  return {.definition = "helm.item-" + std::to_string(id),
          .model = 1,
          .category = 2,
          .durability = {.dp = 30, .max_dp = 40},
          .attributes = {.strength = 500, .agility = -600},
          .material = "material.iron"};
}

inline Items::GemItem Gem(int id = 261) {
  return {
      .definition = "gem.item-" + std::to_string(id),
      .effects = 1,
      .attributes = {.strength = -301, .intelligence = 700, .agility = 257}};
}

inline Items::MiscItem Misc(std::uint8_t count = 1, int id = 323) {
  const auto ref = Catalog()->FindLegacy(id);
  const auto* definition = ref ? Catalog()->Get(*ref) : nullptr;
  if (definition == nullptr) FAIL("missing fixture item");
  return {.definition = definition->id, .count = count};
}

inline Items::LootedWeapon Weapon() {
  Items::LootedWeapon weapon{.header = {Items::kLootDropped},
                             .blade = Blade(),
                             .grip = Grip(),
                             .gems = {Gem(), std::nullopt, Gem(262)}};
  weapon.name.fill(static_cast<char>(0xE7));
  weapon.name[0] = 'W';
  return weapon;
}

inline Items::LootedShield Shield() {
  auto base = Armor();
  base.definition = "shield.item-127";
  base.category = 1;
  base.gem_capacity = 3;
  return {.header = {Items::kLootDropped},
          .shield = std::move(base),
          .gems = {Gem(), std::nullopt, Gem(262)}};
}

inline Menu::Loot::LootRow Row(Items::ItemCategory category,
                               Items::ItemHandle item, std::uint8_t state = 1) {
  return {.category = static_cast<std::uint8_t>(category),
          .item = item,
          .state = state};
}

class ClaimCheck final : public Menu::Loot::ClaimCheck {
 public:
  explicit ClaimCheck(const Items::InventoryModel& target) : target_(target) {}
  bool Fits(const Menu::Loot::LootRow& row,
            const Items::InventoryModel& staged) override {
    return Menu::Loot::CanClaimStagedItem(target_, row.item, staged)
        .has_value();
  }

 private:
  const Items::InventoryModel& target_;
};

struct Staging {
  explicit Staging(Items::InventoryPolicy policy = Items::kCarriedPolicy)
      : inventory(Model(policy)),
        rows(Menu::Loot::LootRowCapacity(policy)),
        view{inventory, rows, {}, batch} {}
  Staging(const Staging&) = delete;
  Staging& operator=(const Staging&) = delete;
  Staging(Staging&&) = delete;
  Staging& operator=(Staging&&) = delete;

  Items::InventoryModel inventory;
  std::vector<Menu::Loot::LootRow> rows;
  Menu::Loot::StagingBatch batch;
  Menu::Loot::LootStaging view;
};
}  // namespace VS::tests::loot_support
