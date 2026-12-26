#include "Menu/Container/ContainerPendingRows.hpp"

#include <algorithm>
#include <utility>

#include "Items/ContainerTransfers.hpp"
#include "Menu/Container/ContainerListTransfer.hpp"

namespace VS::Menu::container {
namespace {
constexpr std::uint32_t kEquipped = 0xCA00;
constexpr std::uint32_t kAttached = 0xCC00;
constexpr std::uint32_t kPendingAttached = 0xCC01;

template <typename Item>
Item ReadItem(const Item* item, Items::ContainerWorld& records) {
  if (item == nullptr) records.Refuse("stale or foreign container row item");
  return *item;
}

Framework::ItemRowText FormatRow(Items::ItemHandle item, std::size_t row,
                                 const Items::InventoryModel& inventory,
                                 Items::ContainerWorld& records,
                                 ContainerItemRowsWorld& world) {
  auto& host = world.TextHost(inventory);
  if (host.Inventory() != &inventory) {
    world.Refuse("container row text has a different inventory owner");
  }
  const auto buffer = world.Description(row);
  switch (item.table) {
    case Items::InventoryTable::kWeapon: {
      const auto weapon = BuildWeaponRow(host, item, records, buffer);
      world.ReportItemStatus(weapon.status);
      return weapon.text;
    }
    case Items::InventoryTable::kBlade:
      return Framework::FormatBladeRow(
          host, ReadItem(inventory.Blade(item), records), buffer);
    case Items::InventoryTable::kGrip:
      return Framework::FormatGripRow(
          host, ReadItem(inventory.Grip(item), records), buffer);
    case Items::InventoryTable::kShield:
      return BuildShieldRow(host, item, records, buffer);
    case Items::InventoryTable::kArmor:
      return Framework::FormatInventoryArmorRow(
          host, ReadItem(inventory.Armor(item), records), buffer);
    case Items::InventoryTable::kGem:
      return Framework::FormatGemRow(
          host, ReadItem(inventory.Gem(item), records), buffer);
    case Items::InventoryTable::kMisc:
      return Framework::FormatMiscItemRow(
          host, ReadItem(inventory.Misc(item), records), buffer);
  }
  world.Refuse("unknown native container item table");
}

bool Equipped(Items::ItemHandle item, const Items::InventoryModel& inventory) {
  if (const auto* weapon = inventory.Weapon(item)) return weapon->equipped;
  if (const auto* shield = inventory.Shield(item)) return shield->equipped;
  if (const auto* armor = inventory.Armor(item)) {
    return armor->worn_limb != Items::kNotWorn;
  }
  return false;
}

std::uint32_t RowFlags(Items::ItemHandle item, ItemRowStorage storage,
                       Items::ContainerWorld& records) {
  const auto& inventory = records.Inventory();
  const auto parent = inventory.Parent(item);
  if (!parent) records.Refuse(parent.error());
  if (*parent) {
    if (storage == ItemRowStorage::kStaged) return kPendingAttached;
    return Equipped(**parent, inventory) ? kEquipped : kAttached;
  }
  return Equipped(item, inventory) ? kEquipped : 0;
}

void BuildRow(Items::ItemHandle item, std::size_t row, ItemRowStorage storage,
              Items::ContainerWorld& records, ContainerItemRowsWorld& world) {
  const auto& inventory = records.Inventory();
  const auto label = Framework::StandaloneRow(inventory, item);
  if (!label) records.Refuse(label.error());
  ContainerRowOutput output{
      .row = row, .item = item, .storage = storage, .label = *label};
  if (output.label) {
    output.text.row_type = output.label->row_type;
  } else {
    output.text = FormatRow(item, row, inventory, records, world);
  }
  world.StoreRow(output);
  world.AddRowFlags(row, RowFlags(item, storage, records));
}
}  // namespace

// decomp: func_801069B0 (src/MENU/MENUD.PRG/234.c:2062), 801069B0.
std::int32_t FindPendingTransfer(Items::ItemHandle item,
                                 PendingTransferWorld& world) {
  const auto checked = world.StagingRecords().Inventory().Check(item);
  if (!checked) world.Refuse(checked.error());
  const auto& pending = world.PendingTransfers();
  if (pending.size() > kPendingTransferEntries) {
    world.Refuse("pending container transfer list is too long");
  }
  const auto found = std::ranges::find(pending, item);
  return found == pending.end()
             ? 0
             : static_cast<std::int32_t>(found - pending.begin()) + 1;
}

// decomp: func_80106A04 (src/MENU/MENUD.PRG/234.c:2074), 80106A04.
void AppendPendingTransfer(Items::ItemHandle item,
                           PendingTransferWorld& world) {
  if (FindPendingTransfer(item, world) != 0) return;
  auto& pending = world.PendingTransfers();
  if (pending.size() >= kPendingTransferEntries) {
    world.Refuse("pending container transfer list is full");
  }
  pending.push_back(item);
}

// decomp: func_80106A50 (src/MENU/MENUD.PRG/234.c:2089), 80106A50.
void RebuildPendingTransfers(PendingTransferWorld& world) {
  auto next = world.PendingTransfers();
  Items::RebuildPendingContainerItems(world.StagingRecords().Inventory(), next);
  if (next.size() > kPendingTransferEntries) {
    world.Refuse("staged container items exceed the pending list capacity");
  }
  world.PendingTransfers() = std::move(next);
}

// decomp: func_80106C64 (src/MENU/MENUD.PRG/234.c:2146), 80106C64.
std::int32_t BuildItemRows(Items::ItemCategory category,
                           ContainerItemRowsWorld& world) {
  if (category == Items::ItemCategory::kManage) {
    const auto pending = world.PendingTransfers();
    if (pending.size() > kPendingTransferEntries) {
      world.Refuse("pending container transfer list is too long");
    }
    auto& records = world.StagingRecords();
    for (std::size_t row = 0; row < pending.size(); ++row) {
      BuildRow(pending[row], row, ItemRowStorage::kStaged, records, world);
    }
    return static_cast<std::int32_t>(pending.size());
  }
  const auto order = world.CaptureOrder(category);
  for (std::size_t row = 0; row < order.size(); ++row) {
    if (Items::ContainerCategory(order[row]) != category) {
      world.Refuse("container row handle has the wrong category");
    }
    BuildRow(order[row], row, ItemRowStorage::kActive, world.ActiveRecords(),
             world);
  }
  return static_cast<std::int32_t>(order.size());
}
}  // namespace VS::Menu::container
