// Copied from the decomp by tools/port/copy_to_native.py; see each item's
// decomp line.
#include "Menu/Container/Storage.hpp"

#include <cstdint>
#include <memory>
#include <stdexcept>
#include <utility>

#include "Items/ContainerIndexing.hpp"

// decomp: D_80109A82 (D_80109A82@src/MENU/MENUD.PRG/234.c)
std::uint16_t VS::Menu::container::transferredMiscCount;

namespace VS::Menu::container {
// decomp: containerItemCapacities
// (containerItemCapacities@src/MENU/MENUD.PRG/234.c)
const Items::ContainerCapacities& ContainerItemCapacities() {
  return Items::kContainerCapacities;
}

Items::InventoryModel EmptyInventory(const Items::InventoryModel& source,
                                     const Items::InventoryPolicy& policy) {
  auto empty = Items::InventoryModel::Create(
      std::make_shared<const Content::ItemCatalog>(source.Items()), policy);
  if (!empty) throw std::invalid_argument(empty.error());
  return std::move(*empty);
}

InventoryStorage::InventoryStorage(Items::InventoryModel carried,
                                   Items::InventoryModel bank)
    : stored_container(bank),
      transfer_preview(bank),
      staged_transfer(EmptyInventory(bank, bank.Policy())),
      container(std::move(bank)),
      gadget_bag(std::move(carried)) {
  items_to_transfer.reserve(kPendingTransferSlots);
}
}  // namespace VS::Menu::container
