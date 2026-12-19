#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Items/EquipmentStats.hpp"
#include "Menu/Framework/Framework.hpp"

namespace VS::Menu::Framework::sorting {
// Both inventory and container use two live key scans, not cached sort keys.
template <typename World, typename Token, typename Key>
void StableOrder(World& world, std::span<Token> order, std::size_t count,
                 std::string_view bounds_reason, Key key) {
  const auto index = [&](std::size_t row) -> Token& {
    if (row >= order.size()) {
      world.Refuse(bounds_reason);
    }
    return order[row];
  };
  std::vector<Token> sorted(count);
  std::size_t selected = 0;
  for (;;) {
    std::optional<std::int32_t> highest;
    for (std::size_t row = 0; row < count; ++row) {
      const auto token = index(row);
      if (token != Token{}) {
        const auto value = key(token);
        highest = highest ? std::max(*highest, value) : value;
      }
    }
    if (!highest) break;
    const auto previous = selected;
    for (std::size_t row = 0; row < count; ++row) {
      const auto token = index(row);
      if (token != Token{} && key(token) == *highest) {
        if (selected >= sorted.size()) {
          world.Refuse("sort selected more entries than its captured capacity");
        }
        sorted[selected++] = token;
        index(row) = Token{};
      }
    }
    if (selected == previous) world.Refuse("sort keys changed between scans");
  }
  std::copy(sorted.begin(), sorted.end(), order.begin());
}

[[nodiscard]] inline bool HasEquipmentProjection(std::int32_t category) {
  return category == static_cast<std::int32_t>(Items::ItemCategory::kBlade) ||
         category == static_cast<std::int32_t>(Items::ItemCategory::kGrip) ||
         category == static_cast<std::int32_t>(Items::ItemCategory::kArmor) ||
         category == static_cast<std::int32_t>(Items::ItemCategory::kGem);
}

inline std::expected<void, std::string> ProjectEquipmentStats(
    Items::EquipmentPart& target, Items::ItemHandle item,
    const Items::InventoryModel& inventory) {
  const auto valid = inventory.Check(item);
  if (!valid) return valid;
  const auto& catalog = inventory.Items();
  const auto bind = [&](std::expected<void, std::string> result) {
    if (result) target.inventory_item = item;
    return result;
  };
  switch (item.table) {
    case Items::InventoryTable::kBlade: {
      const auto* part = inventory.Blade(item);
      if (part != nullptr) {
        return bind(Items::ReadInventoryBladeStats(target, *part, catalog));
      }
      break;
    }
    case Items::InventoryTable::kGrip: {
      const auto* part = inventory.Grip(item);
      if (part != nullptr) {
        return bind(Items::ReadInventoryGripStats(target, *part, catalog));
      }
      break;
    }
    case Items::InventoryTable::kArmor: {
      const auto* part = inventory.Armor(item);
      if (part != nullptr) {
        return bind(Items::ReadInventoryArmorStats(target, *part, catalog));
      }
      break;
    }
    case Items::InventoryTable::kGem: {
      const auto* part = inventory.Gem(item);
      if (part != nullptr) {
        return bind(Items::ReadInventoryGemStats(target, *part, catalog));
      }
      break;
    }
    default:
      break;
  }
  return std::unexpected("item has no equipment projection");
}

template <typename World>
std::int32_t ItemValue(World& world, Items::ItemHandle item,
                       std::int32_t stat) {
  const auto& inventory = world.CurrentInventory();
  const auto valid = inventory.Check(item);
  if (!valid) world.Refuse(valid.error());
  if (item.table == Items::InventoryTable::kWeapon) {
    Items::WeaponLoadout weapon;
    const auto loaded =
        Items::LoadInventoryWeaponStats(weapon, item, inventory);
    if (!loaded) world.Refuse(loaded.error());
    return world.WeaponValue(stat, weapon);
  }
  if (item.table == Items::InventoryTable::kShield) {
    Items::ShieldLoadout shield;
    const auto loaded =
        Items::LoadInventoryShieldStats(shield, item, inventory);
    if (!loaded) world.Refuse(loaded.error());
    return world.ShieldValue(stat, shield);
  }
  if (item.table == Items::InventoryTable::kMisc) {
    const auto* misc = inventory.Misc(item);
    if (misc == nullptr) world.Refuse("sort misc instance is missing");
    const auto ref = inventory.Items().Find(misc->definition);
    const auto* definition = ref ? inventory.Items().Get(*ref) : nullptr;
    if (definition == nullptr) world.Refuse("sort misc definition is missing");
    if (!definition->legacy_id) {
      world.Refuse("sort misc definition has no legacy mapping");
    }
    return world.MiscValue(
        stat, {.id = static_cast<std::int32_t>(*definition->legacy_id),
               .count = misc->count});
  }
  Items::EquipmentPart part;
  const auto loaded = ProjectEquipmentStats(part, item, inventory);
  if (!loaded) world.Refuse(loaded.error());
  return world.EquipmentValue(stat, part);
}

template <typename World>
void SortItems(World& world, Items::ItemCategory category, std::int32_t stat) {
  auto order = world.Order(category);
  std::vector<std::optional<Items::ItemHandle>> remaining(order.begin(),
                                                          order.end());
  StableOrder(world, std::span(remaining), remaining.size(),
              "sort row outside native order",
              [&](const std::optional<Items::ItemHandle>& item) {
                if (!item) world.Refuse("sort item is absent");
                return ItemValue(world, *item, stat);
              });
  for (std::size_t row = 0; row < remaining.size(); ++row) {
    const auto& item = remaining[row];
    if (!item) world.Refuse("sort lost a native item");
    order[row] = *item;
  }
  world.SetOrder(category, order);
}
}  // namespace VS::Menu::Framework::sorting
