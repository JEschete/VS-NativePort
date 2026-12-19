#pragma once

#include <utility>

#include "Items/InventoryLive.hpp"
#include "Menu/EquipmentDetailControllersLiveFixture.hpp"
#include "Menu/Inventory/ItemDetailDispatchLive.hpp"
#include "TestSupport/Inventory.hpp"

namespace item_detail_tests {
namespace inventory = VS::Menu::Inventory;
namespace test = VS::test_support;
struct DispatchLiveFixture : equipment_detail_tests::LiveFixture {
  equipment_detail_tests::ValueRestore<
      decltype(VS::Menu::Framework::SessionState().main_menu.cursor_color)>
      saved_cursor{VS::Menu::Framework::SessionState().main_menu.cursor_color};

  DispatchLiveFixture() { inventory::ResetLiveItemDetailDispatch(); }
  ~DispatchLiveFixture() { inventory::ResetLiveItemDetailDispatch(); }

  void AddArmor(bool accessory = false) {
    auto& owner = VS::Items::LiveInventory();
    auto state = owner.State();
    const auto id = accessory ? 223U : 143U;
    auto armor = test::InventoryArmor(id);
    armor.model = 0;
    armor.category = static_cast<std::uint8_t>(accessory ? 7 : 1);
    armor.durability = {.dp = 500, .max_dp = 1000};
    armor.attributes = {.strength = -7, .intelligence = 9};
    armor.material = "material.wood";
    armor.classes[0] = -3;
    armor.affinities[0] = 4;
    state.armor = {{0, armor}};
    armor.definition = test::ItemDefinition(id + 1);
    state.armor.push_back({15, armor});
    state.order.armor = {15, 0};
    VS::Items::ReplaceLiveInventory(
        test::InventoryValue(VS::Items::InventoryModel::FromState(
            test::InventoryCatalog(), owner.Policy(), std::move(state))));
    VS::Menu::Framework::SessionShownItems().Show(VS::Items::LiveInventory());
  }
  void AddGems() {
    auto& owner = VS::Items::LiveInventory();
    auto state = owner.State();
    auto gem = test::InventoryGem();
    gem.attributes.strength = 5;
    gem.classes[0] = -4;
    gem.affinities[0] = 7;
    state.gems = {{0, gem}};
    gem.definition = test::ItemDefinition(262);
    gem.attributes.strength = 9;
    state.gems.push_back({47, gem});
    state.order.gems = {47, 0};
    VS::Items::ReplaceLiveInventory(
        test::InventoryValue(VS::Items::InventoryModel::FromState(
            test::InventoryCatalog(), owner.Policy(), std::move(state))));
    VS::Menu::Framework::SessionShownItems().Show(VS::Items::LiveInventory());
  }
};
}  // namespace item_detail_tests
