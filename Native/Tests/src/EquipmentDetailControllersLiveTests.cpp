#include <cstdint>
#include <utility>

#include <catch2/catch_test_macros.hpp>

#include "Input/ControllerLive.hpp"
#include "Input/Pad.hpp"
#include "Items/InventoryLive.hpp"
#include "Menu/EquipmentDetailControllersLiveFixture.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Inventory/Inventory.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/GameFontLive.hpp"

namespace {
namespace inventory = VS::Menu::Inventory;
namespace fw = VS::Menu::Framework;
using equipment_detail_tests::LiveFixture;
constexpr int kShieldGemRows = static_cast<int>(VS::Items::kWeaponGemCount);
constexpr int kWeaponDetailRows = kShieldGemRows + 2;

void CheckInitialGripSlotCount(LiveFixture& fixture) {
  fixture.ResetFrame();
  CHECK(inventory::UpdateLiveGripDetails(0) == 0);
  const auto actual = fixture.Sprites();
  fixture.ResetFrame();
  fw::DrawLiveRowIcon(equipment_detail_tests::kCountIcon,
                      equipment_detail_tests::kCountIconX,
                      equipment_detail_tests::kCountIconY);
  VS::Render::DrawLiveCompactTextAt(VS::Render::OverlayLayer::kMenuFront,
                                    "X     2",
                                    {equipment_detail_tests::kCountTextX,
                                     equipment_detail_tests::kCountTextY},
                                    VS::Render::kCompactTextGray);
  const auto expected = fixture.Sprites();
  REQUIRE(expected.size() >= 3);
  CHECK(actual == expected);
  CHECK(fixture.CountLabel(actual) == "X     2");
  CHECK(VS::Menu::Inventory::selectedItemCategoryIconOnTop == 1);
}
}  // namespace

TEST_CASE("F02575 live initialization uses production weapon stats and layout",
          "[equipment-detail-controllers-live][F02575]") {
  LiveFixture fixture;
  fixture.AddWeapon();
  fixture.Open(inventory::UpdateLiveWeaponDetails);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().subtype == 1);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().item == 1);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().enabled_pages == 7);
  CHECK(fixture.rows[31].target0 == 16);
  CHECK(fixture.rows[20].target0 == 18);
  CHECK(VS::Menu::Inventory::AshleyPreview().y_offset == 5);
}

TEST_CASE(
    "F02575 live component rows use real blade grip and absent gem helpers",
    "[equipment-detail-controllers-live][F02575]") {
  LiveFixture fixture;
  fixture.AddWeapon();
  fixture.Open(inventory::UpdateLiveWeaponDetails);
  fixture.Wait(inventory::UpdateLiveWeaponDetails, kWeaponDetailRows);
  CHECK(fixture.rows[11].state == fw::RowState::kSlideX);
  CHECK(fixture.rows[12].state == fw::RowState::kSlideX);
  CHECK(fixture.rows[13].unselectable == 1);
  CHECK(fixture.rows[14].unselectable == 1);
  CHECK(fixture.rows[15].state == fw::RowState::kInactive);
  CHECK(fixture.rows[13].target0 == 169);
}

TEST_CASE("F02576 live blade stats retain sign and class affinity-only pages",
          "[equipment-detail-controllers-live][F02576]") {
  LiveFixture fixture;
  fixture.AddParts();
  fixture.Open(inventory::UpdateLiveBladeDetails);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().item == 16);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().enabled_pages == 3);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().subtype == 2);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().stats[0] == -3);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().stats[16] == 4);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().primary[0] == 9);
}

TEST_CASE(
    "F02576 live paging integrates real formatter selection and cursor memory",
    "[equipment-detail-controllers-live][F02576]") {
  LiveFixture fixture;
  fixture.AddParts();
  fixture.Open(inventory::UpdateLiveBladeDetails);
  fixture.Wait(inventory::UpdateLiveBladeDetails);
  VS::Input::LiveControllerState().buttons.repeat = VS::Input::R1;
  CHECK(inventory::UpdateLiveBladeDetails(0) == 0);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().item == 1);
  CHECK(VS::Menu::Framework::SessionMenuMemory()
            .inventory_cursors.positions[1]
            .page == 1);
  CHECK(fixture.rows[31].item_page == 2);
  CHECK(fixture.rows[20].selected == 1);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().primary[0] == 7);
}

TEST_CASE("F02577 live grip stats are type-only without requiring gem owners",
          "[equipment-detail-controllers-live][F02577]") {
  LiveFixture fixture;
  fixture.AddParts();
  fixture.Open(inventory::UpdateLiveGripDetails);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().subtype == 4);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().enabled_pages == 4);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().stats[33] == -2);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().primary[0] == 5);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().item == 1);
}

TEST_CASE(
    "F02577 production icon and compact font show mutable current slot count",
    "[equipment-detail-controllers-live][F02577]") {
  LiveFixture fixture;
  fixture.AddParts();
  fixture.Open(inventory::UpdateLiveGripDetails);
  fixture.Wait(inventory::UpdateLiveGripDetails);
  CheckInitialGripSlotCount(fixture);
  auto& owner = VS::Items::LiveInventory();
  const auto grip_handle = VS::test_support::InventoryHandle(
      owner, VS::Items::InventoryTable::kGrip);
  const auto* current_grip = owner.Grip(grip_handle);
  if (current_grip == nullptr) FAIL("missing grip fixture");
  auto grip = *current_grip;
  grip.gem_capacity = VS::Items::kWeaponGemCount;
  VS::test_support::InventoryOk(owner.Update(grip_handle, std::move(grip)));
  fixture.ResetFrame();
  CHECK(inventory::UpdateLiveGripDetails(0) == 0);
  CHECK(fixture.CountLabel(fixture.Sprites()) == "X     3");
}

TEST_CASE("F02577 exit draws current grip count through actual presentation",
          "[equipment-detail-controllers-live][F02577]") {
  LiveFixture fixture;
  fixture.AddParts();
  fixture.Open(inventory::UpdateLiveGripDetails);
  fixture.Wait(inventory::UpdateLiveGripDetails);
  fixture.ResetFrame();
  VS::Input::LiveControllerState().buttons.pressed = VS::Input::Triangle;
  CHECK(inventory::UpdateLiveGripDetails(0) == 0);
  CHECK(VS::Menu::Inventory::exitToBattle ==
        static_cast<int>(VS::Input::Triangle));
  CHECK(VS::Menu::Inventory::selectedItemCategoryIconOnTop == 2);
  const auto actual = fixture.Sprites();
  CHECK(actual.size() >= 3);
  CHECK(fixture.CountLabel(actual) == "X     2");
}

TEST_CASE("F02578 live shield initializes exactly three gem rows",
          "[equipment-detail-controllers-live][F02578]") {
  LiveFixture fixture;
  fixture.AddShield();
  fixture.Open(inventory::UpdateLiveShieldDetails);
  fixture.Wait(inventory::UpdateLiveShieldDetails, kShieldGemRows);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().subtype == 8);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().enabled_pages == 7);
  CHECK(fixture.rows[11].unselectable == 1);
  CHECK(fixture.rows[12].unselectable == 1);
  CHECK(fixture.rows[13].unselectable == 1);
  CHECK(fixture.rows[14].state == fw::RowState::kInactive);
}

TEST_CASE("F02578 live shield waits for real row idle before accepting exit",
          "[equipment-detail-controllers-live][F02578]") {
  LiveFixture fixture;
  fixture.AddShield();
  fixture.Open(inventory::UpdateLiveShieldDetails);
  fixture.Wait(inventory::UpdateLiveShieldDetails);
  VS::Input::LiveControllerState().buttons.pressed = VS::Input::Cross;
  CHECK(inventory::UpdateLiveShieldDetails(0) == 0);
  CHECK(VS::Menu::Inventory::selectedItemCategoryIconOnTop == 1);
  fixture.IdleRows();
  CHECK(inventory::UpdateLiveShieldDetails(0) == 0);
  CHECK(inventory::UpdateLiveShieldDetails(0) == 0);
  CHECK(VS::Menu::Inventory::selectedItemCategoryIconOnTop == 2);
  CHECK(VS::Menu::Inventory::exitToBattle == 0);
}
