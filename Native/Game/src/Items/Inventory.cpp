// Hand-maintained (tools/port/owned.csv).
#include "Items/Inventory.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace VS::Items {
namespace {
const Content::ItemDefinition* Definition(const InventoryModel& inventory,
                                          std::int32_t id) {
  const auto reference =
      inventory.Items().FindLegacy(static_cast<std::uint32_t>(id));
  return reference ? inventory.Items().Get(*reference) : nullptr;
}
}  // namespace

// decomp: BATTLE.PRG itemIdIsInInventory
// (src/BATTLE/BATTLE.PRG/146C.c:9636; was vs_battle_itemIdIsInInventory)
std::int32_t InventoryItemCount(std::int32_t id,
                                const InventoryModel& inventory) {
  if (id == 0) return 1;
  const auto* definition = Definition(inventory, id);
  if (definition == nullptr) return 0;
  const auto& state = inventory.State();
  const auto has = [&](const auto& entries) {
    return std::ranges::any_of(entries, [&](const auto& entry) {
      return entry.item.definition == definition->id;
    });
  };
  switch (definition->kind) {
    case Content::ItemKind::kBlade:
      return has(state.blades) ? 1 : 0;
    case Content::ItemKind::kGrip:
      return has(state.grips) ? 1 : 0;
    case Content::ItemKind::kShield:
      return 0;
    case Content::ItemKind::kHelm:
    case Content::ItemKind::kBreastArmor:
    case Content::ItemKind::kLeggings:
    case Content::ItemKind::kGlove:
    case Content::ItemKind::kAccessory:
      return has(state.armor) ? 1 : 0;
    case Content::ItemKind::kGem:
      return has(state.gems) ? 1 : 0;
    case Content::ItemKind::kConsumable:
    case Content::ItemKind::kGrimoire:
    case Content::ItemKind::kKey:
    case Content::ItemKind::kSigil:
      for (const auto& entry : state.misc) {
        if (entry.item.definition == definition->id) return entry.item.count;
      }
      return 0;
  }
  throw std::invalid_argument("invalid inventory definition kind");
}

// decomp: BATTLE.PRG decreaseMiscCount
// (src/BATTLE/BATTLE.PRG/5BF94.c:4020; was vs_battle_decreaseMiscCount)
std::expected<bool, std::string> ConsumeMiscItem(std::int32_t id,
                                                 std::uint16_t& invoked_slot,
                                                 InventoryModel& inventory) {
  if (id == 0) return true;
  if (id < kFirstInvokedMiscId) invoked_slot = 0;
  if (invoked_slot >= inventory.Policy().Capacity(InventoryTable::kMisc)) {
    return std::unexpected("invoked misc slot is outside the inventory");
  }
  const auto* definition = Definition(inventory, id);
  if (definition == nullptr) return false;
  const auto& stacks = inventory.State().misc;
  auto found = std::ranges::find_if(stacks, [&](const auto& entry) {
    return entry.slot >= invoked_slot &&
           entry.item.definition == definition->id;
  });
  if (found == stacks.end()) {
    found = std::ranges::find_if(stacks, [&](const auto& entry) {
      return entry.slot < invoked_slot &&
             entry.item.definition == definition->id;
    });
  }
  if (found == stacks.end()) return false;
  const auto handle = inventory.HandleAt(InventoryTable::kMisc, found->slot);
  if (!handle) return std::unexpected("selected misc instance is missing");
  const auto consumed = inventory.Consume(*handle);
  if (!consumed) return std::unexpected(consumed.error());
  return true;
}
}  // namespace VS::Items

namespace VS::Items::Inventory {
std::optional<InventoryTable> TableForCategory(ItemCategory category) {
  switch (category) {
    case ItemCategory::kWeapon:
      return InventoryTable::kWeapon;
    case ItemCategory::kBlade:
      return InventoryTable::kBlade;
    case ItemCategory::kGrip:
      return InventoryTable::kGrip;
    case ItemCategory::kShield:
      return InventoryTable::kShield;
    case ItemCategory::kArmor:
      return InventoryTable::kArmor;
    case ItemCategory::kGem:
      return InventoryTable::kGem;
    case ItemCategory::kMisc:
      return InventoryTable::kMisc;
    case ItemCategory::kManage:
      return std::nullopt;
  }
  throw std::invalid_argument("invalid inventory category");
}

// decomp: MAINMENU.PRG vs_mainMenu_unequipWeapon
// (src/MENU/MAINMENU.PRG/2D10.c:1010)
std::expected<void, std::string> UnequipWeapon(AshleyWeaponState& ashley,
                                               InventoryModel& inventory,
                                               EquipStatusHost& host) {
  return EquipAshleyWeapon(ashley, std::nullopt, inventory, host);
}

// decomp: MAINMENU.PRG vs_mainMenu_unequipShield
// (src/MENU/MAINMENU.PRG/2D10.c:1021)
std::expected<void, std::string> UnequipShield(ShieldLoadout& shield,
                                               InventoryModel& inventory,
                                               EquipStatusHost& host) {
  return EquipAshleyShield(shield, std::nullopt, inventory, host);
}

// decomp: MAINMENU.PRG vs_mainMenu_initItem (src/MENU/MAINMENU.PRG/2D10.c:1032)
std::expected<void, std::string> ClearItemSlot(ItemHandle item,
                                               InventoryModel& inventory) {
  return inventory.Remove(item);
}

// decomp: MAINMENU.PRG getItemId (src/MENU/MAINMENU.PRG/2D10.c:1183; was
// _getItemId)
std::optional<ItemHandle> ItemOccupancyId(ItemCategory category,
                                          std::size_t slot,
                                          const InventoryModel& inventory) {
  const auto table = TableForCategory(category);
  if (!table) return std::nullopt;
  if (slot >= inventory.Policy().Capacity(*table)) {
    throw std::out_of_range("inventory slot is outside its policy");
  }
  return inventory.HandleAt(*table, static_cast<std::uint16_t>(slot));
}

std::expected<ItemHandle, std::string> ReferenceItem(
    const InventoryModel& inventory, ItemCategory category,
    std::uint32_t one_based) {
  const auto table = TableForCategory(category);
  if (!table || one_based == 0) {
    return std::unexpected("item reference has no inventory slot");
  }
  const auto item = inventory.HandleAt(*table, one_based - 1U);
  if (!item) return std::unexpected("item reference names a missing instance");
  return *item;
}

std::vector<std::uint16_t> DisplayOrder(const InventoryModel& inventory,
                                        ItemCategory category) {
  const auto table = TableForCategory(category);
  if (!table) return {};
  std::vector<std::uint16_t> rows(inventory.Policy().Capacity(*table));
  const auto& order = inventory.State().order.Rows(*table);
  for (std::size_t row = 0; row < order.size(); ++row) {
    rows[row] = static_cast<std::uint16_t>(order[row] + 1U);
  }
  return rows;
}

std::expected<void, std::string> SetDisplayOrder(
    InventoryModel& inventory, ItemCategory category,
    std::span<const std::uint16_t> order) {
  const auto table = TableForCategory(category);
  if (!table) return std::unexpected("manage has no inventory order");
  std::vector<ItemHandle> rows;
  bool ended = false;
  for (const auto entry : order) {
    if (entry == 0) {
      ended = true;
      continue;
    }
    if (ended) return std::unexpected("inventory row follows an empty row");
    const auto item =
        inventory.HandleAt(*table, static_cast<std::uint16_t>(entry - 1U));
    if (!item) {
      return std::unexpected("inventory row references a missing item");
    }
    rows.push_back(*item);
  }
  return inventory.SetOrder(*table, rows);
}

// decomp: MAINMENU.PRG vs_mainMenu_findItem (src/MENU/MAINMENU.PRG/2D10.c:1224)
std::int32_t FindDisplayPosition(std::span<const std::uint16_t> order,
                                 std::uint16_t slot) {
  const auto entry =
      std::ranges::find(order, static_cast<std::uint32_t>(slot) + 1U);
  return entry == order.end()
             ? 0
             : static_cast<std::int32_t>(entry - order.begin()) + 1;
}

// decomp: MAINMENU.PRG setItemIndex (src/MENU/MAINMENU.PRG/2D10.c:1243; was
// _setItemIndex)
std::expected<void, std::string> AppendDisplayIndex(InventoryModel& inventory,
                                                    ItemHandle item) {
  const auto valid = inventory.Check(item);
  if (!valid) return valid;
  const auto& order = inventory.State().order.Rows(item.table);
  if (std::ranges::find(order, item.slot) != order.end()) return {};
  std::vector<ItemHandle> rows;
  for (const auto slot : order) {
    const auto handle = inventory.HandleAt(item.table, slot);
    if (!handle) {
      return std::unexpected("inventory order references a missing item");
    }
    rows.push_back(*handle);
  }
  rows.push_back(item);
  return inventory.SetOrder(item.table, rows);
}

// decomp: MAINMENU.PRG vs_mainMenu_rebuildInventory
// (src/MENU/MAINMENU.PRG/2D10.c:1256)
std::expected<void, std::string> RebuildDisplayIndices(
    ItemCategory category, InventoryModel& inventory) {
  const auto table = TableForCategory(category);
  if (!table) return std::unexpected("manage has no inventory order");
  return inventory.RebuildOrder(*table);
}

// decomp: MAINMENU.PRG vs_mainMenu_getItemCount
// (src/MENU/MAINMENU.PRG/2D10.c:1309)
std::int32_t CountItems(ItemCategory category,
                        const InventoryModel& inventory) {
  const auto table = TableForCategory(category);
  if (!table) return 0;
  const auto& state = inventory.State();
  const std::array counts{state.weapons.size(), state.shields.size(),
                          state.blades.size(),  state.grips.size(),
                          state.armor.size(),   state.gems.size(),
                          state.misc.size()};
  return static_cast<std::int32_t>(counts[static_cast<std::size_t>(*table)]);
}

// decomp: MAINMENU.PRG vs_mainMenu_getFirstEmptyItemSlot
// (src/MENU/MAINMENU.PRG/2D10.c:1323)
std::size_t FirstEmptySlot(ItemCategory category,
                           const InventoryModel& inventory) {
  const auto table = TableForCategory(category);
  if (!table) return 0;
  const auto first = [](const auto& entries) {
    std::size_t slot = 0;
    for (const auto& entry : entries) {
      if (entry.slot != slot) break;
      ++slot;
    }
    return slot;
  };
  const auto& state = inventory.State();
  switch (*table) {
    case InventoryTable::kWeapon:
      return first(state.weapons);
    case InventoryTable::kShield:
      return first(state.shields);
    case InventoryTable::kBlade:
      return first(state.blades);
    case InventoryTable::kGrip:
      return first(state.grips);
    case InventoryTable::kArmor:
      return first(state.armor);
    case InventoryTable::kGem:
      return first(state.gems);
    case InventoryTable::kMisc:
      return first(state.misc);
  }
  throw std::invalid_argument("invalid inventory table");
}

std::expected<void, std::string> CanCopyItem(const InventoryModel& target,
                                             ItemHandle item,
                                             const InventoryModel& source) {
  auto staged = target;
  const auto copied = staged.CopyFrom(source, item);
  if (!copied) return std::unexpected(copied.error());
  return {};
}

// decomp: MAINMENU.PRG vs_mainMenu_copyItem (src/MENU/MAINMENU.PRG/2D10.c:1336)
std::expected<ItemHandle, std::string> CopyItem(InventoryModel& target,
                                                ItemHandle item,
                                                const InventoryModel& source) {
  return target.CopyFrom(source, item);
}

}  // namespace VS::Items::Inventory
