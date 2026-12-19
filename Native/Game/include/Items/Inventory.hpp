#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "Items/EquipmentStats.hpp"
#include "Items/InventoryModel.hpp"

namespace VS::Items {
inline constexpr std::int32_t kFirstInvokedMiscId = 0x143;

[[nodiscard]] std::int32_t InventoryItemCount(std::int32_t id,
                                              const InventoryModel& inventory);
[[nodiscard]] std::expected<bool, std::string> ConsumeMiscItem(
    std::int32_t id, std::uint16_t& invoked_slot, InventoryModel& inventory);
}  // namespace VS::Items

namespace VS::Items::Inventory {
inline constexpr std::int32_t kMiscStackLimit = 100;

[[nodiscard]] std::optional<InventoryTable> TableForCategory(
    ItemCategory category);

struct EquippedLoadouts {
  WeaponLoadout weapon{};
  ShieldLoadout shield{};
  std::array<ArmorLoadout, kLimbCount> limb_armor{};
  AccessorySpawnLoadout accessory{};
};

[[nodiscard]] std::expected<void, std::string> UnequipWeapon(
    AshleyWeaponState& ashley, InventoryModel& inventory,
    EquipStatusHost& host);
[[nodiscard]] std::expected<void, std::string> UnequipShield(
    ShieldLoadout& shield, InventoryModel& inventory, EquipStatusHost& host);
[[nodiscard]] std::expected<void, std::string> ClearItemSlot(
    ItemHandle item, InventoryModel& inventory);
[[nodiscard]] std::optional<ItemHandle> ItemOccupancyId(
    ItemCategory category, std::size_t slot, const InventoryModel& inventory);
[[nodiscard]] std::expected<ItemHandle, std::string> ReferenceItem(
    const InventoryModel& inventory, ItemCategory category,
    std::uint32_t one_based);
// Menu rows retain a one-based slot token and a zero terminator, but not
// byte-sized storage or pointers into the inventory's ordering vectors.
[[nodiscard]] std::vector<std::uint16_t> DisplayOrder(
    const InventoryModel& inventory, ItemCategory category);
[[nodiscard]] std::expected<void, std::string> SetDisplayOrder(
    InventoryModel& inventory, ItemCategory category,
    std::span<const std::uint16_t> order);
[[nodiscard]] std::int32_t FindDisplayPosition(
    std::span<const std::uint16_t> order, std::uint16_t slot);
[[nodiscard]] std::expected<void, std::string> AppendDisplayIndex(
    InventoryModel& inventory, ItemHandle item);
[[nodiscard]] std::expected<void, std::string> RebuildDisplayIndices(
    ItemCategory category, InventoryModel& inventory);
[[nodiscard]] std::int32_t CountItems(ItemCategory category,
                                      const InventoryModel& inventory);
[[nodiscard]] std::size_t FirstEmptySlot(ItemCategory category,
                                         const InventoryModel& inventory);
[[nodiscard]] std::expected<void, std::string> CanCopyItem(
    const InventoryModel& target, ItemHandle item,
    const InventoryModel& source);
[[nodiscard]] std::expected<ItemHandle, std::string> CopyItem(
    InventoryModel& target, ItemHandle item, const InventoryModel& source);
[[nodiscard]] std::expected<void, std::string> StoreEquippedStats(
    EquippedLoadouts& ashley, InventoryModel& inventory);
}  // namespace VS::Items::Inventory
