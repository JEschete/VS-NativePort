#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/ItemCatalog.hpp"
#include "Items/ItemRecords.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/ItemRows.hpp"
#include "Menu/Status/ComponentDescriptions.hpp"
#include "TestSupport/Inventory.hpp"

namespace vs_test::status_components {
namespace Framework = VS::Menu::Framework;
namespace status = VS::Menu::Status;
namespace Items = VS::Items;
using VS::Content::ItemKind;

inline Items::InventoryModel NamedInventory() {
  using VS::Content::ItemCatalog;
  using VS::test_support::InventoryValue;
  const auto catalog =
      std::make_shared<const ItemCatalog>(InventoryValue(ItemCatalog::Create({
          {.id = "blade.crossbow",
           .kind = ItemKind::kBlade,
           .name = "text.blade.crossbow",
           .help = "text.blade.crossbow.help"},
          {.id = "grip.stock",
           .kind = ItemKind::kGrip,
           .name = "text.grip.stock",
           .help = "text.grip.stock.help"},
          {.id = "gem.star",
           .kind = ItemKind::kGem,
           .name = "text.gem.star",
           .help = "text.gem.star.help"},
          {.id = "gem.moon",
           .legacy_id = 261,
           .kind = ItemKind::kGem,
           .name = "text.gem.moon",
           .help = "text.gem.moon.help"},
          {.id = "gem.unnamed", .legacy_id = 262, .kind = ItemKind::kGem},
          {.id = "helm.test", .kind = ItemKind::kHelm, .name = "text.helm"},
          {.id = "accessory.ring",
           .kind = ItemKind::kAccessory,
           .name = "text.ring",
           .help = "text.ring.help"},
      })));
  return InventoryValue(
      Items::InventoryModel::Create(catalog, Items::kCarriedPolicy));
}

class World final : public Framework::ItemTextHost,
                    public status::ComponentDisplay {
 public:
  explicit World(std::uint32_t seed = 0) {
    hands[8] = 1;
    buffer.fill(0x93);
    for (std::size_t index = 0; index < selected.size(); ++index) {
      selected[index] = static_cast<std::uint8_t>(seed + index * 5);
    }
  }
  std::optional<Items::InventoryModel> inventory = NamedInventory();
  std::array<std::uint8_t, 10> hands{};
  std::array<std::uint8_t, Framework::kRowDescriptionBufferBytes> buffer{};
  std::array<std::uint8_t, Framework::kRowCount> selected{};
  std::vector<std::string> refusals;
  std::vector<std::uint32_t> events;
  std::optional<Items::WeaponLoadout> shown_weapon;
  std::optional<Items::EquipmentPart> shown_part;
  bool rows_available = true;

  status::ComponentContext Context() { return {*this, buffer, *this}; }
  void Refuse(std::string_view reason) override {
    refusals.emplace_back(reason);
  }
  std::span<const std::uint8_t> WeaponHands() override { return hands; }
  const Items::InventoryModel* Inventory() override {
    return inventory ? &*inventory : nullptr;
  }

  void ShowBladeStats(const Items::WeaponLoadout& weapon) override {
    shown_weapon = weapon;
    events.push_back(1);
  }
  void ShowGripStats(const Items::EquipmentPart& grip) override {
    shown_part = grip;
    events.push_back(2);
  }
  void ShowGemStats(const Items::EquipmentPart& gem) override {
    shown_part = gem;
    events.push_back(3);
  }
  void HideComponentBars() override { events.insert(events.end(), {4, 8}); }
  void ClearComponentStats() override { events.push_back(5); }
  bool SelectRow(int row) override {
    events.insert(events.end(), {6, static_cast<std::uint32_t>(row)});
    if (!rows_available || row < 0 ||
        static_cast<std::size_t>(row) >= selected.size()) {
      return false;
    }
    selected[static_cast<std::size_t>(row)] = 1;
    return true;
  }
};

inline Items::EquipmentPart Blade() {
  return {.category = 9,
          .damage_type = 3,
          .material = 6,
          .material_id = "material.silver",
          .definition = "blade.crossbow",
          .kind = ItemKind::kBlade};
}
inline Items::WeaponLoadout Weapon() {
  Items::WeaponLoadout weapon{};
  weapon.blade = Blade();
  weapon.grip = {.category = 4,
                 .gem_slots = 3,
                 .definition = "grip.stock",
                 .kind = ItemKind::kGrip};
  weapon.gems[0] = {.definition = "gem.star", .kind = ItemKind::kGem};
  weapon.gems[2] = {
      .id = 261, .definition = "gem.moon", .kind = ItemKind::kGem};
  return weapon;
}
}  // namespace vs_test::status_components
