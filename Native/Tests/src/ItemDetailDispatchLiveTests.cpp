#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

#include <catch2/catch_test_macros.hpp>

#include "Input/ControllerLive.hpp"
#include "Input/Pad.hpp"
#include "Menu/Inventory/Inventory.hpp"
#include "Menu/ItemDetailDispatchLiveFixture.hpp"
#include "Render/FrameDrawListProbe.hpp"

namespace {
namespace inv = VS::Menu::Inventory;
namespace fw = VS::Menu::Framework;
using item_detail_tests::DispatchLiveFixture;
constexpr int kGemDispatchEntry = (((20 << 8) | 1) << 4) | 5;
}  // namespace

TEST_CASE("F02568 production renderer merges only the selected category icon",
          "[item-detail-dispatch-live][F02568]") {
  DispatchLiveFixture fixture;
  VS::Menu::Framework::SessionMenuMemory().inventory_cursors.category = 1;
  fixture.rows[31].x = 60;
  inv::DrawLiveItemCategoryIcons(2, 1);
  const auto sprites = fixture.Sprites();
  CHECK(sprites.size() == 7);
  CHECK(fixture.rows[31].row_icon == 24);
  CHECK(fixture.rows[31].selected == 0);
}

TEST_CASE("F02568 native sprite queues preserve overlay position and palette",
          "[item-detail-dispatch-live][F02568]") {
  DispatchLiveFixture fixture;
  VS::Menu::Framework::SessionMenuMemory().inventory_cursors.category = 1;
  fixture.rows[31].x = 61;
  inv::DrawLiveItemCategoryIcons(0, 1);
  const auto items = render_tests::ListedItems();
  CHECK(std::ranges::count(items, 2, &render_tests::ListedItem::slot) == 1);
  CHECK(std::ranges::count(items, equipment_detail_tests::kSceneOrderingEntry,
                           &render_tests::ListedItem::slot) == 7);
  const auto sprites = fixture.Sprites();
  REQUIRE(sprites.size() == 8);
  CHECK(sprites.front().position == fw::PackXy(32, -16));
  CHECK(sprites.front().texture == 0x37FE80E8);
  CHECK(sprites.back().position == fw::PackXy(48, 16));
  CHECK(sprites.back().texture == 0x37FD8078);
}

TEST_CASE("F02579 armor details use production stats and native row layout",
          "[item-detail-dispatch-live][F02579]") {
  DispatchLiveFixture fixture;
  fixture.AddArmor();
  fixture.Open(inv::UpdateLiveArmorDetails);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().subtype ==
        fw::equipment_subtype::kArmor);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().item == 16);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().enabled_pages == 7);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().primary[0] == -7);
  CHECK(fixture.rows[31].target0 == 16);
  CHECK(fixture.rows[20].target0 == 18);
}

TEST_CASE("F02579 accessory details keep their real subtype",
          "[item-detail-dispatch-live][F02579]") {
  DispatchLiveFixture fixture;
  fixture.AddArmor(true);
  fixture.Open(inv::UpdateLiveArmorDetails);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().subtype ==
        fw::equipment_subtype::kAccessory);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().item == 16);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().enabled_pages == 7);
}

TEST_CASE("F02579 paging integrates the real armor formatter and cursor memory",
          "[item-detail-dispatch-live][F02579]") {
  DispatchLiveFixture fixture;
  fixture.AddArmor();
  fixture.Open(inv::UpdateLiveArmorDetails);
  fixture.Wait(inv::UpdateLiveArmorDetails);
  VS::Input::LiveControllerState().buttons.repeat = VS::Input::R1;
  CHECK(inv::UpdateLiveArmorDetails(0) == 0);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().item == 1);
  CHECK(VS::Menu::Framework::SessionMenuMemory()
            .inventory_cursors.positions[4]
            .page == 1);
  CHECK(fixture.rows[31].item_page == 2);
  CHECK(fixture.rows[20].selected == 1);
}

TEST_CASE(
    "F02580 gem details use production signed stats and class affinity pages",
    "[item-detail-dispatch-live][F02580]") {
  DispatchLiveFixture fixture;
  fixture.AddGems();
  fixture.Open(inv::UpdateLiveGemDetails);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().subtype ==
        fw::equipment_subtype::kGem);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().item == 48);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().enabled_pages == 3);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().stats[0] == -4);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().stats[16] == 7);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().primary[0] == 9);
}

TEST_CASE(
    "F02580 paging uses real gem text and stores its one-based title page",
    "[item-detail-dispatch-live][F02580]") {
  DispatchLiveFixture fixture;
  fixture.AddGems();
  fixture.Open(inv::UpdateLiveGemDetails);
  fixture.Wait(inv::UpdateLiveGemDetails);
  VS::Input::LiveControllerState().buttons.repeat = VS::Input::R1;
  CHECK(inv::UpdateLiveGemDetails(0) == 0);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().item == 1);
  CHECK(VS::Menu::Framework::SessionMenuMemory()
            .inventory_cursors.positions[5]
            .page == 1);
  CHECK(fixture.rows[31].item_page == 2);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().primary[0] == 5);
}

TEST_CASE("F02580 high-slot details rebind to the new native owner on re-entry",
          "[item-detail-dispatch-live][F02580]") {
  DispatchLiveFixture fixture;
  auto policy = VS::Items::kCarriedPolicy;
  policy.capacities[static_cast<std::size_t>(VS::Items::InventoryTable::kGem)] =
      300;
  auto gem = VS::test_support::InventoryGem();
  gem.attributes.strength = 70000;
  VS::Items::InventoryState state;
  state.gems.push_back({259, gem});
  state.order.gems = {259};
  VS::Items::ReplaceLiveInventory(
      VS::test_support::InventoryValue(VS::Items::InventoryModel::FromState(
          VS::test_support::InventoryCatalog(), policy, std::move(state))));
  fw::SessionShownItems().Show(VS::Items::LiveInventory());
  const auto previous = VS::test_support::InventoryHandle(
      VS::Items::LiveInventory(), VS::Items::InventoryTable::kGem, 259);
  fixture.Open(inv::UpdateLiveGemDetails);
  CHECK(fw::SessionEquipmentDetails().item == 260);
  CHECK(fw::SessionEquipmentDetails().primary[0] == 70000);
  auto replacement = VS::test_support::EmptyInventory();
  gem.attributes.strength = -90000;
  const auto current = VS::test_support::InventoryValue(replacement.Add(gem));
  VS::test_support::InventoryOk(replacement.SetOrder(
      VS::Items::InventoryTable::kGem, std::array{current}));
  VS::Items::ReplaceLiveInventory(std::move(replacement));
  fw::SessionShownItems().Show(VS::Items::LiveInventory());
  fixture.Open(inv::UpdateLiveGemDetails);
  CHECK_FALSE(VS::Items::LiveInventory().Check(previous).has_value());
  CHECK(fw::SessionEquipmentDetails().item == 1);
  CHECK(fw::SessionEquipmentDetails().primary[0] == -90000);
}

TEST_CASE("F02581 packed list selection enters the real gem controller",
          "[item-detail-dispatch-live][F02581]") {
  DispatchLiveFixture fixture;
  fixture.AddGems();
  CHECK(inv::UpdateLiveItemDetails(kGemDispatchEntry) == 0);
  CHECK(fixture.rows[31].item_page == 1);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().selected == 9);
  CHECK(VS::Menu::Inventory::exitToBattle == 0);
  fixture.IdleRows();
  CHECK(inv::UpdateLiveItemDetails(0) == 0);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().item == 48);
}

TEST_CASE(
    "F02581 ready details draw through the real framework cursor and font",
    "[item-detail-dispatch-live][F02581]") {
  DispatchLiveFixture fixture;
  fixture.AddGems();
  CHECK(inv::UpdateLiveItemDetails(kGemDispatchEntry) == 0);
  fixture.IdleRows();
  CHECK(inv::UpdateLiveItemDetails(0) == 0);
  fixture.IdleRows();
  fixture.ResetFrame();
  CHECK(inv::UpdateLiveItemDetails(0) == 0);
  CHECK(VS::Menu::Framework::SessionState().main_menu.cursor_color == 0);
  CHECK_FALSE(fixture.Sprites().empty());
}

TEST_CASE(
    "F02581 category-only continuation preserves an existing controller page",
    "[item-detail-dispatch-live][F02581]") {
  DispatchLiveFixture fixture;
  fixture.AddGems();
  CHECK(inv::UpdateLiveGemDetails((20 << 8) | 2) == 0);
  fixture.IdleRows();
  CHECK(inv::UpdateLiveGemDetails(0) == 0);
  CHECK(inv::UpdateLiveItemDetails(5) == 0);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().item == 1);
  CHECK(fixture.rows[31].item_page == 0);
}

TEST_CASE("F02581 normal close restores list commands and Ashley presentation",
          "[item-detail-dispatch-live][F02581]") {
  DispatchLiveFixture fixture;
  fixture.AddGems();
  CHECK(inv::UpdateLiveItemDetails(kGemDispatchEntry) == 0);
  fixture.IdleRows();
  CHECK(inv::UpdateLiveItemDetails(0) == 0);
  fixture.Wait(inv::UpdateLiveGemDetails);
  VS::Input::LiveControllerState().buttons.pressed = VS::Input::Cross;
  CHECK(inv::UpdateLiveItemDetails(0) == 0);
  VS::Input::LiveControllerState().buttons.pressed = 0;
  fixture.IdleRows();
  CHECK(inv::UpdateLiveItemDetails(0) == 1);
  CHECK(VS::Menu::Inventory::itemCategoryIconsEnabled == 1);
  CHECK(VS::Menu::Inventory::selectedItemCategoryIconOnTop == 0);
  CHECK(VS::Menu::Inventory::statusCommandState == 1);
  CHECK(VS::Menu::Inventory::AshleyPreview().render_state == 0);
}

TEST_CASE("F02581 battle close consumes the actual triangle return intent",
          "[item-detail-dispatch-live][F02581]") {
  DispatchLiveFixture fixture;
  fixture.AddGems();
  CHECK(inv::UpdateLiveItemDetails(kGemDispatchEntry) == 0);
  fixture.IdleRows();
  CHECK(inv::UpdateLiveItemDetails(0) == 0);
  fixture.Wait(inv::UpdateLiveGemDetails);
  VS::Input::LiveControllerState().buttons.pressed = VS::Input::Triangle;
  CHECK(inv::UpdateLiveItemDetails(0) == 0);
  VS::Input::LiveControllerState().buttons.pressed = 0;
  fixture.IdleRows();
  CHECK(inv::UpdateLiveItemDetails(0) == -2);
  CHECK(VS::Menu::Inventory::exitToBattle ==
        static_cast<int>(VS::Input::Triangle));
}
