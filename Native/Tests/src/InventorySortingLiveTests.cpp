#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Items/Inventory.hpp"
#include "Items/InventoryLive.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Inventory/InventorySortingLive.hpp"
#include "Menu/Inventory/ItemList.hpp"
#include "Menu/InventorySortingLiveFixture.hpp"
#include "Menu/SortingKeysFixture.hpp"

namespace {
namespace sorting = VS::Menu::Inventory;
namespace fixture = sorting::sorting_test;
namespace items = VS::Items;
namespace support = VS::test_support;
using support::InventoryHandle;
using support::InventoryOk;
using support::InventoryValue;
using Table = items::InventoryTable;
using Category = items::ItemCategory;
constexpr int kBlade = static_cast<int>(Category::kBlade);
constexpr int kGrip = static_cast<int>(Category::kGrip);
constexpr int kArmor = static_cast<int>(Category::kArmor);
constexpr int kGem = static_cast<int>(Category::kGem);
constexpr int kStrength = 8;
constexpr int kMaterial = 1;
constexpr std::int32_t kLowest = std::numeric_limits<std::int32_t>::min();
constexpr std::int32_t kHighest = std::numeric_limits<std::int32_t>::max();
constexpr std::int32_t kNegative = -128;
constexpr std::uint8_t kFullByte = 255;
constexpr std::int8_t kReserved = 91;
constexpr std::uint16_t kWide = 65535;

items::InventoryModel FromState(
    items::InventoryState state,
    const items::InventoryPolicy& policy = items::kCarriedPolicy) {
  return InventoryValue(items::InventoryModel::FromState(
      support::InventoryCatalog(), policy, std::move(state)));
}

items::MiscItem Misc(std::uint32_t id, std::uint8_t count) {
  return {.definition = support::ItemDefinition(id), .count = count};
}

void CheckProjectedInstance(const items::EquipmentPart& target,
                            items::ItemHandle item,
                            std::int32_t expected_strength) {
  CHECK(target.strength == expected_strength);
  CHECK(target.inventory_item == item);
}
}  // namespace

TEST_CASE("F02583 checked Live sorts native weapon materials with stable ties",
          "[inventory-sorting-live][F02583]") {
  fixture::LiveFixture state;
  auto& inventory = items::LiveInventory();
  auto weapon = support::InventoryWeapon();
  weapon.blade.material = "material.damascus";
  const auto first = InventoryValue(inventory.Deliver(weapon));
  weapon.blade.material = "material.wood";
  const auto second = InventoryValue(inventory.Deliver(weapon));
  weapon.blade.material = "material.damascus";
  const auto third = InventoryValue(inventory.Deliver(weapon));
  InventoryOk(
      inventory.SetOrder(Table::kWeapon, std::array{third, first, second}));
  auto expected = inventory.State();
  expected.order.weapons = {second.slot, third.slot, first.slot};
  sorting::SortLiveWeapons(kMaterial);
  CHECK(inventory.State() == expected);
  CHECK(inventory.Check(first));
  CHECK(inventory.Check(second));
  CHECK(inventory.Check(third));
  const auto display =
      items::Inventory::DisplayOrder(inventory, Category::kWeapon);
  CHECK(std::vector<std::uint16_t>(display.begin(), display.begin() + 3) ==
        std::vector<std::uint16_t>{2, 3, 1});
  CHECK(std::ranges::all_of(std::span(display).subspan(3),
                            [](auto value) { return value == 0; }));
}

TEST_CASE(
    "F02585 checked Live folds native shield sockets and signed attributes",
    "[inventory-sorting-live][F02585]") {
  fixture::LiveFixture state;
  auto& inventory = items::LiveInventory();
  auto base = support::InventoryArmor(127);
  base.attributes.strength = 127;
  const auto plain =
      InventoryValue(inventory.Deliver(items::ShieldDelivery{.base = base}));
  auto gem = support::InventoryGem();
  gem.attributes.strength = kNegative;
  const auto first = InventoryValue(
      inventory.Deliver(items::ShieldDelivery{.base = base, .gems = {gem}}));
  const auto second = InventoryValue(
      inventory.Deliver(items::ShieldDelivery{.base = base, .gems = {gem}}));
  InventoryOk(
      inventory.SetOrder(Table::kShield, std::array{second, plain, first}));
  auto expected = inventory.State();
  expected.order.shields = {plain.slot, second.slot, first.slot};
  sorting::SortLiveShields(kStrength);
  CHECK(inventory.State() == expected);
  CHECK(inventory.Check(first));
  CHECK(inventory.Check(second));
}

TEST_CASE("F02587 checked Live uses real misc identities and unsigned counts",
          "[inventory-sorting-live][F02587]") {
  fixture::LiveFixture state;
  auto& inventory = items::LiveInventory();
  const auto first = InventoryValue(inventory.Add(Misc(308, 1)));
  const auto last = InventoryValue(inventory.Add(Misc(511, kFullByte)));
  const auto middle = InventoryValue(inventory.Add(Misc(309, kFullByte)));
  InventoryOk(
      inventory.SetOrder(Table::kMisc, std::array{first, last, middle}));
  auto expected = inventory.State();
  expected.order.misc = {last.slot, middle.slot, first.slot};
  sorting::SortLiveMisc(kMaterial);
  CHECK(inventory.State() == expected);
  expected.order.misc = {first.slot, middle.slot, last.slot};
  sorting::SortLiveMisc(0);
  CHECK(inventory.State() == expected);
}

TEST_CASE(
    "F02589 checked Live preserves absent fields and reads current native "
    "values",
    "[inventory-sorting-live][F02589]") {
  auto blade = support::InventoryBlade(95);
  blade.attributes.strength = kLowest;
  blade.material = "material.damascus";
  const auto slot = static_cast<std::uint16_t>(
      items::kCarriedPolicy.Capacity(Table::kBlade) - 1);
  items::InventoryState source;
  source.blades.push_back({slot, blade});
  fixture::LiveFixture state(FromState(std::move(source)));
  auto& inventory = items::LiveInventory();
  const auto item = InventoryHandle(inventory, Table::kBlade, slot);
  items::EquipmentPart target{};
  target.types.fill(kReserved);
  target.gem_effects = kFullByte;
  const auto initial = target;
  sorting::CopyLiveEquipmentStats(&target, kBlade, slot);
  CHECK(target.id == 95);
  CheckProjectedInstance(target, item, kLowest);
  CHECK(target.material == 7);
  CHECK(target.types == initial.types);
  CHECK(target.gem_effects == initial.gem_effects);
  blade.attributes.strength = kHighest;
  blade.material = "material.wood";
  InventoryOk(inventory.Update(item, blade));
  sorting::CopyLiveEquipmentStats(&target, kBlade, slot);
  CHECK(target.strength == kHighest);
  CHECK(target.material == 1);
}

TEST_CASE("F02589 Live grip armor and gem projections preserve unowned fields",
          "[inventory-sorting-live][F02589]") {
  fixture::LiveFixture state;
  auto& inventory = items::LiveInventory();
  auto grip = support::InventoryGrip();
  grip.attributes.strength = kLowest;
  const auto grip_item = InventoryValue(inventory.Add(grip));
  auto armor = support::InventoryArmor();
  armor.attributes.strength = kHighest;
  const auto armor_item = InventoryValue(inventory.Add(armor));
  auto gem = support::InventoryGem();
  gem.attributes.strength = kNegative;
  const auto gem_item = InventoryValue(inventory.Add(gem));
  items::EquipmentPart target{};
  target.current_dp = kWide;
  sorting::CopyLiveEquipmentStats(&target, kGrip, grip_item.slot);
  CheckProjectedInstance(target, grip_item, kLowest);
  CHECK(target.current_dp == kWide);
  sorting::CopyLiveEquipmentStats(&target, kArmor, armor_item.slot);
  CheckProjectedInstance(target, armor_item, kHighest);
  target.category = kReserved;
  sorting::CopyLiveEquipmentStats(&target, kGem, gem_item.slot);
  CheckProjectedInstance(target, gem_item, kNegative);
  CHECK(target.category == kReserved);
}

TEST_CASE("F02589 unsupported Live projections need neither output nor owner",
          "[inventory-sorting-live][F02589]") {
  fixture::LiveFixture state;
  items::LiveInventoryOwner().reset();
  for (const int category :
       VS::Menu::sorting_test::kUnsupportedEquipmentCategories) {
    CHECK_NOTHROW(sorting::CopyLiveEquipmentStats(nullptr, category, kLowest));
  }
  CHECK_FALSE(items::LiveInventoryOwner());
}

TEST_CASE(
    "Live equipment sorting and projection retain native slots beyond a byte",
    "[inventory-sorting-live][F02589][F02590]") {
  auto policy = items::kCarriedPolicy;
  policy.capacities[static_cast<std::size_t>(Table::kGem)] = 300;
  auto low = support::InventoryGem();
  low.attributes.strength = kLowest;
  auto high = support::InventoryGem();
  high.attributes.strength = kHighest;
  items::InventoryState source;
  source.gems = {{0, low}, {256, high}, {299, high}};
  source.order.gems = {299, 0, 256};
  fixture::LiveFixture state(FromState(std::move(source), policy));
  auto& inventory = items::LiveInventory();
  auto expected = inventory.State();
  expected.order.gems = {299, 256, 0};
  sorting::SortLiveEquipment(kGem, kStrength);
  CHECK(inventory.State() == expected);
  const auto display =
      items::Inventory::DisplayOrder(inventory, Category::kGem);
  CHECK(std::vector<std::uint16_t>(display.begin(), display.begin() + 3) ==
        std::vector<std::uint16_t>{300, 257, 1});
  CHECK(std::ranges::all_of(std::span(display).subspan(3),
                            [](auto value) { return value == 0; }));
  items::EquipmentPart target{};
  target.current_dp = kWide;
  sorting::CopyLiveEquipmentStats(&target, kGem, 299);
  CHECK(target.strength == kHighest);
  CHECK(target.current_dp == kWide);
  CHECK(target.inventory_item == InventoryHandle(inventory, Table::kGem, 299));
}

TEST_CASE("Live display snapshots cannot mutate or duplicate native sort rows",
          "[inventory-sorting-live][F02590]") {
  fixture::LiveFixture state;
  auto& inventory = items::LiveInventory();
  const auto first = InventoryValue(inventory.Add(support::InventoryGem()));
  const auto second = InventoryValue(inventory.Add(support::InventoryGem()));
  InventoryOk(inventory.SetOrder(Table::kGem, std::array{second, first}));
  const auto before = inventory.State();
  auto display = sorting::CategoryOrder(Category::kGem);
  SECTION("duplicate native instance") { display[1] = display[0]; }
  SECTION("row after the zero terminator") { display[0] = 0; }
  CHECK(inventory.State() == before);
  CHECK_THROWS(sorting::SetCategoryOrder(Category::kGem, display));
  CHECK(inventory.State() == before);
  sorting::SortLiveEquipment(kGem, kStrength);
  CHECK(inventory.State() == before);
}

TEST_CASE(
    "Native inventory owners and sorted rows survive menu program reloads",
    "[inventory-sorting-live][inventory-sorting-reload][F02590]") {
  fixture::LiveFixture state;
  auto& inventory = items::LiveInventory();
  auto high = support::InventoryGem();
  high.attributes.strength = 127;
  auto low = support::InventoryGem();
  low.attributes.strength = kNegative;
  const auto first = InventoryValue(inventory.Add(high));
  const auto second = InventoryValue(inventory.Add(low));
  const auto misc = InventoryValue(inventory.Add(Misc(308, 3)));
  InventoryOk(inventory.SetOrder(Table::kGem, std::array{second, first}));
  InventoryOk(inventory.SetOrder(Table::kMisc, std::array{misc}));
  sorting::SortLiveEquipment(kGem, kStrength);
  auto expected = inventory.State();
  expected.order.gems = {first.slot, second.slot};
  for (const auto program :
       std::array{VS::Menu::Framework::MenuProgram::kMenu3,
                  VS::Menu::Framework::MenuProgram::kMenuB,
                  VS::Menu::Framework::MenuProgram::kMainMenu}) {
    VS::Menu::Framework::EndProgramState(program);
    CHECK(inventory.State() == expected);
    CHECK(inventory.Check(first));
    CHECK(inventory.Check(second));
  }
  InventoryOk(inventory.Update(first, low));
  InventoryOk(inventory.Update(second, high));
  sorting::SortLiveEquipment(kGem, kStrength);
  CHECK(inventory.State().order.gems ==
        std::vector<std::uint16_t>{second.slot, first.slot});
  CHECK(inventory.State().order.misc == std::vector<std::uint16_t>{misc.slot});
}
