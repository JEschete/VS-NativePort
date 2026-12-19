#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>

#include "Input/Pad.hpp"
#include "Menu/ContainerDetailHelpersWorld.hpp"

namespace {
namespace detail = VS::Menu::container;
namespace items = VS::Items;
namespace fw = VS::Menu::Framework;
namespace samples = container_detail_helpers_tests::samples;
namespace model = container_test_models;
using container_detail_helpers_tests::Call;
using container_detail_helpers_tests::Event;
using container_detail_helpers_tests::Records;
using container_detail_helpers_tests::World;
constexpr detail::DetailRow kSelected{20};
constexpr std::size_t kHeader = 31;

items::ItemHandle LastPartsWeapon(Records& records) {
  records.storage =
      model::Storage(items::kStoragePolicy, samples::WeaponState());
  return model::Handle(records.storage.items, items::InventoryTable::kWeapon,
                       31);
}

items::ItemHandle LastPartsShield(Records& records) {
  records.storage =
      model::Storage(items::kStoragePolicy, samples::ShieldState());
  return model::Handle(records.storage.items, items::InventoryTable::kShield,
                       31);
}
}  // namespace

TEST_CASE("F02925 assembles signed stats from full container extents",
          "[container-detail-helpers][F02925]") {
  Records records;
  const auto weapon = LastPartsWeapon(records);
  items::WeaponLoadout target;
  target.baseline.classes.back() = samples::kRetainedClassTotal;
  CHECK(detail::BuildWeaponStats(target, weapon, records).has_value());
  CHECK(target.inventory_item == weapon);
  CHECK(target.blade.id == 41);
  CHECK(target.blade.material == 4);
  CHECK(target.grip.id == 100);
}

TEST_CASE("F02925 retains full name and aggregates repeated signed gem parts",
          "[container-detail-helpers][F02925]") {
  Records records;
  const auto weapon = LastPartsWeapon(records);
  items::WeaponLoadout target;
  target.baseline.classes.back() = samples::kRetainedClassTotal;
  REQUIRE(detail::BuildWeaponStats(target, weapon, records).has_value());
  CHECK(target.gems[0].id == 261);
  CHECK(target.gems[1].id == 0);
  CHECK(target.gems[2].id == 262);
  CHECK(target.attributes.current_strength == 19);
  CHECK(target.damage_type_value == 249);
  CHECK(target.name == records.storage.items.Weapon(weapon)->name);
  CHECK(target.baseline.classes.back() == 1901);
  CHECK(target.gems[0].inventory_item ==
        model::Handle(records.storage.items, items::InventoryTable::kGem, 191));
}

TEST_CASE("F02925 native weapon handles are mandatory",
          "[container-detail-helpers][F02925]") {
  Records records;
  items::WeaponLoadout target;
  target.name.fill('n');
  const auto before = target;
  CHECK_FALSE(detail::BuildWeaponStats(target, {}, records).has_value());
  CHECK(target == before);
}

TEST_CASE("F02925 stale and foreign weapon handles retain the target",
          "[container-detail-helpers][F02925]") {
  Records records;
  const auto source = LastPartsWeapon(records);
  items::WeaponLoadout target;
  target.inventory_item = source;
  const auto before = target;
  Records other;
  CHECK_FALSE(detail::BuildWeaponStats(target, source, other).has_value());
  CHECK(target == before);
  model::Accept(records.storage.items.Remove(source));
  CHECK_FALSE(detail::BuildWeaponStats(target, source, records).has_value());
  CHECK(target == before);
}

TEST_CASE("F02926 follows sparse native shield sockets",
          "[container-detail-helpers][F02926]") {
  Records records;
  const auto source = LastPartsShield(records);
  items::ShieldLoadout target;
  REQUIRE(detail::BuildShieldStats(target, source, records).has_value());
  CHECK(target.inventory_item == source);
  CHECK(target.base.id == 127);
  CHECK(target.base.material == 4);
  CHECK(target.gems[0].id == 261);
  CHECK(target.gems[1].id == 0);
  CHECK(target.gems[2].id == 262);
}

TEST_CASE("F02926 keeps signed type totals and untouched header bytes",
          "[container-detail-helpers][F02926]") {
  Records records;
  const auto source = LastPartsShield(records);
  items::ShieldLoadout target;
  target.reserved0.fill(samples::kReservedHeader);
  target.reserved_db = samples::kReservedByte;
  REQUIRE(detail::BuildShieldStats(target, source, records).has_value());
  CHECK(target.types == std::array<std::uint8_t, 4>{255, 2, 253, 4});
  CHECK(target.attributes.current_strength == -6);
  CHECK(target.reserved0.front() == 98);
  CHECK(target.reserved_db == 0xA5);
  CHECK(target.gems[2].inventory_item ==
        model::Handle(records.storage.items, items::InventoryTable::kGem, 127));
}

TEST_CASE("F02926 absent shield produces empty stats without reading records",
          "[container-detail-helpers][F02926]") {
  Records records;
  items::ShieldLoadout target;
  target.base.id = samples::kOldPhase;
  target.reserved0.back() = samples::kReservedHeaderTail;
  REQUIRE(detail::BuildShieldStats(target, std::nullopt, records).has_value());
  CHECK(target.base.id == 0);
  CHECK_FALSE(target.inventory_item);
  CHECK(target.reserved0.back() == 71);
}

TEST_CASE("F02926 wrong-kind handles are not an optional absent shield",
          "[container-detail-helpers][F02926]") {
  Records records;
  const auto source = model::Take(records.storage.items.Add(model::Gem()));
  items::ShieldLoadout target;
  target.reserved_db = samples::kReservedByte;
  const auto before = target;
  CHECK_FALSE(detail::BuildShieldStats(target, source, records).has_value());
  CHECK(target == before);
}

TEST_CASE("F02942 copies the complete visibility byte only",
          "[container-detail-helpers][F02942]") {
  World world;
  world.phase = samples::kOldWeaponIndex;
  for (const std::uint8_t visibility : {0, 1, 2, 128, 255}) {
    detail::SetPanelVisibility(world.panels, visibility);
    CHECK(world.panels ==
          detail::PanelVisibility{visibility, visibility, visibility});
  }
  CHECK(world.phase == 91);
  CHECK(world.calls.empty());
}

TEST_CASE("F02943 simultaneous held shoulders bypass count and input rereads",
          "[container-detail-helpers][F02943]") {
  World world;
  world.held = VS::Input::L1 | VS::Input::R1;
  world.repeat = VS::Input::L1;
  CHECK(detail::PollDetailsPaging(world, {-1}).index == -1);
  CHECK(world.calls.empty());
}

TEST_CASE("F02943 paging wraps once and samples count callback input changes",
          "[container-detail-helpers][F02943]") {
  World world;
  world.count = static_cast<int>(items::kContainerGems);
  world.on_call = [&](Event event, std::int32_t) {
    if (event == Event::kCount) world.repeat = VS::Input::L1;
  };
  CHECK(detail::PollDetailsPaging(world, {0}).index == 191);
  world.on_call = {};
  world.repeat = VS::Input::R1;
  CHECK(detail::PollDetailsPaging(world, {191}).index == 0);
  world.repeat = VS::Input::L1 | VS::Input::R1;
  CHECK(detail::PollDetailsPaging(world, {17}).index == 17);
  world.repeat = 0;
  CHECK(detail::PollDetailsPaging(world, {400}).index == 208);
}

TEST_CASE("F02943 signed overflow and invalid feedback retain source rules",
          "[container-detail-helpers][F02943]") {
  World world;
  world.count = 1;
  world.repeat = VS::Input::R1;
  world.pressed = VS::Input::R1;
  CHECK(detail::PollDetailsPaging(world, {0}).index == 0);
  CHECK(world.calls.back().first == Event::kInvalid);
  CHECK(detail::PollDetailsPaging(world, {std::numeric_limits<int>::max()})
            .index == std::numeric_limits<int>::min());
  world.count = 0;
  world.repeat = VS::Input::L1;
  CHECK(detail::PollDetailsPaging(world, {0}).index == -1);
}

TEST_CASE("F02945 clears rows before setting header and selectable item",
          "[container-detail-helpers][F02945]") {
  World world;
  world.rows[0][kSelected.index].unselectable = samples::kControls;
  world.rows[0][kSelected.index].sub_text = "borrowed";
  detail::BeginDetailsTransition(world, kSelected);
  CHECK(world.calls == std::vector<Call>{{Event::kClear, 40},
                                         {Event::kRow, 31},
                                         {Event::kRow, 20}});
  CHECK(world.rows[0][kHeader].state == fw::RowState::kSlideY);
  CHECK(world.rows[0][kHeader].target0 == 18);
  CHECK(world.rows[0][20].state == fw::RowState::kSlideX);
  CHECK(world.rows[0][20].target0 == 155);
  CHECK(world.rows[0][20].selected == 1);
  CHECK(world.rows[0][20].unselectable == 0);
  CHECK(world.rows[0][20].sub_text == nullptr);
}

TEST_CASE("F02945 callback owner changes preserve the already borrowed header",
          "[container-detail-helpers][F02945]") {
  World world;
  world.on_call = [&](Event event, std::int32_t row) {
    if (event == Event::kRow && row == static_cast<int>(kHeader)) {
      world.owner = 1;
    }
  };
  detail::BeginDetailsTransition(world, kSelected);
  CHECK(world.rows[0][kHeader].target0 == 18);
  CHECK(world.rows[1][kHeader].target0 == 0);
  CHECK(world.rows[0][20].selected == 0);
  CHECK(world.rows[1][20].selected == 1);
}

TEST_CASE("F02945 selected header alias keeps the final selected-row writes",
          "[container-detail-helpers][F02945]") {
  World world;
  detail::BeginDetailsTransition(world, {static_cast<int>(kHeader)});
  CHECK(world.rows[0][kHeader].state == fw::RowState::kSlideX);
  CHECK(world.rows[0][kHeader].target0 == 155);
  CHECK(world.rows[0][kHeader].selected == 1);
}

TEST_CASE("F02947 hides only container icons and controls before callbacks",
          "[container-detail-helpers][F02947]") {
  World world;
  world.on_call = [&](Event event, std::int32_t) {
    if (event == Event::kContinue) {
      CHECK(world.panels.title == 7);
      CHECK(world.panels.icons == 0);
      CHECK(world.panels.controls == 0);
      world.panels.icons = samples::kUpdatedIcons;
    }
  };
  detail::InitializeDetailsLayout(world, kSelected, -1);
  CHECK(world.calls == std::vector<Call>{{Event::kContinue, 20},
                                         {Event::kPages, -1},
                                         {Event::kPrimary, 1}});
  CHECK(world.panels.icons == 77);
}

TEST_CASE("F02949 returns unsigned halfwords not inventory byte slots",
          "[container-detail-helpers][F02949]") {
  World world;
  world.order.back() = samples::kHalfwordToken;
  CHECK(detail::SelectDetailsItem(world, {255}) == 65535);
  CHECK(world.cursor.row == 0);
  CHECK(world.cursor.page == 255);
  world.order.back() = 0;
  CHECK(detail::SelectDetailsItem(world, {255}) == 0);
}

TEST_CASE("F02949 remembers cursor before current-order resolution or refusal",
          "[container-detail-helpers][F02949]") {
  World world;
  world.on_remember = [&](detail::DetailCursor cursor) {
    world.order[cursor.page] = samples::kHighToken;
  };
  CHECK(detail::SelectDetailsItem(world, {17}) == 0x8001);
  CHECK_THROWS_AS(detail::SelectDetailsItem(world, {-1}), std::out_of_range);
  CHECK(world.cursor.page == 255);
  world.order_size = 0;
  CHECK_THROWS_AS(detail::SelectDetailsItem(world, {2}), std::out_of_range);
  CHECK(world.cursor.page == 2);
}

TEST_CASE(
    "F02950 exit callbacks precede return-phase and current triangle read",
    "[container-detail-helpers][F02950]") {
  World world;
  world.phase = samples::kOldPhase;
  world.on_call = [&](Event event, std::int32_t) {
    if (event == Event::kPrimary) {
      CHECK(world.phase == 99);
      world.pressed = VS::Input::Triangle;
    }
    if (event == Event::kBars) {
      CHECK(world.phase == 2);
      CHECK(world.triangle == static_cast<int>(VS::Input::Triangle));
    }
  };
  detail::ExitDetailsView(world, true);
  CHECK(world.calls == std::vector<Call>{{Event::kLeave, 0},
                                         {Event::kClear, 40},
                                         {Event::kDismiss, -1},
                                         {Event::kPages, -1},
                                         {Event::kPrimary, 2},
                                         {Event::kBars, 4}});
}

TEST_CASE("F02950 repeat entry does not invent a reset or optional bars call",
          "[container-detail-helpers][F02950]") {
  World world;
  world.pressed = VS::Input::Triangle;
  detail::ExitDetailsView(world, false);
  CHECK(world.triangle == static_cast<int>(VS::Input::Triangle));
  world.pressed = VS::Input::Circle;
  world.calls.clear();
  detail::ExitDetailsView(world, false);
  CHECK(world.triangle == 0);
  CHECK(world.phase == 2);
  CHECK(world.calls.size() == 5);
  CHECK(world.calls.back() == Call{Event::kPrimary, 2});
}
