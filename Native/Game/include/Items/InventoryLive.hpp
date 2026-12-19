#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <optional>
#include <string>

#include "Items/InventoryModel.hpp"

// The carried inventory is created by new-game/load initialization. Callers
// mutate instances through the model; the owner is exposed for replacement
// and scoped state restoration, not as a second record representation.
namespace VS::Items {
// decomp: vs_main_inventory (src/SLUS_010.40/main.c:1046): Ashley's
// carried items.
[[nodiscard]] InventoryModel& LiveInventory();
[[nodiscard]] std::optional<InventoryModel>& LiveInventoryOwner() noexcept;
void ReplaceLiveInventory(InventoryModel inventory);
// decomp: vs_main_inventoryIndices (src/SLUS_010.40/main.c:4806): the
// menus' item order.
void ClearLiveInventoryOrder();
[[nodiscard]] std::uint16_t& LiveInvokedMiscSlot() noexcept;

// How many of item `id` Ashley holds.
int CountLiveInventoryItem(int id);
// Takes one of misc item `misc_id`; 1 when she held one.
int ConsumeLiveMiscItem(int misc_id);
}  // namespace VS::Items

namespace VS::Items::Inventory {
void UnequipLiveWeapon();
void UnequipLiveShield();
void ClearLiveItemSlot(ItemHandle item);
// The 1-based display position of 0-based slot `slot`, or 0.
int FindLiveDisplayPosition(int category, int slot);
void RebuildLiveDisplayIndices(int category);
// A null inventory is Ashley's.
int CountLiveItems(int category, const InventoryModel* inventory);
int FindLiveFirstEmptySlot(int category, const InventoryModel* inventory);
[[nodiscard]] std::expected<ItemHandle, std::string> CopyLiveItem(
    InventoryModel& target, ItemHandle item, const InventoryModel& source);
void StoreLiveEquippedStats();
}  // namespace VS::Items::Inventory
