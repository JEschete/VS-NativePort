#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <utility>

#include <catch2/catch_test_macros.hpp>

#include "Input/ControllerLive.hpp"
#include "Input/Pad.hpp"
#include "Items/InventoryLive.hpp"
#include "Menu/Framework/EquipmentDetailsLive.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Inventory/DetailsPoliciesLive.hpp"
#include "Menu/Inventory/Inventory.hpp"
#include "Menu/Inventory/ItemList.hpp"
#include "TestSupport/Inventory.hpp"

namespace {
namespace inventory = VS::Menu::Inventory;
namespace fw = VS::Menu::Framework;
constexpr int kSelectedRow = 20;

struct LiveFixture {
  std::span<VS::Menu::Framework::MenuRow> previous_rows =
      VS::Menu::Framework::SessionWorkspace().rows;
  VS::Menu::Framework::MenuMemory previous_memory =
      VS::Menu::Framework::SessionMenuMemory();
  VS::test_support::LiveInventoryScope previous_inventory;
  std::uint32_t previous_held = VS::Input::LiveControllerState().buttons.held;
  std::uint32_t previous_repeat =
      VS::Input::LiveControllerState().buttons.repeat;
  decltype(VS::Input::LiveControllerState().buttons.pressed) previous_pressed =
      VS::Input::LiveControllerState().buttons.pressed;
  int previous_preview = VS::Menu::Inventory::AshleyPreview().render_state;
  int previous_y = VS::Menu::Inventory::AshleyPreview().y_offset;
  int previous_return = VS::Menu::Inventory::exitToBattle;
  std::uint8_t previous_title = VS::Menu::Inventory::secondaryTitleEnabled;
  std::uint8_t previous_categories =
      VS::Menu::Inventory::itemCategoryIconsEnabled;
  std::uint8_t previous_command = VS::Menu::Inventory::statusCommandState;
  std::uint8_t previous_header =
      VS::Menu::Inventory::selectedItemCategoryIconOnTop;
  fw::EquipmentDetailsState previous_details = fw::SessionEquipmentDetails();
  std::array<fw::MenuRow, fw::kRowCount> rows{};

  LiveFixture() {
    VS::Menu::Framework::SessionWorkspace().rows = rows;
    VS::Input::LiveControllerState().buttons.held = 0;
    VS::Input::LiveControllerState().buttons.repeat = 0;
    VS::Input::LiveControllerState().buttons.pressed = 0;
    VS::Menu::Inventory::AshleyPreview().render_state = 0;
    VS::Menu::Inventory::AshleyPreview().y_offset = 5;
    VS::Menu::Inventory::secondaryTitleEnabled = 7;
    VS::Menu::Inventory::itemCategoryIconsEnabled = 8;
    VS::Menu::Inventory::statusCommandState = 9;
    fw::EndProgramState(fw::MenuProgram::kMainMenu);
  }

  ~LiveFixture() {
    VS::Menu::Framework::SessionWorkspace().rows = previous_rows;
    VS::Menu::Framework::SessionMenuMemory() = previous_memory;
    VS::Input::LiveControllerState().buttons.held = previous_held;
    VS::Input::LiveControllerState().buttons.repeat = previous_repeat;
    VS::Input::LiveControllerState().buttons.pressed = previous_pressed;
    VS::Menu::Inventory::AshleyPreview().render_state = previous_preview;
    VS::Menu::Inventory::AshleyPreview().y_offset = previous_y;
    VS::Menu::Inventory::exitToBattle = previous_return;
    VS::Menu::Inventory::secondaryTitleEnabled = previous_title;
    VS::Menu::Inventory::itemCategoryIconsEnabled = previous_categories;
    VS::Menu::Inventory::statusCommandState = previous_command;
    VS::Menu::Inventory::selectedItemCategoryIconOnTop = previous_header;
    fw::EndProgramState(fw::MenuProgram::kMainMenu);
    fw::SessionEquipmentDetails() = previous_details;
  }
};

auto MemoryBytes(const VS::Menu::Framework::MenuMemory& memory) {
  return std::bit_cast<
      std::array<std::uint8_t, sizeof(VS::Menu::Framework::MenuMemory)>>(
      memory);
}
}  // namespace

TEST_CASE("F02566 live panels need no row or actor owner",
          "[inventory-detail-helpers-live][F02566]") {
  LiveFixture fixture;
  VS::Menu::Framework::SessionWorkspace().rows = {};
  inventory::SetLivePanelVisibility(static_cast<char>(0xFF));
  CHECK(VS::Menu::Inventory::secondaryTitleEnabled == 0xFF);
  CHECK(VS::Menu::Inventory::itemCategoryIconsEnabled == 0xFF);
  CHECK(VS::Menu::Inventory::statusCommandState == 0xFF);
  CHECK(VS::Menu::Inventory::AshleyPreview().y_offset == 5);
}

TEST_CASE("F02567 live paging uses the production inventory count lazily",
          "[inventory-detail-helpers-live][F02567]") {
  LiveFixture fixture;
  VS::test_support::InventoryValue(
      VS::Items::LiveInventory().Deliver(VS::test_support::InventoryWeapon()));
  VS::test_support::InventoryValue(
      VS::Items::LiveInventory().Deliver(VS::test_support::InventoryWeapon()));
  VS::Input::LiveControllerState().buttons.repeat = VS::Input::L1;
  CHECK(inventory::PollLiveDetailsPaging(0, 0) == 1);
  VS::Input::LiveControllerState().buttons.repeat = VS::Input::R1;
  CHECK(inventory::PollLiveDetailsPaging(0, 1) == 0);
  VS::Input::LiveControllerState().buttons.held = VS::Input::L1 | VS::Input::R1;
  VS::Menu::Framework::SessionWorkspace().rows = {};
  CHECK(inventory::PollLiveDetailsPaging(-1, 17) == 17);
}

TEST_CASE("F02569 live transition integrates real framework row services",
          "[inventory-detail-helpers-live][F02569]") {
  LiveFixture fixture;
  fixture.rows[3].state = fw::RowState::kIdle;
  fixture.rows[32].state = fw::RowState::kIdle;
  char description[] = "old description";
  fixture.rows[kSelectedRow].sub_text = description;
  inventory::BeginLiveDetailsTransition(kSelectedRow);
  CHECK(fixture.rows[3].target0 == 320);
  CHECK(fixture.rows[32].state == fw::RowState::kIdle);
  CHECK(fixture.rows[31].state == fw::RowState::kSlideY);
  CHECK(fixture.rows[31].target0 == 18);
  CHECK(fixture.rows[kSelectedRow].state == fw::RowState::kSlideX);
  CHECK(fixture.rows[kSelectedRow].target0 == 155);
  CHECK(fixture.rows[kSelectedRow].selected == 1);
  CHECK(fixture.rows[kSelectedRow].sub_text == nullptr);
}

TEST_CASE("F02571 live layout uses real transition and stat page helpers",
          "[inventory-detail-helpers-live][F02571]") {
  LiveFixture fixture;
  inventory::InitializeLiveDetailsLayout(kSelectedRow, 7);
  CHECK(VS::Menu::Inventory::AshleyPreview().render_state == 1);
  CHECK(VS::Menu::Inventory::AshleyPreview().y_offset == 5);
  CHECK(VS::Menu::Inventory::secondaryTitleEnabled == 7);
  CHECK(VS::Menu::Inventory::itemCategoryIconsEnabled == 0);
  CHECK(VS::Menu::Inventory::statusCommandState == 0);
  CHECK(fixture.rows[31].w == 164);
  CHECK(fixture.rows[31].target0 == 16);
  CHECK(fixture.rows[kSelectedRow].target0 == 18);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().enabled_pages == 7);
}

TEST_CASE("F02573 live selection preserves the full cursor record and peers",
          "[inventory-detail-helpers-live][F02573]") {
  LiveFixture fixture;
  std::array<std::uint8_t, sizeof(VS::Menu::Framework::MenuMemory)> initial{};
  initial.fill(0xA5);
  VS::Menu::Framework::SessionMenuMemory() =
      std::bit_cast<VS::Menu::Framework::MenuMemory>(initial);
  auto& owner = VS::Items::LiveInventory();
  std::array<VS::Items::ItemHandle, VS::Items::kGemSlots> gems{};
  for (auto& gem : gems) {
    gem = VS::test_support::InventoryValue(
        owner.Add(VS::test_support::InventoryGem()));
  }
  VS::test_support::InventoryOk(
      owner.SetOrder(VS::Items::InventoryTable::kGem, gems));
  auto expected = VS::Menu::Framework::SessionMenuMemory();
  expected.inventory_cursors.positions[5].row = 0;
  expected.inventory_cursors.positions[5].page = 47;
  CHECK(inventory::SelectLiveDetailsItem(5, 47) == 48);
  CHECK(MemoryBytes(VS::Menu::Framework::SessionMenuMemory()) ==
        MemoryBytes(expected));
  std::swap(gems.front(), gems.back());
  VS::test_support::InventoryOk(
      owner.SetOrder(VS::Items::InventoryTable::kGem, gems));
  CHECK(inventory::SelectLiveDetailsItem(5, 47) == 1);
}

TEST_CASE("F02574 live close integrates rows and retains the source exit mask",
          "[inventory-detail-helpers-live][F02574]") {
  LiveFixture fixture;
  fixture.rows[31].state = fw::RowState::kIdle;
  fixture.rows[31].w = 164;
  VS::Input::LiveControllerState().buttons.pressed = VS::Input::Triangle;
  inventory::ExitLiveDetailsView(1);
  CHECK(fixture.rows[31].state == fw::RowState::kDismiss);
  CHECK(fixture.rows[31].target0 == -164);
  CHECK(VS::Menu::Inventory::selectedItemCategoryIconOnTop == 2);
  CHECK(VS::Menu::Inventory::exitToBattle ==
        static_cast<int>(VS::Input::Triangle));
  VS::Input::LiveControllerState().buttons.pressed = VS::Input::Circle;
  inventory::ExitLiveDetailsView(0);
  CHECK(VS::Menu::Inventory::exitToBattle == 0);
}
