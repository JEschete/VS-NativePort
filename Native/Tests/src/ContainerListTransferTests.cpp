#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/DiscLayout.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/ModuleData.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Input/Actions.hpp"
#include "Input/ControllerLive.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Menu/Container/ContainerDetailHelpersLive.hpp"
#include "Menu/Container/ContainerListTransfer.hpp"
#include "Menu/Container/ContainerListTransferLive.hpp"
#include "Menu/Container/ItemView.hpp"
#include "Menu/ContainerListTransferWorld.hpp"
#include "Menu/ContainerPendingRowsLiveFixture.hpp"
#include "Menu/ContainerPendingRowsWorld.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRowsLiveHost.hpp"
#include "Menu/Framework/OwnedScreensLive.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/OverlayLoadFixture.hpp"

namespace {
namespace world_data = container_list_transfer_tests;
namespace transfer = world_data::transfer;
namespace items = world_data::items;
namespace model = container_test_models;
namespace fw = VS::Menu::Framework;
using Table = items::InventoryTable;
using Category = items::ItemCategory;
using world_data::Event;
using world_data::Refused;
using world_data::TransferFlag;
using world_data::TransferSound;
using world_data::TransferStorage;
using world_data::TransferText;

// A MENUD.PRG reload ends the program's state.
void ReloadMenud() {
  VS::Menu::Framework::EndProgramState(
      VS::Menu::Framework::MenuProgram::kMenuD);
}
using world_data::World;
namespace rows_data = container_pending_rows_tests;
using transfer::ItemListState;
using transfer::ScreenState;
using transfer::TransferDirectionState;
using transfer::TransferTextLayer;

constexpr std::uint32_t kR1 = 0x8;
constexpr std::uint32_t kL1 = 0x4;
constexpr std::uint32_t kTriangle = 0x10;
constexpr std::uint32_t kCircle = 0x20;
constexpr std::uint32_t kCross = 0x40;
constexpr std::uint32_t kSquare = 0x80;
constexpr std::uint32_t kUp = 0x1000;
constexpr std::uint32_t kDown = 0x4000;
constexpr std::int32_t kExit = -2;
constexpr std::int32_t kCancel = -1;
constexpr std::uint8_t kWeaponToken = 1;
constexpr std::uint8_t kBladeToken = 2;
constexpr std::uint8_t kMiscToken = 7;
constexpr std::uint8_t kManageToken = 8;

std::int32_t List(ItemListState& state, World& world) {
  return transfer::UpdateItemList(0, state, world);
}
std::int32_t Direction(TransferDirectionState& state, World& world) {
  return transfer::UpdateTransferDirection(0, state, world);
}

items::ContainerStorage NamedRows() {
  const auto definitions = model::Catalog()->Definitions();
  std::vector<VS::Content::ItemDefinition> named(definitions.begin(),
                                                 definitions.end());
  for (auto& item : named) item.name = "text." + item.id;
  const auto catalog = std::make_shared<const VS::Content::ItemCatalog>(
      model::Take(VS::Content::ItemCatalog::Create(std::move(named))));
  rows_data::Records records;
  records.storage = items::ContainerStorage(model::Take(
      items::InventoryModel::Create(catalog, items::kStoragePolicy)));
  rows_data::Populate(records);
  return std::move(records.storage);
}
}  // namespace

TEST_CASE("F02951 weapon rows name the weapon record and report stat status",
          "[container-transfer][F02951]") {
  auto records = NamedRows();
  fw::LiveItemRowsHost host(records.items);
  const auto weapon = model::Handle(records.items, Table::kWeapon);
  const auto row = transfer::BuildWeaponRow(host, weapon, records, {});
  REQUIRE(row.status == items::ItemsStatus::kOk);
  REQUIRE(row.text.name ==
          std::optional(VS::Menu::Framework::TextRef{
              .source = VS::Menu::Framework::TextSource::kWeaponName,
              .item = weapon}));
  REQUIRE(row.text.help_id == "");
  CHECK(row.text.DetailLine().title == "text.equipment.base.dagger");
  CHECK(row.text.DetailLine().material == "text.equipment.material.bronze");
  REQUIRE(row.text.row_type != 0);
}

TEST_CASE("F02951 a stale native weapon handle is refused",
          "[container-transfer][F02951]") {
  auto records = NamedRows();
  fw::LiveItemRowsHost host(records.items);
  const auto weapon = model::Handle(records.items, Table::kWeapon);
  model::Accept(records.items.Remove(weapon));
  REQUIRE_THROWS_AS(transfer::BuildWeaponRow(host, weapon, records, {}),
                    std::out_of_range);
}

TEST_CASE("F02952 shield rows keep the formatted shield text",
          "[container-transfer][F02952]") {
  auto records = NamedRows();
  fw::LiveItemRowsHost host(records.items);
  const auto shield = model::Handle(records.items, Table::kShield);
  const auto row = transfer::BuildShieldRow(host, shield, records, {});
  CHECK_FALSE(row.name);
  REQUIRE(row.name_id == "text.shield.item-127");
  REQUIRE(row.help_id == "");
  CHECK(row.DetailLine().title == "text.equipment.base.shield");
  CHECK(row.DetailLine().material == "text.equipment.material.iron");
  REQUIRE(row.row_type != 0);
  const auto gem = model::Handle(records.items, Table::kGem);
  model::Accept(records.items.SetGems(shield, {gem}));
  const auto socketed = transfer::BuildShieldRow(host, shield, records, {});
  CHECK(socketed.name_id == row.name_id);
  CHECK(socketed.DetailLine() == row.DetailLine());
  REQUIRE(model::Take(records.items.Parent(gem)) == std::optional{shield});
}

TEST_CASE("F02986 initialization forgets the direction only on first entry",
          "[container-transfer][F02986]") {
  World world;
  TransferDirectionState state;
  world.direction = 2;
  REQUIRE(transfer::UpdateTransferDirection(1, state, world) == 0);
  REQUIRE(world.direction == 0);
  REQUIRE(state.step == 0);
  world.direction = 1;
  REQUIRE(transfer::UpdateTransferDirection(1, state, world) == 0);
  REQUIRE(world.direction == 1);

  TransferDirectionState remembered;
  world.cursor_memory = 1;
  REQUIRE(transfer::UpdateTransferDirection(1, remembered, world) == 0);
  REQUIRE(world.direction == 1);
  REQUIRE_FALSE(remembered.cursor_reset_pending);
}

TEST_CASE("F02986 places both direction rows", "[container-transfer][F02986]") {
  World world;
  TransferDirectionState state;
  REQUIRE(Direction(state, world) == 0);
  REQUIRE(Direction(state, world) == 0);
  REQUIRE(world.placements.size() == 2);
  REQUIRE(world.placements[0] ==
          transfer::MenuItemPlacement{10, 0x140, 0x22, 0x7E, 0,
                                      "text.transfer.remove"});
  REQUIRE(world.placements[1] ==
          transfer::MenuItemPlacement{11, 0x140, 0x32, 0x7E, 0,
                                      "text.transfer.store"});
  REQUIRE(world.events[0] == Event{"slide", 10, 0x200C2});
}

TEST_CASE("F02986 waits for idle rows after placing the direction rows",
          "[container-transfer][F02986]") {
  World world;
  TransferDirectionState state;
  static_cast<void>(Direction(state, world));
  static_cast<void>(Direction(state, world));
  world.idle = false;
  REQUIRE(Direction(state, world) == 0);
  REQUIRE(state.step == 2);
  world.idle = true;
  REQUIRE(Direction(state, world) == 0);
  REQUIRE(state.step == 3);
  REQUIRE(world.Count("draw-capacities") == 4);
}

TEST_CASE("F02986 Circle chooses, Cross cancels and Triangle leaves",
          "[container-transfer][F02986]") {
  World world;
  TransferDirectionState state{.step = 3};
  world.direction = 1;
  world.pressed = kCircle;
  REQUIRE(Direction(state, world) == 2);
  REQUIRE(world.sounds.back() == TransferSound::kSelect);
  REQUIRE(world.events[0] == Event{"row-selected", 10, 0});
  REQUIRE(world.events[1] == Event{"row-selected", 11, 1});
  world.pressed = kCross;
  REQUIRE(Direction(state, world) == kCancel);
  world.pressed = kTriangle;
  REQUIRE(Direction(state, world) == kExit);
  REQUIRE(world.Logged("clear-menu"));
  REQUIRE(world.events.back() == Event{"clear-menu", 40});
  REQUIRE_FALSE(world.Logged("draw-capacities"));
}

TEST_CASE("F02986 Up wraps to end transfer", "[container-transfer][F02986]") {
  World world;
  TransferDirectionState state{.step = 3};
  world.repeated = kUp;
  REQUIRE(Direction(state, world) == 0);
  REQUIRE(world.direction == 2);
  REQUIRE(world.sounds == std::vector{TransferSound::kChange});
  REQUIRE(world.messages.back() == "text.transfer.end.help");
  REQUIRE(state.ok_blink == 16);
  REQUIRE(world.Logged("cursor"));
  REQUIRE(world.events[2] == Event{"cursor", 0, 0x1A00B4});
}

TEST_CASE("F02986 the end transfer row blinks OK above the menu",
          "[container-transfer][F02986]") {
  World world;
  TransferDirectionState state{.step = 3};
  world.repeated = kUp;
  REQUIRE(Direction(state, world) == 0);
  REQUIRE(world.texts.size() == 1);
  REQUIRE(world.texts[0].text == "OK");
  REQUIRE(world.texts[0].xy == 0x4200C8);
  REQUIRE(world.texts[0].layer == TransferTextLayer::kAboveMenu);
}

TEST_CASE("F02986 opposite directions cancel and Down wraps forward once",
          "[container-transfer][F02986]") {
  World world;
  TransferDirectionState state{.step = 3};
  world.direction = 2;
  world.repeated = kUp | kDown;
  REQUIRE(Direction(state, world) == 0);
  REQUIRE(world.direction == 2);
  REQUIRE(world.sounds.empty());
  world.repeated = kDown;
  REQUIRE(Direction(state, world) == 0);
  REQUIRE(world.direction == 0);
  world.repeated = kDown;
  REQUIRE(Direction(state, world) == 0);
  REQUIRE(world.direction == 1);
  REQUIRE(world.messages.back() == "text.transfer.store.help");
}

TEST_CASE("F02987 opening the screen returns before drawing panels",
          "[container-transfer][F02987]") {
  World world;
  ScreenState state{.reopen_delay = 3, .capacity_slide = 4};
  std::uint8_t step = 0;
  REQUIRE(transfer::UpdateScreen(step, state, world) == 0);
  REQUIRE(step == 1);
  REQUIRE(state.reopen_delay == 0);
  REQUIRE(state.capacity_slide == 0);
  REQUIRE(world.events[0] == Event{"publish"});
  REQUIRE(world.events[1] == Event{"load-text", 1});
  REQUIRE(world.Logged("store-snapshot"));
  REQUIRE(world.Logged("snapshot-bag"));
  REQUIRE_FALSE(world.Logged("icons"));
}

TEST_CASE("F02987 icons draw once the item text has loaded",
          "[container-transfer][F02987]") {
  World world;
  ScreenState state;
  std::uint8_t step = 0;
  static_cast<void>(transfer::UpdateScreen(step, state, world));
  REQUIRE_FALSE(world.Logged("icons"));
  world.load_result = 1;
  REQUIRE(transfer::UpdateScreen(step, state, world) == 0);
  REQUIRE(step == 2);
  REQUIRE(world.Logged("icons"));
}

TEST_CASE("F02987 direction result 1 places the list title",
          "[container-transfer][F02987]") {
  World world;
  ScreenState state;
  std::uint8_t step = 3;
  REQUIRE(transfer::UpdateScreen(step, state, world) == 0);
  REQUIRE(step == 3);
  world.direction_result = 1;
  REQUIRE(transfer::UpdateScreen(step, state, world) == 0);
  REQUIRE(step == 4);
  REQUIRE(world.placements.front() ==
          transfer::MenuItemPlacement{0, 0xB4, 0x12, 0x8C, 8,
                                      "text.transfer.remove.heading"});
}

TEST_CASE("F02987 the list opens once the title rows are idle",
          "[container-transfer][F02987]") {
  World world;
  ScreenState state;
  std::uint8_t step = 4;
  world.idle = false;
  REQUIRE(transfer::UpdateScreen(step, state, world) == 0);
  REQUIRE(step == 4);
  world.idle = true;
  REQUIRE(transfer::UpdateScreen(step, state, world) == 0);
  REQUIRE(step == 5);
  REQUIRE(world.Logged("item-list"));
}

TEST_CASE("F02987 direction result 3 closes the screen",
          "[container-transfer][F02987]") {
  World world;
  ScreenState state;
  std::uint8_t step = 3;
  world.direction_result = 3;
  REQUIRE(transfer::UpdateScreen(step, state, world) == 0);
  REQUIRE(step == 6);
}

TEST_CASE("F02987 the list ends into a delayed direction menu",
          "[container-transfer][F02987]") {
  World world;
  ScreenState state;
  std::uint8_t step = 5;
  world.list_result = 1;
  REQUIRE(transfer::UpdateScreen(step, state, world) == 0);
  REQUIRE(step == 2);
  REQUIRE(state.reopen_delay == 5);
  REQUIRE(world.placements.front().text == "text.transfer.heading");
}

TEST_CASE("F02987 the direction menu reopens after the delay",
          "[container-transfer][F02987]") {
  World world;
  ScreenState state;
  std::uint8_t step = 5;
  world.list_result = 1;
  bool frames_ok = transfer::UpdateScreen(step, state, world) == 0;
  for (int frame = 0; frame < 5; ++frame) {
    frames_ok = frames_ok && transfer::UpdateScreen(step, state, world) == 0;
  }
  REQUIRE(frames_ok);
  REQUIRE_FALSE(world.Logged("direction-menu"));
  REQUIRE(transfer::UpdateScreen(step, state, world) == 0);
  REQUIRE(world.events.back().name != "direction-menu");
  REQUIRE(world.Count("direction-menu") == 1);
  REQUIRE(step == 3);
}

TEST_CASE("F02987 the list exit closes the screen",
          "[container-transfer][F02987]") {
  World world;
  ScreenState state;
  std::uint8_t step = 5;
  world.list_result = kExit;
  REQUIRE(transfer::UpdateScreen(step, state, world) == 0);
  REQUIRE(step == 6);
}

TEST_CASE("F02987 closing waits for the item text to unload",
          "[container-transfer][F02987]") {
  World world;
  ScreenState state{.result = 2};
  std::uint8_t step = 6;
  REQUIRE(transfer::UpdateScreen(step, state, world) == 0);
  REQUIRE(step == 6);
  REQUIRE(world.Logged("icons"));
}

TEST_CASE("F02987 closing reports an empty container",
          "[container-transfer][F02987]") {
  World world;
  ScreenState state{.result = 2};
  std::uint8_t step = 6;
  world.unload_ready = true;
  REQUIRE(transfer::UpdateScreen(step, state, world) == 0);
  REQUIRE(step == 0);
  REQUIRE(world.Count("rebuild-indices") == 7);
  REQUIRE(world.events.back() == Event{"return", 4});
  REQUIRE(world.Logged("container-empty"));
  REQUIRE(world.events[world.events.size() - 3] == Event{"container-empty", 1});
  REQUIRE_FALSE(world.Logged("icons"));
}

TEST_CASE("F02987 closing a stocked container reports it is not empty",
          "[container-transfer][F02987]") {
  World world;
  world.unload_ready = true;
  model::Take(
      world.Of(TransferStorage::kContainer).storage.items.Add(model::Misc(1)));
  ScreenState state{.result = static_cast<std::uint32_t>(kCancel)};
  std::uint8_t step = 6;
  REQUIRE(transfer::UpdateScreen(step, state, world) == 0);
  REQUIRE(world.events.back() == Event{"return", 1});
  REQUIRE(world.events[world.events.size() - 3] == Event{"container-empty", 0});
}

TEST_CASE("F02987 the pending header slides in with its transfer count",
          "[container-transfer][F02987]") {
  World world;
  ScreenState state;
  std::uint8_t step = 5;
  world.token = kManageToken;
  world.FlagRef(TransferFlag::kTitleVisible) = 1;
  world.FlagRef(TransferFlag::kBrowsingGadgetBag) = 1;
  auto& staging = world.Of(TransferStorage::kStaged).storage.items;
  world.pending = {model::Take(staging.Add(model::Blade())),
                   model::Take(staging.Add(model::Blade())),
                   model::Take(staging.Add(model::Misc()))};
  REQUIRE(transfer::UpdateScreen(step, state, world) == 0);
  REQUIRE(world.FlagRef(TransferFlag::kTitleSlide) == 1);
  REQUIRE(world.placements.size() == 1);
  REQUIRE(world.placements[0] ==
          transfer::MenuItemPlacement{0x1F, 0xB4 + 27, 0x22, 0x8C, 8,
                                      "text.transfer.pending.stored"});
  REQUIRE(world.Logged("counts"));
  REQUIRE(world.events[3] == Event{"counts", 0x1F, 0x30040});
  REQUIRE(world.events.back() == Event{"icons", 0, 0});

  world.pending.resize(65);
  REQUIRE_THROWS_AS(transfer::UpdateScreen(step, state, world), Refused);
}

namespace {
void PrepareControlsPrompt(World& world, ScreenState& state) {
  std::uint8_t step = 5;
  world.FlagRef(TransferFlag::kControlsMode) = 4;
  world.transferred_misc = 9;
  REQUIRE(transfer::UpdateScreen(step, state, world) == 0);
}
}  // namespace

TEST_CASE("F02987 the controls prompt slides in after refreshing misc",
          "[container-transfer][F02987]") {
  World world;
  ScreenState state;
  PrepareControlsPrompt(world, state);
  REQUIRE(world.events[3] == Event{"refresh-misc"});
  REQUIRE(world.FlagRef(TransferFlag::kControlsSlide) == 1);
  REQUIRE(state.capacity_slide == 1);
  REQUIRE(world.events[4] == Event{"prompt", 0x10 - 27, 0x26});
}

TEST_CASE("F02987 the controls prompt labels its rows",
          "[container-transfer][F02987]") {
  World world;
  ScreenState state;
  PrepareControlsPrompt(world, state);
  REQUIRE(world.texts[0].text == "STATUS");
  REQUIRE(world.texts[0].color == std::optional<std::uint32_t>(0x202020));
  REQUIRE(world.texts[2].text == "END");
  REQUIRE(world.texts[2].color == std::optional<std::uint32_t>(0x404040));
  REQUIRE(world.texts[3].text == "GADGET BAG");
  REQUIRE(world.texts.back().text == "MISC");
}

TEST_CASE("F02987 the controls prompt draws the capacity list",
          "[container-transfer][F02987]") {
  World world;
  ScreenState state;
  PrepareControlsPrompt(world, state);
  REQUIRE(world.Count("capacity") == 7);
  REQUIRE(world.events[world.events.size() - 2] == Event{"capacity", 15, 0});
  REQUIRE(world.events.back() == Event{"capacity", 16, 9});

  std::uint8_t step = 5;
  world.FlagRef(TransferFlag::kBrowsingGadgetBag) = 2;
  REQUIRE_THROWS_AS(transfer::UpdateScreen(step, state, world), Refused);
}

TEST_CASE("F02985 initialization selects the browsed storage",
          "[container-transfer][F02985]") {
  World world;
  ItemListState state{.step = 9};
  REQUIRE(transfer::UpdateItemList(2, state, world) == 0);
  REQUIRE(state.step == 1);
  REQUIRE(state.first_entry);
  REQUIRE(world.FlagRef(TransferFlag::kBrowsingGadgetBag) == 1);
  REQUIRE(world.events == std::vector<Event>{{"panel", 1},
                                             {"clear-category-memory"},
                                             {"clear-staged"},
                                             {"select-storages", 1}});
  world.events.clear();
  world.cursor_memory = 1;
  REQUIRE(transfer::UpdateItemList(1, state, world) == 0);
  REQUIRE(world.FlagRef(TransferFlag::kBrowsingGadgetBag) == 0);
  REQUIRE_FALSE(world.Logged("clear-category-memory"));
}

TEST_CASE("F02985 building an empty gadget bag category shows its message",
          "[container-transfer][F02985]") {
  World world;
  ItemListState state{.step = 1};
  world.FlagRef(TransferFlag::kBrowsingGadgetBag) = 1;
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 2);
  REQUIRE(state.category_empty);
  REQUIRE(world.messages.back() == "text.transfer.empty.gadget-bag");
  REQUIRE(world.Count("rebuild-indices") == 7);
  REQUIRE_FALSE(world.Logged("info-init"));
  world.token = kManageToken;
  state.step = 1;
  REQUIRE(List(state, world) == 0);
  REQUIRE(world.messages.back() == "text.transfer.empty.stored");
}

TEST_CASE("F02985 the first build restores the remembered rows",
          "[container-transfer][F02985]") {
  World world;
  world.FlagRef(TransferFlag::kBrowsingGadgetBag) = 1;
  world.token = kWeaponToken;
  world.item_rows = 3;
  ItemListState state{.step = 0, .first_entry = true};
  REQUIRE(List(state, world) == 0);
  REQUIRE_FALSE(state.category_empty);
  REQUIRE_FALSE(state.first_entry);
  REQUIRE(world.events.front() == Event{"info-init"});
  REQUIRE(world.Logged("restore-rows"));
  REQUIRE(world.Count("cursor-memory") == 1);
  REQUIRE(world.events[world.events.size() - 4] ==
          Event{"create-rows", 3, 0x19251});
}

TEST_CASE("F02985 later builds keep the cursor memory without restoring",
          "[container-transfer][F02985]") {
  World world;
  world.FlagRef(TransferFlag::kBrowsingGadgetBag) = 1;
  world.token = kWeaponToken;
  world.item_rows = 3;
  ItemListState state{.step = 0, .first_entry = true};
  static_cast<void>(List(state, world));
  world.events.clear();
  state.step = 1;
  REQUIRE(List(state, world) == 0);
  REQUIRE(world.Count("cursor-memory") == 2);
  REQUIRE_FALSE(world.Logged("restore-rows"));
  REQUIRE(world.cursor_memory == 0);
}

TEST_CASE("F02985 an empty category leaves or cancels",
          "[container-transfer][F02985]") {
  World world;
  ItemListState state{.step = 2, .category_empty = true};
  world.pressed = kTriangle;
  REQUIRE(List(state, world) == kExit);
  world.pressed = kCross;
  REQUIRE(List(state, world) == kCancel);
  world.sounds.clear();
  world.pressed = kSquare;
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 2);
  REQUIRE(world.sounds == std::vector{TransferSound::kInvalid});
}

TEST_CASE("F02985 an empty category with pending rows begins the transfer",
          "[container-transfer][F02985]") {
  World world;
  ItemListState state{.step = 2, .category_empty = true};
  world.pressed = kCross;
  world.pending = {model::Take(
      world.Of(TransferStorage::kStaged).storage.items.Add(model::Blade()))};
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 13);
  REQUIRE(world.token == 0);
  REQUIRE(world.events.back() == Event{"clear-menu", 0});
  state.step = 2;
  world.token = kManageToken;
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 15);
  REQUIRE(world.events.back() == Event{"confirmation", 1});
}

TEST_CASE("F02985 picking a row marks it", "[container-transfer][F02985]") {
  World world;
  ItemListState state{.step = 2};
  world.selected = 1;
  world.item_rows = 4;
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.selected_row == 2);
  REQUIRE(state.step == 6);
  REQUIRE(world.FlagRef(TransferFlag::kControlsMode) == 1);
  REQUIRE(world.Logged("mark-row"));
  REQUIRE(world.events[2] == Event{"mark-row", 1, 8});
  REQUIRE(world.events[3] == Event{"cursor-memory", 1});
  REQUIRE(world.events.back() == Event{"release-rows"});
}

TEST_CASE("F02985 picking a pending row undoes its transfer",
          "[container-transfer][F02985]") {
  World world;
  ItemListState state{.step = 2};
  world.selected = 1;
  world.item_rows = 4;
  world.token = kManageToken;
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 4);
  REQUIRE(world.events ==
          std::vector<Event>{{"undo", 1}, {"refresh-misc"}, {"clear-menu", 0}});
}

TEST_CASE("F02985 Square opens details for detail categories",
          "[container-transfer][F02985]") {
  World world;
  ItemListState state{.step = 2};
  world.pressed = kSquare;
  world.closed_cursor = 0x203;
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 7);
  REQUIRE(world.Logged("clear-icon"));
  REQUIRE(world.events.back() == Event{"details", 0x2040});
  REQUIRE(world.events[world.events.size() - 2] == Event{"clear-icon", 2});
}

TEST_CASE("F02985 Square is refused for misc and waits for idle rows",
          "[container-transfer][F02985]") {
  World world;
  ItemListState state{.step = 2};
  world.pressed = kSquare;
  world.closed_cursor = 0x203;
  world.token = kMiscToken;
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 2);
  REQUIRE(world.sounds.back() == TransferSound::kInvalid);
  REQUIRE(world.FlagRef(TransferFlag::kControlsMode) == 1);

  world.token = kWeaponToken;
  world.idle = false;
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 2);
  REQUIRE(world.FlagRef(TransferFlag::kControlsMode) == 2);
}

TEST_CASE("F02985 R1 switches category and waits for release",
          "[container-transfer][F02985]") {
  World world;
  ItemListState state{.step = 2};
  world.held = kR1;
  world.repeated = kR1;
  REQUIRE(List(state, world) == 0);
  REQUIRE(world.token == kBladeToken);
  REQUIRE(state.step == 3);
  REQUIRE(world.sounds.back() == TransferSound::kChange);
  REQUIRE(world.Logged("close-rows"));
  world.repeated = 0;
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 3);
  REQUIRE(world.token == kBladeToken);
}

TEST_CASE("F02985 releasing R1 rebuilds the switched category once",
          "[container-transfer][F02985]") {
  World world;
  ItemListState state{.step = 2};
  world.held = kR1;
  world.repeated = kR1;
  static_cast<void>(List(state, world));
  world.held = 0;
  world.repeated = 0;
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 2);
  REQUIRE(world.events.back() == Event{"release-rows"});
  REQUIRE(world.Logged("build-rows"));
  REQUIRE(std::ranges::count(world.events, Event{"build-rows", 1}) == 1);
}

TEST_CASE("F02985 L1 switches back and both shoulders keep the category",
          "[container-transfer][F02985]") {
  World world;
  world.token = kWeaponToken;
  ItemListState state{.step = 2};
  world.held = kL1;
  world.repeated = kL1;
  REQUIRE(List(state, world) == 0);
  REQUIRE(world.token == 0);
  world.held = kL1 | kR1;
  world.token = kWeaponToken;
  state.step = 2;
  REQUIRE(List(state, world) == 0);
  REQUIRE(world.token == kWeaponToken);
}

TEST_CASE("F02985 moving a row onto another swaps their order tokens",
          "[container-transfer][F02985]") {
  World world;
  auto& active = world.Of(TransferStorage::kActive).storage;
  const auto first = model::Take(active.items.Deliver(model::Weapon()));
  model::Take(active.items.Deliver(model::Weapon()));
  const auto third = model::Take(active.items.Deliver(model::Weapon()));
  active.RebuildOrders();
  const auto& order = active.Order(Category::kWeapon);
  ItemListState state{.step = 6, .selected_row = 1};
  world.selected = 2;
  REQUIRE(List(state, world) == 0);
  REQUIRE(order[0] == third);
  REQUIRE(order[2] == first);
  REQUIRE(state.step == 4);
}

TEST_CASE("F02985 the move cursor results choose the next step",
          "[container-transfer][F02985]") {
  World world;
  ItemListState state{.step = 6, .selected_row = 1};
  world.selected = 0;
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 8);
  state.step = 6;
  world.selected = -2;
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 0);
  state.step = 6;
  world.selected = -3;
  REQUIRE(List(state, world) == kExit);
  state.step = 6;
  world.selected = 704;
  REQUIRE_THROWS_AS(List(state, world), Refused);
}

namespace {
items::ContainerStorage& PrepareMiscMerge(World& world) {
  auto& active = world.Of(TransferStorage::kActive).storage;
  model::Take(active.items.Add(model::Misc(60)));
  model::Take(active.items.Add(model::Misc(70)));
  active.RebuildOrders();
  world.token = kMiscToken;
  world.selected = 1;
  return active;
}
}  // namespace

TEST_CASE("F02985 moving a misc stack onto the same item merges to 100",
          "[container-transfer][F02985]") {
  World world;
  auto& active = PrepareMiscMerge(world);
  ItemListState state{.step = 6, .selected_row = 1};
  REQUIRE(List(state, world) == 0);
  REQUIRE(active.items.Misc(model::Handle(active.items, Table::kMisc))->count ==
          100);
  REQUIRE(
      active.items.Misc(model::Handle(active.items, Table::kMisc, 1))->count ==
      30);
  REQUIRE(active.Order(Category::kMisc)[0].slot == 0);
}

TEST_CASE("F02985 merging misc stacks keeps full stacks and empties sources",
          "[container-transfer][F02985]") {
  World world;
  auto& active = PrepareMiscMerge(world);
  const auto first = model::Handle(active.items, Table::kMisc);
  const auto second = model::Handle(active.items, Table::kMisc, 1);
  model::Accept(active.items.Update(first, model::Misc(100)));
  model::Accept(active.items.Update(second, model::Misc(20)));
  ItemListState state{.step = 6, .selected_row = 1};
  REQUIRE(List(state, world) == 0);
  REQUIRE(active.items.Misc(first)->count == 100);
  REQUIRE(active.items.Misc(second)->count == 20);
  model::Accept(active.items.Update(first, model::Misc(30)));
  state.step = 6;
  REQUIRE(List(state, world) == 0);
  REQUIRE(active.items.Misc(first)->count == 50);
  REQUIRE_FALSE(active.items.Check(second).has_value());
}

TEST_CASE(
    "F02985 native merge never wraps or consumes an overfull stored stack",
    "[container-transfer][F02985]") {
  World world;
  auto& active = PrepareMiscMerge(world);
  const auto first = model::Handle(active.items, Table::kMisc);
  const auto second = model::Handle(active.items, Table::kMisc, 1);
  model::Accept(active.items.Update(first, model::Misc(255)));
  ItemListState state{.step = 6, .selected_row = 1};
  REQUIRE(List(state, world) == 0);
  CHECK(active.items.Misc(first)->count == 255);
  CHECK(active.items.Misc(second)->count == 70);
  model::Accept(active.items.Update(first, model::Misc(30)));
  model::Accept(active.items.Update(second, model::Misc(255)));
  state.step = 6;
  REQUIRE(List(state, world) == 0);
  CHECK(active.items.Misc(first)->count == 100);
  CHECK(active.items.Misc(second)->count == 185);
}

namespace {
items::ContainerStorage& PrepareStoredWeapon(World& world) {
  auto& active = world.Of(TransferStorage::kActive).storage;
  model::Take(active.items.Deliver(model::Weapon()));
  active.RebuildOrders();
  return active;
}
}  // namespace

TEST_CASE("F02985 a stored weapon offers transfer, discard and sort",
          "[container-transfer][F02985]") {
  World world;
  PrepareStoredWeapon(world);
  ItemListState state{.step = 8, .selected_row = 1};
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 9);
  REQUIRE(world.action_menu.has_value());
  if (!world.action_menu) return;
  const auto& menu = *world.action_menu;
  REQUIRE(menu.count == 3);
  REQUIRE(menu.menu == 0x59);
  REQUIRE(menu.texts ==
          std::vector<TransferText>{
              "text.transfer.action.remove", "text.transfer.action.remove.help",
              "text.equipment.item.discard", "text.equipment.item.discard.help",
              "text.equipment.item.sort", "text.equipment.item.sort.help"});
  REQUIRE(menu.types == std::vector<std::int32_t>{0, 0, 0, 0});
  REQUIRE(state.action_ids == std::array<std::uint8_t, 8>{0, 1, 3, 5});
  REQUIRE(world.events.front() == Event{"capacity-error", 0, 0});
}

TEST_CASE("F02985 an equipped bag weapon disables transfer and discard",
          "[container-transfer][F02985]") {
  World world;
  auto& active = PrepareStoredWeapon(world);
  active = model::Storage(items::kCarriedPolicy, active.items.State());
  model::Accept(active.items.SetEquipped(
      model::Handle(active.items, Table::kWeapon), true));
  world.FlagRef(TransferFlag::kBrowsingGadgetBag) = 1;
  ItemListState state{.step = 8, .selected_row = 1};
  REQUIRE(List(state, world) == 0);
  REQUIRE(world.action_menu.has_value());
  if (!world.action_menu) return;
  REQUIRE(world.action_menu->texts[0] ==
          TransferText{"text.transfer.action.store"});
  REQUIRE(world.action_menu->texts[1] ==
          TransferText{"text.transfer.restriction.equipped"});
  REQUIRE(world.action_menu->texts[3] == "text.equipment.discard.equipped");
  REQUIRE(world.action_menu->types == std::vector<std::int32_t>{1, 1, 0, 0});
}

namespace {
items::ContainerStorage& PrepareMiscRow(World& world, std::uint16_t id) {
  auto& active = world.Of(TransferStorage::kActive).storage;
  const auto definition = model::Catalog()->FindLegacy(id);
  if (!definition) throw std::invalid_argument("missing misc test definition");
  model::Take(active.items.Add(items::MiscItem{
      .definition = model::Catalog()->Get(*definition)->id, .count = 1}));
  active.RebuildOrders();
  world.token = kMiscToken;
  return active;
}
}  // namespace

TEST_CASE("F02985 misc rows block key items", "[container-transfer][F02985]") {
  World world;
  PrepareMiscRow(world, 0x1CA);
  ItemListState state{.step = 8, .selected_row = 1};
  REQUIRE(List(state, world) == 0);
  REQUIRE(world.action_menu.has_value());
  if (!world.action_menu) return;
  const auto& menu = *world.action_menu;
  REQUIRE(menu.count == 4);
  REQUIRE(menu.texts[1] ==
          TransferText{"text.transfer.restriction.prohibited"});
  REQUIRE(menu.texts[3] == "text.equipment.discard.forbidden");
  REQUIRE(menu.texts[5] == "text.equipment.discard.forbidden");
  REQUIRE(menu.types == std::vector<std::int32_t>{1, 1, 1, 0});
  REQUIRE(state.action_ids == std::array<std::uint8_t, 8>{0, 1, 3, 4, 5});
}

TEST_CASE("F02985 misc rows offer a single discard",
          "[container-transfer][F02985]") {
  World world;
  PrepareMiscRow(world, 323);
  ItemListState state{.step = 8, .selected_row = 1};
  REQUIRE(List(state, world) == 0);
  REQUIRE(world.action_menu.has_value());
  if (!world.action_menu) return;
  REQUIRE(world.action_menu->types == std::vector<std::int32_t>{0, 0, 0, 0});
  REQUIRE(world.action_menu->texts[1] ==
          TransferText{"text.transfer.action.remove.help"});
  REQUIRE(world.Logged("preview-misc"));
  REQUIRE(world.events.back() == Event{"capacity-error", 6, 0});
}

namespace {
ItemListState PrepareChosenActions(World& world) {
  world.Of(TransferStorage::kActive).storage =
      model::Storage(items::kStoragePolicy, model::SparseWeapon(3, 0, 0));
  return {.step = 9, .selected_row = 1, .action_ids = {0, 1, 3, 5, 0, 0, 0, 0}};
}
}  // namespace

TEST_CASE("F02985 the transfer action stages the chosen row",
          "[container-transfer][F02985]") {
  World world;
  auto state = PrepareChosenActions(world);
  REQUIRE(List(state, world) == 0);
  REQUIRE_FALSE(world.Logged("fly-out"));
  world.action_result = 0;
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 4);
  REQUIRE(world.Logged("stage"));
  REQUIRE(world.events[world.events.size() - 2] == Event{"stage", 0, 3});
}

TEST_CASE("F02985 the discard and sort actions open their dialogs",
          "[container-transfer][F02985]") {
  World world;
  auto state = PrepareChosenActions(world);
  world.action_result = 1;
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 11);
  REQUIRE(world.events.back() == Event{"discard", 4});
  state.step = 9;
  world.action_result = 2;
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 12);
  REQUIRE(world.events.back() == Event{"sort", 1});
}

TEST_CASE("F02985 leaving the action menu and an unknown choice",
          "[container-transfer][F02985]") {
  World world;
  auto state = PrepareChosenActions(world);
  world.action_result = -2;
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 0);
  state.step = 9;
  world.action_result = -3;
  REQUIRE(List(state, world) == kExit);
  REQUIRE(world.events.back() == Event{"info-dismiss"});
  state.step = 9;
  world.action_result = 7;
  REQUIRE_THROWS_AS(List(state, world), Refused);
}

namespace {
items::ContainerStorage& PrepareParentJump(World& world) {
  auto& active = world.Of(TransferStorage::kActive).storage;
  for (std::uint16_t slot = 0; slot < 20; ++slot) {
    model::Take(active.items.Deliver(model::Weapon()));
  }
  active.RebuildOrders();
  active.SetOrder(Category::kBlade,
                  std::array{model::Handle(active.items, Table::kBlade, 19)});
  world.token = kBladeToken;
  return active;
}
}  // namespace

TEST_CASE("F02985 jumping to a parent weapon waits then selects its page",
          "[container-transfer][F02985]") {
  World world;
  PrepareParentJump(world);
  ItemListState state{.step = 10, .selected_row = 1};
  world.idle = false;
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 10);
  world.idle = true;
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 1);
  REQUIRE(world.token == kWeaponToken);
  REQUIRE(world.events.back() == Event{"category-cursor", 0, 7 * 0x100 + 12});
}

TEST_CASE("F02985 jumping to earlier parents selects their page and row",
          "[container-transfer][F02985]") {
  World world;
  auto& active = PrepareParentJump(world);
  ItemListState state{.step = 10, .selected_row = 1};
  active.SetOrder(Category::kBlade,
                  std::array{model::Handle(active.items, Table::kBlade, 9)});
  REQUIRE(List(state, world) == 0);
  REQUIRE(world.events.back() == Event{"category-cursor", 0, 1 * 0x100 + 8});

  world.token = kBladeToken;
  state.step = 10;
  active.SetOrder(Category::kBlade,
                  std::array{model::Handle(active.items, Table::kBlade, 2)});
  REQUIRE(List(state, world) == 0);
  REQUIRE(world.events.back() == Event{"category-cursor", 0, 0x200});
}

TEST_CASE("F02985 confirming commits each pending transfer once",
          "[container-transfer][F02985]") {
  World world;
  auto& staged = world.Of(TransferStorage::kStaged).storage.items;
  const auto blade = model::Take(staged.Add(model::Blade()));
  const auto misc = model::Take(staged.Add(model::Misc()));
  world.pending = {blade, misc};
  world.confirmation_result = 1;
  ItemListState state{.step = 15};
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 17);
  const auto& receiving = world.Of(TransferStorage::kOther).storage.items;
  REQUIRE(receiving.State().blades.size() == 1);
  REQUIRE(receiving.State().misc.size() == 1);
  REQUIRE(staged.State().blades.empty());
  REQUIRE(staged.State().misc.empty());
  REQUIRE(world.pending.empty());
  REQUIRE(world.Count("rebuild-indices") == 7);
}

TEST_CASE("F02985 committed transfers finish once the rows are idle",
          "[container-transfer][F02985]") {
  World world;
  ItemListState state{.step = 17};
  world.idle = false;
  REQUIRE(List(state, world) == 0);
  world.idle = true;
  REQUIRE(List(state, world) == 1);
}

TEST_CASE(
    "F02985 confirmation refuses invalid pending handles without mutation",
    "[container-transfer][F02985]") {
  World world;
  world.confirmation_result = 1;
  world.pending = {items::ItemHandle{}};
  ItemListState state{.step = 15};
  REQUIRE_THROWS_AS(List(state, world), Refused);
  REQUIRE(world.Of(TransferStorage::kOther).storage.items.State() ==
          items::InventoryState{});
  world.pending = {model::Take(
      world.Of(TransferStorage::kActive).storage.items.Add(model::Misc()))};
  state.step = 15;
  REQUIRE_THROWS_AS(List(state, world), Refused);

  world.confirmation_result = -1;
  state.step = 15;
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 5);
  world.confirmation_result = kExit;
  state.step = 15;
  REQUIRE(List(state, world) == kExit);
}

TEST_CASE("F02985 the discard dialog returns to the rebuilt list",
          "[container-transfer][F02985]") {
  World world;
  ItemListState state{.step = 11};
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 11);
  world.discard_result = 1;
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 4);
  REQUIRE(world.Logged("info-init"));
}

TEST_CASE("F02985 leaving the sort dialog leaves the list",
          "[container-transfer][F02985]") {
  World world;
  ItemListState state{.step = 12};
  world.sort_result = kExit;
  REQUIRE(List(state, world) == kExit);
  REQUIRE_FALSE(world.Logged("info-init"));
}

TEST_CASE("F02985 an emptied list asks to confirm the transfer",
          "[container-transfer][F02985]") {
  World world;
  ItemListState state{.step = 13};
  world.item_rows = 0;
  world.FlagRef(TransferFlag::kBrowsingGadgetBag) = 1;
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 14);
  REQUIRE(world.messages.back() == "text.transfer.empty.stored");
  REQUIRE(List(state, world) == 0);
  REQUIRE(state.step == 15);
  REQUIRE(world.events.back() == Event{"confirmation", 1});
}

namespace {
namespace live = container_pending_rows_live_tests;
using LiveFixture = live::PendingRowsLiveFixture;

struct DirectionFrame {
  int result = 0;
  std::uint16_t selection = 0;
  std::array<std::int16_t, 2> x{};
  std::array<std::uint8_t, 2> selected{};
  friend bool operator==(const DirectionFrame&,
                         const DirectionFrame&) = default;
};

constexpr int kDirectionFrames = 40;
constexpr std::size_t kFirstDirectionRow = 10;

void PressForFrame(int frame) {
  constexpr int kDownFrame = 24;
  constexpr int kUpFrame = 27;
  constexpr int kCircleFrame = 31;
  VS::Input::LiveControllerState().buttons.repeat =
      frame == kDownFrame ? static_cast<int>(kDown)
      : frame == kUpFrame ? static_cast<int>(kUp)
                          : 0;
  VS::Input::LiveControllerState().buttons.pressed =
      frame == kCircleFrame ? static_cast<int>(kCircle) : 0;
}

template <typename Entry>
std::vector<DirectionFrame> RunDirection(Entry entry) {
  LiveFixture fixture;
  VS::Menu::Framework::ResetLiveMainMenuStatics();
  VS::Menu::Framework::SessionMenuMemory().direction_selection = 1;
  std::vector<DirectionFrame> frames;
  frames.push_back(
      {entry(1),
       VS::Menu::Framework::SessionMenuMemory().direction_selection,
       {},
       {}});
  for (int frame = 0; frame < kDirectionFrames; ++frame) {
    fixture.Frame();
    PressForFrame(frame);
    DirectionFrame record{};
    record.result = entry(0);
    record.selection =
        VS::Menu::Framework::SessionMenuMemory().direction_selection;
    for (std::size_t row = 0; row < 2; ++row) {
      const auto& item = fixture.rows.at(kFirstDirectionRow + row);
      record.x.at(row) = item.x;
      record.selected.at(row) = item.selected;
    }
    frames.push_back(record);
  }
  return frames;
}
}  // namespace

TEST_CASE("F02951 F02952 live rows store their text in the caller buffer",
          "[container-transfer-live][F02951][F02952]") {
  LiveFixture fixture;
  auto& storage = fixture.containers.storage->container;
  storage = NamedRows();
  fw::LiveItemRowsHost host(storage.items);
  for (const auto address : {0x801041E0U, 0x8010425CU}) {
    CHECK(VS::Content::ResolveModuleAddress(VS::Content::ModuleSymbols(),
                                            "MENU/MENUD.PRG",
                                            address) == nullptr);
  }
  for (const auto table : {Table::kWeapon, Table::kShield}) {
    const auto item = model::Handle(storage.items, table);
    const auto expected = model::Take(host.DetailRow(item));
    const auto category = static_cast<int>(items::ContainerCategory(item));
    for (int pass = 0; pass < 2; ++pass) {
      REQUIRE(fixture.Build(category) == 1);
      const auto& row = fixture.workspace.texts.front();
      CHECK(fixture.workspace.types.front() ==
            static_cast<int>(expected.row_type));
      CHECK(row.help_id == expected.View().help_id);
      CHECK(row.description.empty());
      CHECK(row.detail == expected.detail);
      REQUIRE_FALSE(row.detail.empty());
      if (table == Table::kWeapon) {
        const auto& name = storage.items.Weapon(item)->name;
        CHECK(expected.name.data() == name.data());
        REQUIRE(row.name.data() == fixture.workspace.names.front().data());
        REQUIRE(row.name.size() >= name.size());
        CHECK(std::ranges::equal(std::as_bytes(row.name.first(name.size())),
                                 std::as_bytes(std::span(name))));
      } else {
        CHECK(row.name.empty());
        CHECK(row.name_id == "text.shield.item-127");
        CHECK(row.name_id.data() ==
              fixture.workspace.labels.front().name.data());
      }
    }
  }
}

TEST_CASE("F02951 F02952 live rows refuse missing outputs and records",
          "[container-transfer-live][F02951][F02952]") {
  auto storage = NamedRows();
  const auto other = NamedRows();
  fw::LiveItemRowsHost host(storage.items);
  fw::LiveItemRowsHost foreign(other.items);
  const auto before = storage.items.State();
  const auto weapon = model::Handle(storage.items, Table::kWeapon);
  const auto shield = model::Handle(storage.items, Table::kShield);
  REQUIRE_THROWS_AS(transfer::BuildWeaponRow(foreign, weapon, storage, {}),
                    std::out_of_range);
  REQUIRE_THROWS_AS(transfer::BuildShieldRow(foreign, shield, storage, {}),
                    std::out_of_range);
  REQUIRE_THROWS_AS(transfer::BuildWeaponRow(host, {}, storage, {}),
                    std::out_of_range);
  REQUIRE_THROWS_AS(transfer::BuildShieldRow(host, {}, storage, {}),
                    std::out_of_range);
  CHECK_FALSE(foreign.DetailRow(weapon));
  CHECK_FALSE(foreign.DetailRow(shield));
  CHECK(storage.items.State() == before);
}

TEST_CASE("F02986 live direction menu replays after its MENUD reset",
          "[container-transfer-live][F02986]") {
  ReloadMenud();
  const auto expected = RunDirection(transfer::LiveUpdateTransferDirection);
  ReloadMenud();
  const auto actual = RunDirection(transfer::LiveUpdateTransferDirection);
  ReloadMenud();
  REQUIRE(actual == expected);
  REQUIRE(std::ranges::count_if(actual, [](const DirectionFrame& frame) {
            return frame.result > 0;
          }) == 1);
}

TEST_CASE("F02986 live reset restores the first-entry direction reset",
          "[container-transfer-live][F02986]") {
  LiveFixture fixture;
  live::equipment::ValueRestore<std::uint8_t> memory{
      VS::Input::LiveSettings().cursor_memory};
  VS::Input::LiveSettings().cursor_memory = 0;
  ReloadMenud();
  VS::Menu::Framework::SessionMenuMemory().direction_selection = 2;
  REQUIRE(transfer::LiveUpdateTransferDirection(1) == 0);
  REQUIRE(VS::Menu::Framework::SessionMenuMemory().direction_selection == 0);
  VS::Menu::Framework::SessionMenuMemory().direction_selection = 2;
  REQUIRE(transfer::LiveUpdateTransferDirection(1) == 0);
  REQUIRE(VS::Menu::Framework::SessionMenuMemory().direction_selection == 2);
  ReloadMenud();
  REQUIRE(transfer::LiveUpdateTransferDirection(1) == 0);
  REQUIRE(VS::Menu::Framework::SessionMenuMemory().direction_selection == 0);
  ReloadMenud();
}

struct ListFrame {
  int result = 0;
  std::vector<std::array<int, 4>> rows;
  friend bool operator==(const ListFrame&, const ListFrame&) = default;
};

template <typename Entry>
std::vector<ListFrame> RunItemList(Entry entry) {
  constexpr int kListFrames = 12;
  constexpr std::size_t kOutsideBytes = 4096;
  constexpr std::byte kCanary{0xA5};
  LiveFixture fixture;
  std::vector<std::byte> backing(live::kHeapBytes + kOutsideBytes, kCanary);
  VS::Core::Memory::ScopedLiveGameHeap bounded{
      std::span(backing).first(live::kHeapBytes)};
  fixture.AddMisc();
  std::vector<ListFrame> frames;
  frames.push_back({entry(1), {}});
  VS::Menu::Framework::SessionMenuMemory().container_cursors.category =
      kMiscToken;
  const auto guard_before = VS::Core::Memory::DamagedLiveHeapGuardCount();
  for (int frame = 0; frame < kListFrames; ++frame) {
    ListFrame record{entry(0), {}};
    for (const auto& row : fixture.rows) {
      record.rows.push_back(
          {static_cast<int>(row.state), row.x, row.y, row.selected});
    }
    frames.push_back(record);
    fixture.Frame();
  }
  CHECK(VS::Core::Memory::DamagedLiveHeapGuardCount() == guard_before);
  CHECK(std::ranges::all_of(std::span(backing).subspan(live::kHeapBytes),
                            [](std::byte value) { return value == kCanary; }));
  return frames;
}

TEST_CASE("F02985 live item list replays after its MENUD reset",
          "[container-transfer-live][F02985]") {
  ReloadMenud();
  const auto expected = RunItemList(transfer::LiveUpdateItemList);
  ReloadMenud();
  const auto actual = RunItemList(transfer::LiveUpdateItemList);
  ReloadMenud();
  REQUIRE(actual == expected);
  REQUIRE(std::ranges::any_of(actual.back().rows, [](const auto& row) {
    return row[0] != static_cast<int>(VS::Menu::Framework::RowState::kInactive);
  }));
}
TEST_CASE("F02985 F02987 live entries refuse missing storage and steps",
          "[container-transfer-live][F02985][F02987]") {
  LiveFixture fixture;
  ReloadMenud();
  live::equipment::ValueRestore<VS::Menu::container::InventoryStorage*> storage{
      VS::Menu::Framework::SessionContainer().storage};
  VS::Menu::Framework::SessionContainer().storage = nullptr;
  REQUIRE(transfer::LiveUpdateItemList(1) == 0);
  REQUIRE(transfer::LiveUpdateScreen(nullptr) == 0);
  ReloadMenud();
}

namespace {
using VS::Content::DiscFile;
using VS::Content::disc::LocateAs;
constexpr auto kMenu2Program = LocateAs<DiscFile>("MENU/MENU2.PRG");
constexpr auto kMenudProgram = LocateAs<DiscFile>("MENU/MENUD.PRG");

// The menu framework's own transfer screen, driven as UpdateMainMenu
// dispatches menu 14 through submenu state 14.
struct ContainerOwnerFixture : LiveFixture {
  static constexpr int kStateIndex = 14;
  static constexpr std::uint8_t kOpen = 0;
  static constexpr std::uint8_t kOpenDirection = 2;
  static constexpr std::uint8_t kDirection = 3;
  static constexpr std::uint8_t kOpenList = 4;
  static constexpr std::uint8_t kList = 5;
  static constexpr std::uint8_t kClose = 6;
  static constexpr std::uint16_t kRemembered = 2;

  live::equipment::ValueRestore<std::uint8_t> saved_state{
      VS::Menu::Framework::SessionState().submenu_states[kStateIndex]};
  live::equipment::ValueRestore<std::uint8_t> saved_memory{
      VS::Input::LiveSettings().cursor_memory};
  std::uint64_t refusals = transfer::RefusedLiveContainerTransferCount();

  ContainerOwnerFixture() {
    VS::Menu::Framework::DestroyLiveMenuScreens();
    ReloadMenud();
    VS::Input::LiveSettings().cursor_memory = 0;
  }
  ~ContainerOwnerFixture() {
    VS::Menu::Framework::DestroyLiveMenuScreens();
    ReloadMenud();
  }
  ContainerOwnerFixture(const ContainerOwnerFixture&) = delete;
  ContainerOwnerFixture& operator=(const ContainerOwnerFixture&) = delete;
  ContainerOwnerFixture(ContainerOwnerFixture&&) = delete;
  ContainerOwnerFixture& operator=(ContainerOwnerFixture&&) = delete;

  // One framework frame from `step` with `buttons` held.
  std::uint8_t Run(std::uint8_t step, std::uint32_t buttons = 0) {
    Frame(buttons);
    VS::Menu::Framework::SessionState().submenu_states[kStateIndex] =
        static_cast<char>(step);
    REQUIRE(VS::Menu::Framework::RunLiveSubmenu(
                static_cast<int>(VS::Menu::Framework::Submenu::kContainer),
                kStateIndex) == 0);
    return static_cast<std::uint8_t>(
        VS::Menu::Framework::SessionState().submenu_states[kStateIndex]);
  }

  // Opens the direction menu with a remembered direction; returns whether
  // the entry forgot it.
  bool OpenDirectionForgets() {
    VS::Menu::Framework::SessionMenuMemory().direction_selection = kRemembered;
    REQUIRE(Run(kOpenDirection) == kDirection);
    return VS::Menu::Framework::SessionMenuMemory().direction_selection == 0;
  }

  // The module's own controllers have not been entered.
  static bool ModuleUntouched() {
    VS::Menu::Framework::SessionMenuMemory().direction_selection = kRemembered;
    REQUIRE(transfer::LiveUpdateTransferDirection(1) == 0);
    const bool forgot =
        VS::Menu::Framework::SessionMenuMemory().direction_selection == 0;
    ReloadMenud();
    return forgot;
  }

  // The first framework entry creates the screen, which forgets the
  // remembered direction once.
  transfer::TransferScreenState& Enter() {
    REQUIRE(VS::Menu::Framework::LiveContainerScreen() == nullptr);
    REQUIRE(OpenDirectionForgets());
    transfer::TransferScreenState* const owned =
        VS::Menu::Framework::LiveContainerScreen();
    REQUIRE(owned != nullptr);
    REQUIRE_FALSE(owned->direction.cursor_reset_pending);
    return *owned;
  }

  void RunDirectionFrames(int frames) {
    for (int frame = 0; frame < frames; ++frame) {
      REQUIRE(Run(kDirection) == kDirection);
    }
  }

  // `owned` is still the framework's screen and nothing was refused.
  void CheckOwned(const transfer::TransferScreenState& owned) const {
    CHECK(VS::Menu::Framework::LiveContainerScreen() == &owned);
    CHECK(transfer::RefusedLiveContainerTransferCount() == refusals);
  }
};
}  // namespace

TEST_CASE("The framework container screen owns its transfer controllers",
          "[container-transfer-live][container-owner][F02986][F02987]") {
  ContainerOwnerFixture fixture;
  transfer::TransferScreenState& owned = fixture.Enter();
  CHECK(ContainerOwnerFixture::ModuleUntouched());
  fixture.RunDirectionFrames(4);
  CHECK(owned.direction.step != 0);
  owned.screen.reopen_delay = 2;
  REQUIRE(fixture.Run(ContainerOwnerFixture::kOpenDirection) ==
          ContainerOwnerFixture::kOpenDirection);
  CHECK(owned.screen.reopen_delay == 1);
  fixture.CheckOwned(owned);
}

// MENUD browses no storage until a direction is chosen, so the screen's first
// frames run without one; they once refused every frame (#565).
TEST_CASE("The framework container screen opens before a storage is browsed",
          "[container-transfer-live][container-owner][F02987]") {
  ContainerOwnerFixture fixture;
  live::equipment::ValueRestore<items::ContainerStorage*> active{
      VS::Menu::container::containerData};
  live::equipment::ValueRestore<items::ContainerStorage*> other{
      VS::Menu::container::otherStorage};
  live::equipment::ValueRestore<std::uint8_t> title{
      VS::Menu::container::categoryTitleVisible};
  live::equipment::ValueRestore<std::uint8_t> icons{
      VS::Menu::container::categoryIconsVisible};
  live::equipment::ValueRestore<std::uint8_t> controls{
      VS::Menu::container::controlsPanelMode};
  live::equipment::ValueRestore<std::uint8_t> title_slide{
      VS::Menu::container::categoryTitleSlideStep};
  live::equipment::ValueRestore<std::uint8_t> icons_slide{
      VS::Menu::container::categoryIconsSlideStep};
  live::equipment::ValueRestore<std::uint8_t> controls_slide{
      VS::Menu::container::controlsPanelSlideStep};
  VS::Menu::container::containerData = nullptr;
  VS::Menu::container::otherStorage = nullptr;
  // The panels as the screen's open step leaves them.
  VS::Menu::container::SetLivePanelVisibility(0);
  VS::Menu::container::categoryTitleSlideStep = 0;
  VS::Menu::container::categoryIconsSlideStep = 0;
  VS::Menu::container::controlsPanelSlideStep = 0;
  transfer::TransferScreenState& owned = fixture.Enter();
  fixture.RunDirectionFrames(live::kSettleFrames);
  CHECK(VS::Menu::container::containerData == nullptr);
  REQUIRE(fixture.Run(ContainerOwnerFixture::kDirection, VS::Input::Circle) ==
          ContainerOwnerFixture::kOpenList);
  std::uint8_t step = ContainerOwnerFixture::kOpenList;
  for (int frame = 0;
       frame < live::kSettleFrames && step == ContainerOwnerFixture::kOpenList;
       ++frame) {
    step = fixture.Run(step);
  }
  CHECK(step == ContainerOwnerFixture::kList);
  CHECK(VS::Menu::container::containerData != nullptr);
  fixture.CheckOwned(owned);
}

TEST_CASE("The framework container screen persists across exits and reloads",
          "[container-transfer-live][container-owner][F02986]") {
  ContainerOwnerFixture fixture;
  const transfer::TransferScreenState& owned = fixture.Enter();
  CHECK_FALSE(fixture.OpenDirectionForgets());
  {
    menu_overlay_tests::Load other(3, kMenu2Program);
    REQUIRE(other.Complete() == 1);
  }
  fixture.CheckOwned(owned);
  {
    menu_overlay_tests::Load pending(14, kMenudProgram);
    REQUIRE(pending.Poll() == 0);
    fixture.CheckOwned(owned);
  }
  CHECK_FALSE(fixture.OpenDirectionForgets());
  fixture.CheckOwned(owned);
  VS::Menu::Framework::DestroyLiveMenuScreens();
  CHECK(VS::Menu::Framework::LiveContainerScreen() == nullptr);
}

TEST_CASE("A completed MENUD load replaces the framework container screen",
          "[container-transfer-live][container-owner][F02986]") {
  ContainerOwnerFixture fixture;
  static_cast<void>(fixture.Enter());
  {
    menu_overlay_tests::Load reload(14, kMenudProgram);
    REQUIRE(reload.Complete() == 1);
  }
  CHECK(VS::Menu::Framework::LiveContainerScreen() == nullptr);
  fixture.CheckOwned(fixture.Enter());
}

// The screen runs on the framework State, so its return must reach the State
// rather than the legacy bytes the State is stored over after the frame.
TEST_CASE("The framework container screen returns through the State",
          "[container-transfer-live][container-owner][F02986]") {
  constexpr std::uint8_t kCaller = 5;
  constexpr std::uint32_t kResult = 1;
  ContainerOwnerFixture fixture;
  transfer::TransferScreenState& owned = fixture.Enter();
  live::equipment::ValueRestore<VS::Menu::Framework::MenuControl> control{
      VS::Menu::Framework::SessionState().control};
  // No item text to release on the close frame.
  REQUIRE(fw::UnloadLiveItemTextWhenReady());
  VS::Menu::Framework::SessionState().control.current_menu =
      ContainerOwnerFixture::kStateIndex;
  VS::Menu::Framework::SessionState().control.return_state = kCaller;
  owned.screen.result = kResult;
  REQUIRE(fixture.Run(ContainerOwnerFixture::kClose) ==
          ContainerOwnerFixture::kOpen);
  CHECK(VS::Menu::Framework::SessionState().control.current_menu == kCaller);
  CHECK(VS::Menu::Framework::SessionState().control.return_state ==
        kResult + 2);
  fixture.CheckOwned(owned);
}
