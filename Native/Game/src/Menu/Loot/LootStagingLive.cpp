#include "Menu/Loot/LootStagingLive.hpp"

#include "Core/Log.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Menu/Loot/LootScreen.hpp"
#include "Menu/Loot/LootStaging.hpp"

namespace VS::Menu::Loot::Live {
namespace {
template <typename Item, typename Stage>
std::optional<Items::ItemHandle> Apply(const Item* source,
                                       const char* operation, Stage stage) {
  if (source == nullptr || stagedInventory == nullptr) {
    Items::Live::WarnNullRecord(operation);
    return std::nullopt;
  }
  const auto result = stage(*source, *stagedInventory);
  if (!result) {
    Core::LogWarn("menu.loot", "{}: {}", operation, result.error());
    return std::nullopt;
  }
  return *result;
}
}  // namespace

std::optional<Items::ItemHandle> StageBlade(const Items::BladeItem* blade) {
  return Apply(blade, "StageBlade", Loot::StageBlade);
}

std::optional<Items::ItemHandle> StageGrip(const Items::GripItem* grip) {
  return Apply(grip, "StageGrip", Loot::StageGrip);
}

std::optional<Items::ItemHandle> StageGem(const Items::GemItem* gem) {
  return Apply(gem, "StageGem", Loot::StageGem);
}

std::optional<Items::ItemHandle> StageWeapon(
    const Items::LootedWeapon* weapon) {
  return Apply(weapon, "StageWeapon", Loot::StageWeapon);
}

std::optional<Items::ItemHandle> StageArmor(const Items::ArmorItem* armor) {
  return Apply(armor, "StageArmor", Loot::StageArmor);
}

std::optional<Items::ItemHandle> StageShield(
    const Items::LootedShield* shield) {
  return Apply(shield, "StageShield", Loot::StageShield);
}

std::optional<Items::ItemHandle> StageMiscItem(const Items::LootedItem* item) {
  return Apply(item, "StageMiscItem", Loot::StageMiscItem);
}
}  // namespace VS::Menu::Loot::Live
