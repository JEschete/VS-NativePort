#include "Items/ContainerIndexing.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "Items/Inventory.hpp"

namespace VS::Items {
namespace {
InventoryTable Table(ItemCategory category) {
  const auto table = Inventory::TableForCategory(category);
  if (!table) throw std::out_of_range("category has no container items");
  return *table;
}

void RequireItem(ItemHandle item, ContainerWorld& world) {
  const auto checked = world.Inventory().Check(item);
  if (!checked) world.Refuse(checked.error());
}

void RebindOrder(ContainerStorage& target, const ContainerStorage& source) {
  for (std::size_t category = 0; category < kInventoryTableCount; ++category) {
    auto& rows = target.order[category];
    rows.clear();
    for (const auto item : source.order[category]) {
      if (!source.items.Check(item)) continue;
      const auto rebound = target.items.HandleAt(item.table, item.slot);
      if (rebound) rows.push_back(*rebound);
    }
  }
  target.RebuildOrders();
}
}  // namespace

ItemCategory ContainerCategory(ItemHandle item) {
  switch (item.table) {
    case InventoryTable::kWeapon:
      return ItemCategory::kWeapon;
    case InventoryTable::kShield:
      return ItemCategory::kShield;
    case InventoryTable::kBlade:
      return ItemCategory::kBlade;
    case InventoryTable::kGrip:
      return ItemCategory::kGrip;
    case InventoryTable::kArmor:
      return ItemCategory::kArmor;
    case InventoryTable::kGem:
      return ItemCategory::kGem;
    case InventoryTable::kMisc:
      return ItemCategory::kMisc;
  }
  throw std::out_of_range("item table outside container categories");
}

std::uint16_t ContainerCapacity(ItemCategory category,
                                const InventoryModel& inventory) {
  if (category == ItemCategory::kManage) return 2;
  return inventory.Policy().Capacity(Table(category));
}

std::vector<ItemHandle> ContainerItems(ItemCategory category,
                                       const InventoryModel& inventory) {
  const auto table = Table(category);
  std::vector<ItemHandle> rows;
  const auto append = [&](const auto& items) {
    rows.reserve(items.size());
    for (const auto& item : items) {
      const auto handle = inventory.HandleAt(table, item.slot);
      if (handle) rows.push_back(*handle);
    }
  };
  const auto& state = inventory.State();
  switch (table) {
    case InventoryTable::kWeapon:
      append(state.weapons);
      break;
    case InventoryTable::kShield:
      append(state.shields);
      break;
    case InventoryTable::kBlade:
      append(state.blades);
      break;
    case InventoryTable::kGrip:
      append(state.grips);
      break;
    case InventoryTable::kArmor:
      append(state.armor);
      break;
    case InventoryTable::kGem:
      append(state.gems);
      break;
    case InventoryTable::kMisc:
      append(state.misc);
      break;
  }
  return rows;
}

ContainerStorage::ContainerStorage(InventoryModel inventory)
    : items(std::move(inventory)) {
  if (items.Policy().carried) {
    for (std::size_t value = 0; value < kInventoryTableCount; ++value) {
      const auto table = static_cast<InventoryTable>(value);
      const auto category = ContainerCategory({.table = table});
      for (const auto slot : items.State().order.Rows(table)) {
        const auto item = items.HandleAt(table, slot);
        if (item) Order(category).push_back(*item);
      }
    }
  }
  RebuildOrders();
}

ContainerStorage::ContainerStorage(const ContainerStorage& other)
    : items(other.items) {
  RebindOrder(*this, other);
}

ContainerStorage& ContainerStorage::operator=(const ContainerStorage& other) {
  if (this != &other) {
    ContainerStorage copy(other);
    *this = std::move(copy);
  }
  return *this;
}

std::vector<ItemHandle>& ContainerStorage::Order(ItemCategory category) {
  return order[static_cast<std::size_t>(Table(category))];
}

const std::vector<ItemHandle>& ContainerStorage::Order(
    ItemCategory category) const {
  return order[static_cast<std::size_t>(Table(category))];
}

void ContainerStorage::SetOrder(ItemCategory category,
                                std::span<const ItemHandle> rows) {
  const auto table = Table(category);
  if (rows.size() > items.Policy().Capacity(table)) {
    Refuse("container display order exceeds its inventory policy");
  }
  std::vector<ItemHandle> checked;
  checked.reserve(rows.size());
  for (const auto item : rows) {
    RequireItem(item, *this);
    if (item.table != table ||
        std::ranges::find(checked, item) != checked.end()) {
      Refuse("container display order contains a wrong table or duplicate");
    }
    checked.push_back(item);
  }
  Order(category) = std::move(checked);
}

void ContainerStorage::RebuildOrder(ItemCategory category) {
  auto& rows = Order(category);
  const auto table = Table(category);
  std::vector<ItemHandle> rebuilt;
  for (const auto item : rows) {
    if (item.table == table && items.Check(item) &&
        std::ranges::find(rebuilt, item) == rebuilt.end()) {
      rebuilt.push_back(item);
    }
  }
  for (const auto item : ContainerItems(category, items)) {
    if (std::ranges::find(rebuilt, item) == rebuilt.end()) {
      rebuilt.push_back(item);
    }
  }
  rows = std::move(rebuilt);
}

void ContainerStorage::RebuildOrders() {
  for (std::size_t value = 0; value < kInventoryTableCount; ++value) {
    RebuildOrder(
        ContainerCategory({.table = static_cast<InventoryTable>(value)}));
  }
}

[[noreturn]] void ContainerStorage::Refuse(std::string_view reason) {
  throw std::out_of_range(std::string(reason));
}

// decomp: getContainerIndicesOffset (src/MENU/MENUD.PRG/234.c:89; was
// _getContainerIndicesOffset)
std::vector<ItemHandle>& ContainerCategoryIndices(ItemCategory category,
                                                  ContainerStorage& storage) {
  return storage.Order(category);
}

// decomp: getContainerItemIndex (src/MENU/MENUD.PRG/234.c:101; was
// _getContainerItemIndex)
std::int32_t FindContainerItemRow(ItemHandle item,
                                  std::span<const ItemHandle> order,
                                  ContainerWorld& world) {
  RequireItem(item, world);
  const auto found = std::ranges::find(order, item);
  return found == order.end()
             ? 0
             : static_cast<std::int32_t>(found - order.begin()) + 1;
}

// decomp: setContainerItemIndex (src/MENU/MENUD.PRG/234.c:113; was
// _setContainerItemIndex)
void AppendContainerItemIndex(ItemHandle item, std::vector<ItemHandle>& order,
                              ContainerWorld& world) {
  RequireItem(item, world);
  if (std::ranges::find(order, item) != order.end()) return;
  if (order.size() >= world.Capacity(ContainerCategory(item))) {
    world.Refuse("container display order is full");
  }
  order.push_back(item);
}

// decomp: initContainerObject (src/MENU/MENUD.PRG/234.c:125; was
// _initContainerObject)
void ClearContainerItem(ItemHandle item, ContainerWorld& world) {
  const auto& inventory = world.Inventory();
  const auto* weapon = inventory.Weapon(item);
  const auto* shield = inventory.Shield(item);
  const auto* armor = inventory.Armor(item);
  if ((weapon && weapon->equipped) || (shield && shield->equipped) ||
      (armor && armor->worn_limb != kNotWorn)) {
    world.Refuse("equipped container item cannot be discarded");
  }
  const auto removed = world.Inventory().Remove(item);
  if (!removed) world.Refuse(removed.error());
}

// decomp: getContainerItemId (src/MENU/MENUD.PRG/234.c:194; was
// _getContainerItemId)
std::optional<ItemHandle> ContainerItemId(ItemCategory category,
                                          std::size_t slot,
                                          ContainerWorld& world) {
  if (slot >= world.Capacity(category)) {
    world.Refuse("item slot outside container inventory policy");
  }
  return world.Inventory().HandleAt(Table(category), slot);
}

// decomp: countContainerItems (src/MENU/MENUD.PRG/234.c:224; was
// _countContainerItems)
std::int32_t CountContainerItems(ItemCategory category, ContainerWorld& world) {
  if (category == ItemCategory::kManage) return 0;
  return Inventory::CountItems(category, world.Inventory());
}

// decomp: getEmptyContainerSlot (src/MENU/MENUD.PRG/234.c:237; was
// _getEmptyContainerSlot)
std::int32_t FindEmptyContainerSlot(ItemCategory category,
                                    ContainerWorld& world) {
  return static_cast<std::int32_t>(
      Inventory::FirstEmptySlot(category, world.Inventory()));
}
}  // namespace VS::Items
