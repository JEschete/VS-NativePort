#pragma once

#include <optional>

#include "Items/LootRecords.hpp"

namespace VS::Menu::Loot::Live {  // NOLINT(readability-identifier-naming)
[[nodiscard]] std::optional<Items::ItemHandle> StageBlade(
    const Items::BladeItem* blade);
[[nodiscard]] std::optional<Items::ItemHandle> StageGrip(
    const Items::GripItem* grip);
[[nodiscard]] std::optional<Items::ItemHandle> StageGem(
    const Items::GemItem* gem);
[[nodiscard]] std::optional<Items::ItemHandle> StageWeapon(
    const Items::LootedWeapon* weapon);
[[nodiscard]] std::optional<Items::ItemHandle> StageArmor(
    const Items::ArmorItem* armor);
[[nodiscard]] std::optional<Items::ItemHandle> StageShield(
    const Items::LootedShield* shield);
[[nodiscard]] std::optional<Items::ItemHandle> StageMiscItem(
    const Items::LootedItem* item);
}  // namespace VS::Menu::Loot::Live
