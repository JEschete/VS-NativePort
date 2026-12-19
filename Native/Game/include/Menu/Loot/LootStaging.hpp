#pragma once

#include "Items/LootRecords.hpp"

namespace VS::Menu::Loot {  // NOLINT(readability-identifier-naming)
using StagedItem = Items::InventoryModel::Result<Items::ItemHandle>;

[[nodiscard]] StagedItem StageBlade(const Items::BladeItem& blade,
                                    Items::InventoryModel& inventory);
[[nodiscard]] StagedItem StageGrip(const Items::GripItem& grip,
                                   Items::InventoryModel& inventory);
[[nodiscard]] StagedItem StageGem(const Items::GemItem& gem,
                                  Items::InventoryModel& inventory);
[[nodiscard]] StagedItem StageWeapon(const Items::LootedWeapon& weapon,
                                     Items::InventoryModel& inventory);
[[nodiscard]] StagedItem StageArmor(const Items::ArmorItem& armor,
                                    Items::InventoryModel& inventory);
[[nodiscard]] StagedItem StageShield(const Items::LootedShield& shield,
                                     Items::InventoryModel& inventory);
[[nodiscard]] StagedItem StageMiscItem(const Items::LootedItem& item,
                                       Items::InventoryModel& inventory);
[[nodiscard]] Items::InventoryModel::Result<void> CanClaimStagedItem(
    const Items::InventoryModel& target, Items::ItemHandle item,
    const Items::InventoryModel& staged);
[[nodiscard]] StagedItem ClaimStagedItem(Items::InventoryModel& target,
                                         Items::ItemHandle item,
                                         Items::InventoryModel& staged);
}  // namespace VS::Menu::Loot
