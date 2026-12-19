#include "Menu/Inventory/ItemListRows.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

#include "Core/Math/ScalarMath.hpp"
#include "Items/Inventory.hpp"
#include "Items/ItemRecords.hpp"
#include "Menu/Framework/Framework.hpp"

namespace VS::Menu::Inventory {
namespace {
using Items::ItemCategory;

constexpr auto Category(ItemCategory category) {
  return static_cast<std::int32_t>(category);
}

struct PlannedRow {
  std::size_t slot = 0;
  std::uint32_t flags = 0;
  std::uint8_t action = 0;
};

std::uint32_t OwnFlags(Items::ItemHandle item,
                       const Items::InventoryModel& inventory) {
  bool equipped = false;
  switch (item.table) {
    case Items::InventoryTable::kWeapon:
      equipped = inventory.Weapon(item)->equipped;
      break;
    case Items::InventoryTable::kShield:
      equipped = inventory.Shield(item)->equipped;
      break;
    case Items::InventoryTable::kArmor:
      equipped = inventory.Armor(item)->worn_limb != Items::kNotWorn;
      break;
    default:
      break;
  }
  return equipped ? kEquippedRowFlags : 0;
}

// Checks one order entry of a list; `records_actions` maps misc actions.
std::expected<PlannedRow, ItemRowsRefusal> PlanRow(
    const ItemRowsInput& input, const Items::InventoryModel& inventory,
    std::size_t i, bool records_actions) {
  PlannedRow row{};
  row.slot = static_cast<std::size_t>(input.order[i] - 1);
  const auto table = Items::Inventory::TableForCategory(input.category);
  if (!table || row.slot >= inventory.Policy().Capacity(*table)) {
    return std::unexpected(ItemRowsRefusal::kSlot);
  }
  const auto handle =
      inventory.HandleAt(*table, static_cast<std::uint16_t>(row.slot));
  if (!handle) return std::unexpected(ItemRowsRefusal::kSlot);
  row.flags = OwnFlags(*handle, inventory);
  if (records_actions) {
    if (i >= input.misc_action_capacity) {
      return std::unexpected(ItemRowsRefusal::kMiscRows);
    }
    const auto* misc = inventory.Misc(*handle);
    const auto ref =
        misc ? inventory.Items().Find(misc->definition) : std::nullopt;
    const auto* definition = ref ? inventory.Items().Get(*ref) : nullptr;
    if (definition == nullptr || !definition->legacy_id ||
        *definition->legacy_id < kFirstMiscActionItem ||
        *definition->legacy_id - kFirstMiscActionItem >=
            input.misc_action_map.size()) {
      return std::unexpected(ItemRowsRefusal::kMiscItem);
    }
    row.action =
        input.misc_action_map[*definition->legacy_id - kFirstMiscActionItem];
  }
  const auto parent = inventory.Parent(*handle);
  if (!parent) return std::unexpected(ItemRowsRefusal::kSlot);
  if (*parent) {
    row.flags = OwnFlags(**parent, inventory) != 0 ? kEquippedRowFlags
                                                   : kAssembledRowFlags;
  }
  return row;
}

// Writes one planned row: its format, misc action and flags.
void ApplyRow(const ItemRowsInput& input, const PlannedRow& row, std::size_t i,
              bool records_actions, ItemRowsWorld& world) {
  world.FormatRow(input.category, row.slot, i);
  if (records_actions) {
    auto action = static_cast<std::uint32_t>(row.action);
    if (action - kFirstUpgradableAction < kUpgradableActionCount) {
      for (std::int32_t step = 0; step < kActionUpgradeSteps; ++step) {
        if (world.ActionUnlocked(action)) ++action;
      }
    }
    world.StoreMiscAction(i, static_cast<std::uint8_t>(action));
  }
  world.AddRowFlags(i, row.flags);
}

std::optional<std::uint16_t> ParentIndex(
    Items::InventoryTable target, std::int32_t category, std::int32_t index,
    const Items::InventoryModel& inventory) {
  if (category != Category(ItemCategory::kBlade) &&
      category != Category(ItemCategory::kGrip) &&
      category != Category(ItemCategory::kGem)) {
    return 0;
  }
  const auto table =
      Items::Inventory::TableForCategory(static_cast<ItemCategory>(category));
  if (!table || index < 0 || index >= inventory.Policy().Capacity(*table)) {
    return std::nullopt;
  }
  const auto item =
      inventory.HandleAt(*table, static_cast<std::uint16_t>(index));
  if (!item) return std::nullopt;
  const auto parent = inventory.Parent(*item);
  if (!parent) return std::nullopt;
  if (!*parent || (**parent).table != target) return 0;
  return static_cast<std::uint16_t>((**parent).slot + 1U);
}
}  // namespace

// decomp: MENU3.PRG getParentWeaponIndex (src/MENU/items2.h:16; was
// _getParentWeaponIndex).
std::optional<std::uint16_t> ParentWeaponIndex(
    std::int32_t category, std::int32_t index,
    const Items::InventoryModel& inventory) {
  return ParentIndex(Items::InventoryTable::kWeapon, category, index,
                     inventory);
}

// decomp: MENU3.PRG getParentShieldIndex (src/MENU/items2.h:43; was
// _getParentShieldIndex).
std::optional<std::uint16_t> ParentShieldIndex(
    std::int32_t category, std::int32_t index,
    const Items::InventoryModel& inventory) {
  if (category != Category(ItemCategory::kGem)) return 0;
  return ParentIndex(Items::InventoryTable::kShield, category, index,
                     inventory);
}

// decomp: MENU3.PRG populateItemRows (src/MENU/items2.h:65; was
// _populateItemRows). The order and the capacity bound the list; every row is
// checked before the first is written.
std::expected<std::int32_t, ItemRowsRefusal> BuildItemRows(
    const ItemRowsInput& input, const Items::InventoryModel& inventory,
    ItemRowsWorld& world) {
  const bool records_actions = input.category == ItemCategory::kMisc &&
                               input.context == ItemRowsContext::kItemMenu;
  std::vector<PlannedRow> planned;
  std::size_t count = 0;
  for (std::size_t i = 0; i < input.capacity; ++i) {
    if (i >= input.order.size()) {
      return std::unexpected(ItemRowsRefusal::kOrder);
    }
    if (input.order[i] == 0) break;
    if (i >= input.row_capacity) {
      return std::unexpected(ItemRowsRefusal::kRows);
    }
    const auto row = PlanRow(input, inventory, i, records_actions);
    if (!row) return std::unexpected(row.error());
    planned.push_back(*row);
    count = i + 1;
  }
  for (std::size_t i = 0; i < count; ++i) {
    ApplyRow(input, planned[i], i, records_actions, world);
  }
  return static_cast<std::int32_t>(count);
}

// decomp: MENU3.PRG restoreItemMenu (src/MENU/items2.h:180; was
// _restoreItemMenu). Each row's cursor read follows its state update.
std::expected<void, ItemRowsRefusal> RestoreItemRows(
    ItemRowsRestoreWorld& world, std::int32_t category) {
  const auto memory_index = Core::Math::WrappingMultiply(
      Core::Math::WrappingAdd(category, kItemListCursorBase), 2);
  const auto in_memory = [&] {
    return memory_index >= 0 &&
           static_cast<std::size_t>(memory_index) < world.CursorMemory().size();
  };
  if (!in_memory()) return std::unexpected(ItemRowsRefusal::kCursorMemory);
  for (auto i = kFirstItemListRow; i < Framework::kNoRow; ++i) {
    if (world.Row(i) == nullptr) return std::unexpected(ItemRowsRefusal::kRow);
  }

  for (auto row = world.ListAnimationRow(); row < kItemListAnimationComplete;) {
    world.AdvanceListRows();
    const auto next = world.ListAnimationRow();
    if (next <= row) return std::unexpected(ItemRowsRefusal::kStalled);
    row = next;
  }

  for (auto i = kFirstItemListRow; i < Framework::kNoRow; ++i) {
    auto* row = world.Row(i);
    if (row == nullptr) return std::unexpected(ItemRowsRefusal::kRow);
    if (row->state == Framework::RowState::kSlideX) {
      row->state = Framework::RowState::kIdle;
      row->x = row->target0;
    }
    if (!in_memory()) return std::unexpected(ItemRowsRefusal::kCursorMemory);
    const auto remembered =
        world.CursorMemory()[static_cast<std::size_t>(memory_index)];
    row->selected = i == remembered + kFirstItemListRow ? 1 : 0;
  }
  return {};
}
}  // namespace VS::Menu::Inventory
