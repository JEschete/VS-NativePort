#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>

#include "Menu/InventorySortingWorld.hpp"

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
constexpr int kBladeCategory = static_cast<int>(Category::kBlade);
constexpr int kGemCategory = static_cast<int>(Category::kGem);
constexpr int kStrength = 8;
constexpr int kMaterial = 1;
constexpr std::int32_t kLowest = std::numeric_limits<std::int32_t>::min();
constexpr std::int32_t kHighest = std::numeric_limits<std::int32_t>::max();
constexpr std::int32_t kNegative = -128;
constexpr std::uint8_t kOpaque = 0xA5;
constexpr std::uint32_t kMiscId = 308;
constexpr std::size_t kRefusedCall = 5;

items::MiscItem Misc(std::uint8_t count) {
  return {.definition = support::ItemDefinition(kMiscId), .count = count};
}

std::int32_t MiscOrder() {
  const auto ref = support::InventoryCatalog()->Find(Misc(1).definition);
  if (!ref) FAIL("missing misc sort fixture");
  return static_cast<std::int32_t>(ref->index);
}

items::InventoryModel FromState(
    items::InventoryState state,
    const items::InventoryPolicy& policy = items::kCarriedPolicy) {
  return InventoryValue(items::InventoryModel::FromState(
      support::InventoryCatalog(), policy, std::move(state)));
}

std::array<items::ItemHandle, 2> IncreasingBlades(fixture::World& world) {
  const auto first =
      InventoryValue(world.inventory.Add(support::InventoryBlade()));
  const auto second =
      InventoryValue(world.inventory.Add(support::InventoryBlade()));
  InventoryOk(
      world.inventory.SetOrder(Table::kBlade, std::array{first, second}));
  world.SetKey(first, kNegative);
  world.SetKey(second, kHighest);
  return {first, second};
}
}  // namespace

TEST_CASE("F02583 inventory weapon ties and signed extremes keep native items",
          "[inventory-sorting][F02583]") {
  fixture::World world;
  const auto first =
      InventoryValue(world.inventory.Deliver(support::InventoryWeapon()));
  const auto second =
      InventoryValue(world.inventory.Deliver(support::InventoryWeapon()));
  const auto third =
      InventoryValue(world.inventory.Deliver(support::InventoryWeapon()));
  const auto fourth =
      InventoryValue(world.inventory.Deliver(support::InventoryWeapon()));
  InventoryOk(world.inventory.SetOrder(
      Table::kWeapon, std::array{second, first, third, fourth}));
  world.SetKey(first, kNegative);
  world.SetKey(second, kHighest);
  world.SetKey(third, kHighest);
  world.SetKey(fourth, kLowest);
  const auto before = world.inventory.State();
  sorting::SortWeapons(world, kMaterial);
  auto expected = before;
  expected.order.weapons = {second.slot, third.slot, first.slot, fourth.slot};
  CHECK(world.inventory.State() == expected);
  const auto display =
      items::Inventory::DisplayOrder(world.inventory, Category::kWeapon);
  CHECK(std::vector<std::uint16_t>(display.begin(), display.begin() + 4) ==
        std::vector<std::uint16_t>{2, 3, 1, 4});
  CHECK(std::ranges::all_of(std::span(display).subspan(4),
                            [](auto value) { return value == 0; }));
  CHECK(std::ranges::all_of(world.events, [&](const auto& event) {
    return event.order == before.order;
  }));
  CHECK(std::ranges::all_of(world.events, [](const auto& event) {
    return event.operation != fixture::Operation::kWeapon ||
           event.stat == kMaterial;
  }));
}

TEST_CASE("F02583 weapon sort keys receive the complete native part graph",
          "[inventory-sorting][F02583]") {
  fixture::World world;
  auto plain = support::InventoryWeapon();
  plain.blade.attributes.strength = 10;
  const auto first = InventoryValue(world.inventory.Deliver(plain));
  auto gemmed = support::InventoryWeapon();
  gemmed.blade.attributes.strength = 5;
  gemmed.grip.attributes.strength = 3;
  auto gem = support::InventoryGem();
  gem.attributes.strength = 4;
  gemmed.gems.push_back(gem);
  gem.attributes.strength = -2;
  gemmed.gems.push_back(gem);
  gem.attributes.strength = 1;
  gemmed.gems.push_back(gem);
  const auto second = InventoryValue(world.inventory.Deliver(gemmed));
  InventoryOk(
      world.inventory.SetOrder(Table::kWeapon, std::array{first, second}));
  sorting::SortWeapons(world, kStrength);
  CHECK(world.inventory.State().order.weapons ==
        std::vector<std::uint16_t>{second.slot, first.slot});
  const auto& projected = world.weapon_reads.at(1);
  CHECK(projected.attributes.current_strength == 11);
  CHECK(projected.inventory_item == second);
  CHECK(projected.blade.inventory_item ==
        InventoryHandle(world.inventory, Table::kBlade, 1));
  CHECK(projected.grip.inventory_item ==
        InventoryHandle(world.inventory, Table::kGrip, 1));
  for (std::size_t socket = 0; socket < gemmed.gems.size(); ++socket) {
    CHECK(projected.gems[socket].inventory_item ==
          InventoryHandle(world.inventory, Table::kGem, socket));
  }
}

TEST_CASE("F02583 native sort sources refuse incomplete graphs and bad extents",
          "[inventory-sorting][F02583]") {
  fixture::World world;
  auto delivery = support::InventoryWeapon();
  delivery.gems.push_back(support::InventoryGem());
  const auto weapon = InventoryValue(world.inventory.Deliver(delivery));
  InventoryOk(world.inventory.SetOrder(Table::kWeapon, std::array{weapon}));
  const auto before = world.inventory.State();
  auto invalid = before;
  SECTION("missing blade") { invalid.blades.clear(); }
  SECTION("missing grip") { invalid.grips.clear(); }
  SECTION("missing socketed gem") { invalid.gems.clear(); }
  SECTION("duplicate socket") {
    invalid.weapons.front().item.gems[1] = invalid.weapons.front().item.gems[0];
  }
  SECTION("socket beyond grip capacity") {
    invalid.grips.front().item.gem_capacity = 0;
  }
  SECTION("weapon beyond policy capacity") {
    invalid.weapons.front().slot =
        world.inventory.Policy().Capacity(Table::kWeapon);
  }
  CHECK_FALSE(items::InventoryModel::FromState(support::InventoryCatalog(),
                                               world.inventory.Policy(),
                                               std::move(invalid)));
  sorting::SortWeapons(world, kStrength);
  CHECK(world.inventory.State() == before);
}

TEST_CASE("F02583 capacity refusals leave a sortable complete native source",
          "[inventory-sorting][F02583]") {
  auto policy = items::kCarriedPolicy;
  policy.capacities[static_cast<std::size_t>(Table::kBlade)] = 1;
  policy.capacities[static_cast<std::size_t>(Table::kGrip)] = 1;
  policy.capacities[static_cast<std::size_t>(Table::kGem)] = 1;
  fixture::World world(support::EmptyInventory(policy));
  auto delivery = support::InventoryWeapon();
  delivery.gems = {support::InventoryGem(), support::InventoryGem()};
  const auto empty = world.inventory.State();
  CHECK_FALSE(world.inventory.Deliver(delivery));
  CHECK(world.inventory.State() == empty);
  delivery.gems.resize(1);
  const auto weapon = InventoryValue(world.inventory.Deliver(delivery));
  InventoryOk(world.inventory.SetOrder(Table::kWeapon, std::array{weapon}));
  const auto before = world.inventory.State();
  CHECK_FALSE(world.inventory.Deliver(support::InventoryWeapon()));
  CHECK(world.inventory.State() == before);
  sorting::SortWeapons(world, kStrength);
  CHECK(world.inventory.State() == before);
}

TEST_CASE("F02585 all minimum shield keys retain stable last-slot handles",
          "[inventory-sorting][F02585]") {
  items::InventoryState state;
  auto base = support::InventoryArmor(127);
  base.attributes.strength = kLowest;
  const auto last = static_cast<std::uint16_t>(
      items::kCarriedPolicy.Capacity(Table::kShield) - 1);
  state.shields = {{0, {.base = base}}, {last, {.base = base}}};
  state.order.shields = {last, 0};
  fixture::World world(FromState(std::move(state)));
  const auto before = world.inventory.State();
  sorting::SortShields(world, kStrength);
  CHECK(world.inventory.State() == before);
  CHECK(world.reads == 4);
  CHECK(std::ranges::all_of(world.shield_reads, [](const auto& shield) {
    return shield.attributes.current_strength == kLowest;
  }));
  const auto display =
      items::Inventory::DisplayOrder(world.inventory, Category::kShield);
  CHECK(display.front() == last + 1);
  CHECK(display[1] == 1);
}

TEST_CASE("Empty native sort orders never evaluate an invalid stat",
          "[inventory-sorting][F02583][F02585][F02587][F02590]") {
  fixture::World world;
  const auto before = world.inventory.State();
  sorting::SortWeapons(world, kLowest);
  sorting::SortShields(world, kLowest);
  sorting::SortMisc(world, kLowest);
  sorting::SortEquipment(world, kBladeCategory, kLowest);
  CHECK(world.reads == 0);
  CHECK(world.inventory.State() == before);
}

TEST_CASE(
    "F02587 misc sorting covers the entire native policy beyond byte rows",
    "[inventory-sorting][F02587]") {
  for (const auto capacity : std::array{
           items::kCarriedPolicy.Capacity(Table::kMisc), std::uint16_t{300}}) {
    auto policy = items::kCarriedPolicy;
    policy.capacities[static_cast<std::size_t>(Table::kMisc)] = capacity;
    items::InventoryState state;
    for (std::uint16_t slot = 0; slot < capacity; ++slot) {
      state.misc.push_back({slot, Misc(1)});
      state.order.misc.push_back(slot);
    }
    state.misc.back().item.count = 255;
    fixture::World world(FromState(std::move(state), policy));
    world.SetMiscKey({.definition_order = MiscOrder(), .count = 1}, kLowest);
    world.SetMiscKey({.definition_order = MiscOrder(), .count = 255}, kHighest);
    auto expected = world.inventory.State();
    auto& order = expected.order.misc;
    std::rotate(order.begin(), order.end() - 1, order.end());
    sorting::SortMisc(world, kMaterial);
    CHECK(world.inventory.State() == expected);
    const auto display =
        items::Inventory::DisplayOrder(world.inventory, Category::kMisc);
    CHECK(display.front() == capacity);
    CHECK(display.back() == capacity - 1);
  }
}

TEST_CASE("Misc category sorting uses authored order without import aliases",
          "[inventory-sorting][F02587][native-item-identity]") {
  using Kind = VS::Content::ItemKind;
  const auto catalog = std::make_shared<const VS::Content::ItemCatalog>(
      InventoryValue(VS::Content::ItemCatalog::Create({
          {.id = "consumable.z", .legacy_id = 324, .kind = Kind::kConsumable},
          {.id = "consumable.new", .kind = Kind::kConsumable},
          {.id = "consumable.a", .legacy_id = 323, .kind = Kind::kConsumable},
      })));
  items::InventoryState state;
  state.misc = {{0, {"consumable.a", 7}},
                {1, {"consumable.new", 4}},
                {2, {"consumable.z", 1}},
                {3, {"consumable.new", 9}}};
  state.order.misc = {0, 3, 1, 2};
  fixture::World world(InventoryValue(
      items::InventoryModel::FromState(catalog, items::kCarriedPolicy, state)));
  sorting::SortMisc(world, 0);
  state.order.misc = {2, 3, 1, 0};
  CHECK(world.inventory.State() == state);
  sorting::SortMisc(world, kMaterial);
  state.order.misc = {3, 0, 1, 2};
  CHECK(world.inventory.State() == state);
}

TEST_CASE("F02587 a later refused key never partially commits sorted rows",
          "[inventory-sorting][F02587]") {
  fixture::World world;
  const auto first = InventoryValue(world.inventory.Add(Misc(2)));
  const auto second = InventoryValue(world.inventory.Add(Misc(1)));
  InventoryOk(
      world.inventory.SetOrder(Table::kMisc, std::array{second, first}));
  const auto before = world.inventory.State();
  std::size_t calls = 0;
  world.hook = [&](auto&, auto operation) {
    if (operation == fixture::Operation::kMisc && ++calls == kRefusedCall) {
      throw std::runtime_error("next maximum refused");
    }
  };
  CHECK_THROWS_WITH(sorting::SortMisc(world, kMaterial),
                    "next maximum refused");
  CHECK(world.inventory.State() == before);
  CHECK(calls == kRefusedCall);
  CHECK(std::ranges::none_of(world.events, [](const auto& event) {
    return event.operation == fixture::Operation::kSetOrder;
  }));
}

TEST_CASE("F02587 both misc scans project the current definition and count",
          "[inventory-sorting][F02587]") {
  fixture::World world;
  const auto item = InventoryValue(world.inventory.Add(Misc(1)));
  InventoryOk(world.inventory.SetOrder(Table::kMisc, std::array{item}));
  world.SetMiscKey({.definition_order = MiscOrder(), .count = 1}, kHighest);
  world.SetMiscKey({.definition_order = MiscOrder(), .count = 2}, kHighest);
  world.hook = [&](auto& current, auto operation) {
    if (operation == fixture::Operation::kMisc &&
        current.misc_reads.size() == 1) {
      InventoryOk(current.inventory.Update(item, Misc(2)));
    }
  };
  sorting::SortMisc(world, kMaterial);
  REQUIRE(world.misc_reads.size() == 2);
  CHECK(world.misc_reads[0].definition_order == MiscOrder());
  CHECK(world.misc_reads[0].count == 1);
  CHECK(world.misc_reads[1].definition_order == MiscOrder());
  CHECK(world.misc_reads[1].count == 2);
  CHECK(world.reads == 2);
  CHECK(world.inventory.State().order.misc ==
        std::vector<std::uint16_t>{item.slot});
}

TEST_CASE(
    "F02587 changed scan keys refuse without overwriting current inventory",
    "[inventory-sorting][F02587]") {
  fixture::World world;
  const auto item = InventoryValue(world.inventory.Add(Misc(1)));
  InventoryOk(world.inventory.SetOrder(Table::kMisc, std::array{item}));
  auto expected = world.inventory.State();
  world.hook = [&](auto& current, auto operation) {
    if (operation == fixture::Operation::kMisc &&
        current.misc_reads.size() == 1) {
      InventoryOk(current.inventory.Update(item, Misc(2)));
      expected = current.inventory.State();
    }
  };
  CHECK_THROWS_WITH(sorting::SortMisc(world, kMaterial),
                    "sort keys changed between scans");
  CHECK(world.inventory.State() == expected);
  CHECK(world.reads == 2);
}

TEST_CASE(
    "Native inventory orders reject duplicates stale owners and category "
    "aliases",
    "[inventory-sorting][F02590]") {
  fixture::World world;
  const auto removed =
      InventoryValue(world.inventory.Add(support::InventoryBlade()));
  const auto second =
      InventoryValue(world.inventory.Add(support::InventoryBlade()));
  InventoryOk(world.inventory.Remove(removed));
  const auto first =
      InventoryValue(world.inventory.Add(support::InventoryBlade()));
  const auto gem = InventoryValue(world.inventory.Add(support::InventoryGem()));
  InventoryOk(
      world.inventory.SetOrder(Table::kBlade, std::array{second, first}));
  world.SetKey(first, kHighest);
  world.SetKey(second, kNegative);
  const auto before = world.inventory.State();
  std::vector<items::ItemHandle> invalid;
  SECTION("duplicate instance") { invalid = {first, first}; }
  SECTION("stale generation in an occupied slot") { invalid = {removed}; }
  SECTION("matching slot from a foreign owner") {
    const auto foreign = world.inventory;
    invalid = {InventoryHandle(foreign, Table::kBlade, first.slot)};
  }
  SECTION("another native category") { invalid = {gem}; }
  CHECK_FALSE(world.inventory.SetOrder(Table::kBlade, invalid));
  CHECK(world.inventory.State() == before);
  sorting::SortEquipment(world, kBladeCategory, kStrength);
  auto expected = before;
  expected.order.blades = {first.slot, second.slot};
  CHECK(world.inventory.State() == expected);
}

TEST_CASE("F02590 replacing the owner during a sort cannot commit foreign rows",
          "[inventory-sorting][F02590]") {
  fixture::World world;
  const auto first = IncreasingBlades(world).front();
  const auto before = world.inventory.State();
  auto boundary = fixture::Operation::kOrder;
  SECTION("before reading captured handles") {}
  SECTION("after all key scans") { boundary = fixture::Operation::kSetOrder; }
  world.hook = [boundary](auto& current, auto operation) {
    if (operation == boundary) {
      auto replacement = current.inventory;
      current.inventory = std::move(replacement);
    }
  };
  CHECK_THROWS(sorting::SortEquipment(world, kBladeCategory, kStrength));
  CHECK(world.inventory.State() == before);
  CHECK_FALSE(world.inventory.Check(first));
}

TEST_CASE("F02590 reusing a captured slot cannot sort or commit a stale handle",
          "[inventory-sorting][F02590]") {
  fixture::World world;
  const auto [first, second] = IncreasingBlades(world);
  const auto before = world.inventory.State();
  auto replacement = first;
  auto boundary = fixture::Operation::kOrder;
  SECTION("before reading captured handles") {}
  SECTION("after all key scans") { boundary = fixture::Operation::kSetOrder; }
  world.hook = [&](auto& current, auto operation) {
    if (operation == boundary) {
      InventoryOk(current.inventory.Remove(first));
      replacement =
          InventoryValue(current.inventory.Add(support::InventoryBlade()));
      InventoryOk(current.inventory.SetOrder(Table::kBlade,
                                             std::array{replacement, second}));
    }
  };
  CHECK_THROWS(sorting::SortEquipment(world, kBladeCategory, kStrength));
  CHECK(world.inventory.State() == before);
  CHECK_FALSE(world.inventory.Check(first));
  CHECK(world.inventory.Check(replacement));
  CHECK(replacement != first);
}

TEST_CASE(
    "F02589 blade projection preserves fields its native instance does not own",
    "[inventory-sorting][F02589]") {
  auto blade = support::InventoryBlade();
  blade.model = kOpaque;
  blade.attributes.strength = kLowest;
  blade.material = "material.damascus";
  const auto slot = static_cast<std::uint16_t>(
      items::kCarriedPolicy.Capacity(Table::kBlade) - 1);
  items::InventoryState state;
  state.blades.push_back({slot, blade});
  fixture::World world(FromState(std::move(state)));
  items::EquipmentPart target{};
  target.types.fill(kNegative);
  target.gem_slots = kOpaque;
  const auto before = target;
  sorting::CopyEquipmentStats(target, kBladeCategory, slot, world);
  CHECK(target.id == 1);
  CHECK(target.definition == blade.definition);
  CHECK(target.import_model == kOpaque);
  CHECK(target.strength == kLowest);
  CHECK(target.material == 7);
  CHECK(target.types == before.types);
  CHECK(target.gem_slots == before.gem_slots);
  CHECK(target.inventory_item ==
        InventoryHandle(world.inventory, Table::kBlade, slot));
}

TEST_CASE(
    "F02589 gem projection reads current native fields and binds the instance",
    "[inventory-sorting][F02589]") {
  auto gem = support::InventoryGem();
  gem.attributes.strength = kNegative;
  gem.effects = kOpaque;
  const auto slot = static_cast<std::uint16_t>(
      items::kCarriedPolicy.Capacity(Table::kGem) - 1);
  items::InventoryState state;
  state.gems.push_back({slot, gem});
  fixture::World world(FromState(std::move(state)));
  const auto item = InventoryHandle(world.inventory, Table::kGem, slot);
  items::EquipmentPart target{};
  target.category = kOpaque;
  sorting::CopyEquipmentStats(target, kGemCategory, slot, world);
  CHECK(target.strength == kNegative);
  CHECK(target.gem_effects == kOpaque);
  CHECK(target.category == kOpaque);
  CHECK(target.inventory_item == item);
  gem.attributes.strength = kHighest;
  InventoryOk(world.inventory.Update(item, gem));
  sorting::CopyEquipmentStats(target, kGemCategory, slot, world);
  CHECK(target.strength == kHighest);
}

TEST_CASE(
    "F02589 unsupported projections are lazy and refused indices are atomic",
    "[inventory-sorting][F02589]") {
  fixture::World world;
  items::EquipmentPart target{};
  target.inventory_item =
      InventoryValue(world.inventory.Add(support::InventoryGem()));
  target.strength = kHighest;
  target.types.fill(kNegative);
  const auto before = target;
  for (const auto category :
       VS::Menu::sorting_test::kUnsupportedEquipmentCategories) {
    CHECK_NOTHROW(
        sorting::CopyEquipmentStats(target, category, kLowest, world));
  }
  CHECK(world.reads == 0);
  CHECK(target == before);
  for (const auto category : std::array{Category::kBlade, Category::kGrip,
                                        Category::kArmor, Category::kGem}) {
    const auto table = items::Inventory::TableForCategory(category);
    if (!table) FAIL("equipment category has no native table");
    const auto capacity =
        static_cast<int>(world.inventory.Policy().Capacity(*table));
    for (const auto index : std::array{-1, 1, capacity, kHighest}) {
      CHECK_THROWS(sorting::CopyEquipmentStats(
          target, static_cast<int>(category), index, world));
      CHECK(target == before);
    }
  }
}

TEST_CASE(
    "F02590 equipment sorting neither appends unlisted items nor aliases "
    "categories",
    "[inventory-sorting][F02590]") {
  fixture::World world;
  const auto first =
      InventoryValue(world.inventory.Add(support::InventoryBlade()));
  const auto second =
      InventoryValue(world.inventory.Add(support::InventoryBlade()));
  const auto unlisted =
      InventoryValue(world.inventory.Add(support::InventoryBlade()));
  const auto gem = InventoryValue(world.inventory.Add(support::InventoryGem()));
  InventoryOk(
      world.inventory.SetOrder(Table::kBlade, std::array{first, second}));
  InventoryOk(world.inventory.SetOrder(Table::kGem, std::array{gem}));
  world.SetKey(first, kNegative);
  world.SetKey(second, 0);
  world.SetKey(unlisted, kHighest);
  auto expected = world.inventory.State();
  expected.order.blades = {second.slot, first.slot};
  sorting::SortEquipment(world, kBladeCategory, kStrength);
  CHECK(world.inventory.State() == expected);
  CHECK(items::Inventory::DisplayOrder(world.inventory, Category::kBlade)[2] ==
        0);
  CHECK(std::ranges::none_of(world.equipment_reads, [&](const auto& part) {
    return part.inventory_item == unlisted;
  }));
}

TEST_CASE(
    "F02590 unsupported equipment sorts refuse even when every order is empty",
    "[inventory-sorting][F02590]") {
  fixture::World world;
  for (const auto category :
       VS::Menu::sorting_test::kUnsupportedEquipmentCategories) {
    CHECK_THROWS(sorting::SortEquipment(world, category, kStrength));
  }
  CHECK(world.reads == 0);
  CHECK(world.events.empty());
}
