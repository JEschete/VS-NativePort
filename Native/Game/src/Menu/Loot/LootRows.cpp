// Hand-maintained (tools/port/owned.csv).
#include "Menu/Loot/LootRows.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>

#include "Core/Log.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Items/Inventory.hpp"
#include "Items/ItemRecords.hpp"
#include "Menu/Loot/LootStaging.hpp"

namespace VS::Menu::Loot {
namespace {
using VS::Items::BattleLoot;
using VS::Items::InventoryModel;
using VS::Items::ItemCategory;
using VS::Items::ItemsStatus;

constexpr std::uint8_t kLastVisibleRow = kVisibleLootRows - 1;

// decomp: _updateLootList's tail (src/MENU/MENUB.PRG/260.c:921-942): keeps the
// selection in range and, past the first page, one row below it visible.
void ClampCursor(LootCursor& cursor) {
  const auto count = cursor.count;
  if (count == 0) {
    cursor.offset = 0;
    cursor.selected = kNoLootSelection;
    return;
  }
  const auto last_row = count - 1;
  std::size_t position =
      cursor.selected == kNoLootSelection ? 0 : cursor.selected + cursor.offset;
  if (position >= count) {
    position = last_row;
    cursor.offset = count > kVisibleLootRows ? count - kVisibleLootRows : 0;
    cursor.selected = kLastVisibleRow;
  }
  if (count <= kVisibleLootRows) {
    cursor.selected = position;
    cursor.offset = 0;
    return;
  }
  const auto last_offset = count - kVisibleLootRows;
  if (last_offset < cursor.offset) {
    cursor.offset = last_offset;
    cursor.selected = position - last_offset;
  }
  if (cursor.selected == kLastVisibleRow && position != last_row) {
    cursor.selected = kLastVisibleRow - 1;
    ++cursor.offset;
  }
}

// The set gems among a weapon's or shield's first `gem_slots` sockets.
CategoryCount CountSetGems(const Items::GemSockets& gems) {
  return {
      .count = static_cast<std::int32_t>(std::ranges::count_if(
          gems, [](const auto& gem) { return gem.has_value(); })),
  };
}

CategoryCount CountWeaponGems(const LootRow& row,
                              const InventoryModel& inventory) {
  const auto* weapon = inventory.Weapon(row.item);
  if (weapon == nullptr) {
    return {.status = ItemsStatus::kSlotOutOfRange};
  }
  return CountSetGems(weapon->gems);
}

CategoryCount CountShieldGems(const LootRow& row,
                              const InventoryModel& inventory) {
  const auto* shield = inventory.Shield(row.item);
  if (shield == nullptr) {
    return {.status = ItemsStatus::kSlotOutOfRange};
  }
  return CountSetGems(shield->gems);
}

std::int32_t Matches(std::uint8_t category, ItemCategory counted) {
  return category == static_cast<std::uint8_t>(counted) ? 1 : 0;
}

DropSlot NthSlot(DropSlot first, std::size_t index) {
  return static_cast<DropSlot>(static_cast<std::size_t>(first) + index);
}

void ClearDrop(BattleLoot& record, const StagedDrop& drop) {
  const auto slot = drop.slot;
  const auto index = static_cast<std::size_t>(slot);
  switch (slot) {
    case DropSlot::kWeapon:
      record.weapon.header.difficulty_flags = 0;
      return;
    case DropSlot::kBlade:
      record.blade.header.difficulty_flags = 0;
      return;
    case DropSlot::kGrip:
      record.grip.header.difficulty_flags = 0;
      return;
    case DropSlot::kShield:
      record.shield.header.difficulty_flags = 0;
      return;
    case DropSlot::kArmor0:
    case DropSlot::kArmor1:
      record.armor[index - static_cast<std::size_t>(DropSlot::kArmor0)]
          .header.difficulty_flags = 0;
      return;
    case DropSlot::kAccessory:
      record.accessory.header.difficulty_flags = 0;
      return;
    case DropSlot::kGem:
      record.gem.header.difficulty_flags = 0;
      return;
    case DropSlot::kMisc:
      record.misc.at(drop.misc_index).difficulty_flags = 0;
      return;
  }
}

// Stages one eligible drop. A drop with no free row, or that the bag cannot
// hold (the original added row index 0xFF), waits for the next batch.
template <typename Stage>
void StageDrop(LootStaging& staging, StagedDrop drop, ItemCategory category,
               Stage&& stage) {
  auto& batch = staging.batch;
  if (staging.cursor.count >= staging.rows.size()) {
    batch.deferred = true;
    return;
  }
  batch.drops.reserve(staging.rows.size());
  const auto item = std::forward<Stage>(stage)(staging.inventory);
  if (!item) {
    batch.deferred = true;
    return;
  }
  if (!AppendLootRow(staging, category, *item)) {
    const auto removed = staging.inventory.Remove(*item);
    if (!removed) Core::LogWarn("menu.loot", "{}", removed.error());
    batch.deferred = true;
    return;
  }
  batch.drops.push_back(drop);
}
}  // namespace

// decomp: MENU/MENUB.PRG updateLootList (src/MENU/MENUB.PRG/260.c:910-946; was
// _updateLootList); MIPS 0x801080f0-0x8010822b.
void RefreshClaimableRows(LootStaging& staging, ClaimCheck& check) {
  const auto rows =
      std::min<std::size_t>(staging.cursor.count, staging.rows.size());
  for (auto& row : std::span(staging.rows).first(rows)) {
    row.state = CheckLootRow(row, staging.inventory) == ItemsStatus::kOk &&
                        check.Fits(row, staging.inventory)
                    ? 1
                    : 0;
  }
  ClampCursor(staging.cursor);
}

// decomp: MENU/MENUB.PRG addLootToList (src/MENU/MENUB.PRG/260.c:953-959; was
// _addLootToList); MIPS 0x8010822c-0x80108263.
bool AppendLootRow(LootStaging& staging, ItemCategory category,
                   Items::ItemHandle item) {
  auto& cursor = staging.cursor;
  if (cursor.count >= staging.rows.size()) return false;
  const LootRow value{.category = static_cast<std::uint8_t>(category),
                      .item = item};
  if (CheckLootRow(value, staging.inventory) != ItemsStatus::kOk) return false;
  auto& row = staging.rows[cursor.count];
  row = value;
  ++cursor.count;
  return true;
}

ItemsStatus CheckLootRow(const LootRow& row, const InventoryModel& inventory) {
  const auto table = Items::Inventory::TableForCategory(
      static_cast<ItemCategory>(row.category));
  if (!table || *table != row.item.table) {
    return ItemsStatus::kCategoryOutOfRange;
  }
  return inventory.Check(row.item) ? ItemsStatus::kOk
                                   : ItemsStatus::kSlotOutOfRange;
}

// decomp: MENU/MENUB.PRG itemIncludesItemsInCategory
// (src/MENU/MENUB.PRG/260.c:971-1013; was _itemIncludesItemsInCategory); MIPS
// 0x80108264-0x8010837b.
CategoryCount CountContainedCategory(ItemCategory counted, const LootRow& row,
                                     const InventoryModel& inventory) {
  const auto status = CheckLootRow(row, inventory);
  if (status != ItemsStatus::kOk) return {.status = status};
  switch (counted) {
    case ItemCategory::kBlade:
    case ItemCategory::kGrip:
      // A weapon carries one blade and one grip.
      return {.count = Matches(row.category, ItemCategory::kWeapon) +
                       Matches(row.category, counted)};
    case ItemCategory::kWeapon:
    case ItemCategory::kShield:
    case ItemCategory::kArmor:
    case ItemCategory::kMisc:
      return {.count = Matches(row.category, counted)};
    case ItemCategory::kGem:
      break;
    case ItemCategory::kManage:
      return {};
  }
  auto gems = Matches(row.category, ItemCategory::kWeapon) != 0
                  ? CountWeaponGems(row, inventory)
              : Matches(row.category, ItemCategory::kShield) != 0
                  ? CountShieldGems(row, inventory)
                  : CategoryCount{};
  gems.count += Matches(row.category, ItemCategory::kGem);
  return gems;
}

// decomp: MENU/MENUB.PRG droppableUnderCurrentDifficulty
// (src/MENU/MENUB.PRG/260.c:1116-1119; was _droppableUnderCurrentDifficulty);
// MIPS 0x801086dc-0x801086f3.
std::int32_t DropDifficultyMatch(std::int32_t difficulty_flags,
                                 std::uint8_t difficulty) {
  return difficulty_flags & (difficulty + 1);
}

// decomp: MENU/MENUB.PRG applyLootList (src/MENU/MENUB.PRG/260.c:1127-1170; was
// _applyLootList); MIPS 0x801086f4-0x801088d3. Native: a drop that gets no row
// or bag room stays in `record` for the next batch (see StageDrop); the
// original added it as row index 0xFF.
void StageDropRecord(const BattleLoot& record, std::size_t record_index,
                     LootStaging& staging, ClaimCheck& check) {
  const auto stage = [&staging, record_index](
                         std::uint8_t difficulty_flags, DropSlot slot,
                         ItemCategory category, auto&& stager,
                         std::size_t misc_index = 0) {
    if (DropDifficultyMatch(difficulty_flags, staging.difficulty) != 0) {
      StageDrop(
          staging,
          {.record = record_index, .slot = slot, .misc_index = misc_index},
          category, stager);
    }
  };
  stage(record.weapon.header.difficulty_flags, DropSlot::kWeapon,
        ItemCategory::kWeapon, [&record](InventoryModel& inventory) {
          return StageWeapon(record.weapon, inventory);
        });
  stage(record.blade.header.difficulty_flags, DropSlot::kBlade,
        ItemCategory::kBlade, [&record](InventoryModel& inventory) {
          return StageBlade(record.blade.blade, inventory);
        });
  stage(record.grip.header.difficulty_flags, DropSlot::kGrip,
        ItemCategory::kGrip, [&record](InventoryModel& inventory) {
          return StageGrip(record.grip.grip, inventory);
        });
  stage(record.shield.header.difficulty_flags, DropSlot::kShield,
        ItemCategory::kShield, [&record](InventoryModel& inventory) {
          return StageShield(record.shield, inventory);
        });
  for (std::size_t i = 0; i < record.armor.size(); ++i) {
    const auto& armor = record.armor[i];
    stage(armor.header.difficulty_flags, NthSlot(DropSlot::kArmor0, i),
          ItemCategory::kArmor, [&armor](InventoryModel& inventory) {
            return StageArmor(armor.armor, inventory);
          });
  }
  stage(record.accessory.header.difficulty_flags, DropSlot::kAccessory,
        ItemCategory::kArmor, [&record](InventoryModel& inventory) {
          return StageArmor(record.accessory.armor, inventory);
        });
  stage(record.gem.header.difficulty_flags, DropSlot::kGem, ItemCategory::kGem,
        [&record](InventoryModel& inventory) {
          return StageGem(record.gem.gem, inventory);
        });
  for (std::size_t i = 0; i < record.misc.size(); ++i) {
    const auto& item = record.misc[i];
    if (item.item.definition.empty() || item.item.count == 0) continue;
    stage(
        item.difficulty_flags, DropSlot::kMisc, ItemCategory::kMisc,
        [&item](InventoryModel& inventory) {
          return StageMiscItem(item, inventory);
        },
        i);
  }
  RefreshClaimableRows(staging, check);
}

// decomp: MENU/MENUB.PRG applyAllLootLists (src/MENU/MENUB.PRG/260.c:1176-1188;
// was _applyAllLootLists); MIPS 0x801088d4-0x80108937. Native: the batch and
// cursor restart here; the original's caller cleared the count and offset.
void BuildStagedInventory(std::span<const BattleLoot> records,
                          LootStaging& staging, ClaimCheck& check) {
  auto empty = InventoryModel::Create(staging.inventory.SharedCatalog(),
                                      staging.inventory.Policy());
  if (!empty) throw std::logic_error(empty.error());
  staging.inventory = std::move(*empty);
  std::ranges::fill(staging.rows, LootRow{});
  staging.cursor = {};
  staging.batch = {};
  for (std::size_t i = 0; i < records.size(); ++i) {
    StageDropRecord(records[i], i, staging, check);
  }
  ClampCursor(staging.cursor);
}

// Native: pages loot that did not fit one batch; called once the current
// batch is claimed or left behind.
bool AdvanceStagedInventory(std::span<BattleLoot> records, LootStaging& staging,
                            ClaimCheck& check) {
  auto& batch = staging.batch;
  if (!batch.deferred) return false;
  for (const auto& drop : batch.drops) {
    if (drop.record < records.size()) {
      ClearDrop(records[drop.record], drop);
    }
  }
  BuildStagedInventory(records, staging, check);
  staging.cursor.offset = 0;
  staging.cursor.selected = staging.cursor.count != 0 ? 0 : kNoLootSelection;
  return staging.cursor.count != 0;
}

// decomp: MENU/MENUB.PRG setKeyFlag (src/MENU/MENUB.PRG/260.c:2111-2116; was
// _setKeyFlag); MIPS 0x8010a24c-0x8010a27f.
std::optional<std::int16_t> ClaimedKeyFlag(std::int32_t item_id) {
  if (item_id < kFirstKeyItemId) return std::nullopt;
  return Core::Math::WrapSigned16(static_cast<std::uint32_t>(
      Core::Math::WrappingAdd(item_id, kKeyItemFlagBase)));
}
}  // namespace VS::Menu::Loot
