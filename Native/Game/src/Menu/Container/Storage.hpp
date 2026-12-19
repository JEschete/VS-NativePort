#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "Items/ContainerIndexing.hpp"

namespace VS::Menu::container {
inline constexpr std::size_t kPendingTransferSlots = 64;

[[nodiscard]] Items::InventoryModel EmptyInventory(
    const Items::InventoryModel& source, const Items::InventoryPolicy& policy);

// decomp: vs_InventoryStorage (src/SLUS_010.40/inventory.h:145)
struct InventoryStorage {
  InventoryStorage(Items::InventoryModel carried, Items::InventoryModel bank);

  std::optional<Items::InventoryModel> saved_inventory;
  Items::InventoryModel stored_container;
  Items::InventoryModel transfer_preview;
  Items::InventoryModel staged_transfer;
  std::vector<Items::ItemHandle> items_to_transfer;
  Items::ContainerStorage container;
  Items::ContainerStorage gadget_bag;
};

// decomp: D_80109A82 (src/MENU/MENUD.PRG/234.c:257)
extern std::uint16_t transferredMiscCount;
// decomp: containerItemCapacities (src/MENU/MENUD.PRG/234.c:87): starts as
// Items::kContainerCapacities.
[[nodiscard]] const Items::ContainerCapacities& ContainerItemCapacities();
}  // namespace VS::Menu::container
