#include <array>
#include <limits>

#include <catch2/catch_test_macros.hpp>

#include "Menu/ContainerSortingWorld.hpp"

namespace {
namespace sorting = VS::Menu::container;
namespace fixture = sorting::sort_test;
namespace items = VS::Items;
namespace sample = container_test_models;
using Category = items::ItemCategory;
using Table = items::InventoryTable;
constexpr int kStrength = 8;
}  // namespace

TEST_CASE("Container weapon sort preserves stable ties and native item state",
          "[container-sorting]") {
  fixture::World world;
  auto& storage = world.owners[0];
  const auto first = sample::Take(storage.items.Deliver(sample::Weapon()));
  const auto second = sample::Take(storage.items.Deliver(sample::Weapon()));
  const auto third = sample::Take(storage.items.Deliver(sample::Weapon()));
  storage.SetOrder(Category::kWeapon, std::array{second, first, third});
  world.use_keys = true;
  world.keys[0] = -128;
  world.keys[1] = std::numeric_limits<std::int32_t>::max();
  world.keys[2] = world.keys[1];
  const auto before = storage.items.State();
  sorting::SortWeapons(world, kStrength);
  CHECK(storage.Order(Category::kWeapon) == std::vector{second, third, first});
  CHECK(storage.items.State() == before);
  CHECK(storage.items.State().order.weapons.empty());
}

TEST_CASE("Container sort refuses a changed owner instead of mixing its parts",
          "[container-sorting]") {
  fixture::World world;
  const auto item =
      sample::Take(world.owners[0].items.Deliver(sample::Weapon()));
  world.owners[0].RebuildOrders();
  world.owners[1] = world.owners[0];
  const auto before = world.owners[1].Order(Category::kWeapon);
  world.hook = [](auto& state, auto operation) {
    if (operation == fixture::Operation::kOrder) state.owner = 1;
  };
  CHECK_THROWS(sorting::SortWeapons(world, kStrength));
  CHECK(world.owners[0].Order(Category::kWeapon) == std::vector{item});
  CHECK(world.owners[1].Order(Category::kWeapon) == before);
}

TEST_CASE("Container shield sorting retains the minimum signed key",
          "[container-sorting]") {
  fixture::World world;
  auto& storage = world.owners[0];
  const auto first = sample::Take(storage.items.Deliver(sample::Shield()));
  const auto second = sample::Take(storage.items.Deliver(sample::Shield()));
  storage.RebuildOrders();
  world.use_keys = true;
  world.keys[0] = std::numeric_limits<std::int32_t>::min();
  world.keys[1] = -128;
  sorting::SortShields(world, kStrength);
  CHECK(storage.Order(Category::kShield) == std::vector{second, first});
  CHECK(storage.items.Check(first).has_value());
}

TEST_CASE("Container shield sorting uses handles at sparse slots above 255",
          "[container-sorting]") {
  fixture::World world;
  auto policy = items::kStoragePolicy;
  policy.capacities[static_cast<std::size_t>(Table::kShield)] = 401;
  auto base = sample::Shield().base;
  items::InventoryState state;
  state.shields = {{0, {.base = base}}, {400, {.base = base}}};
  world.owners[0] = sample::Storage(policy, state);
  const auto high = sample::Handle(world.owners[0].items, Table::kShield, 400);
  world.use_keys = true;
  world.keys[400] = 900;
  sorting::SortShields(world, kStrength);
  CHECK(world.owners[0].Order(Category::kShield).front() == high);
  CHECK(world.owners[0].items.State() == state);
}

TEST_CASE(
    "Container misc sorting covers a full 256-slot policy with stable ties",
    "[container-sorting]") {
  fixture::World world;
  auto& storage = world.owners[0];
  for (std::size_t row = 0; row < items::kContainerMisc; ++row) {
    sample::Take(storage.items.Add(sample::Misc(row == 255 ? 100 : 1)));
  }
  storage.RebuildOrders();
  const auto first = sample::Handle(storage.items, Table::kMisc);
  const auto last = sample::Handle(storage.items, Table::kMisc, 255);
  sorting::SortMisc(world, 56);
  CHECK(storage.Order(Category::kMisc).size() == 256);
  CHECK(storage.Order(Category::kMisc)[0] == last);
  CHECK(storage.Order(Category::kMisc)[1] == first);
}

TEST_CASE("Container failed sort preserves display order and native contents",
          "[container-sorting]") {
  fixture::World world;
  auto& storage = world.owners[0];
  sample::Take(storage.items.Add(sample::Misc(100)));
  sample::Take(storage.items.Add(sample::Misc(1)));
  storage.RebuildOrders();
  const auto before = storage.Order(Category::kMisc);
  const auto state = storage.items.State();
  int calls = 0;
  world.hook = [&](auto&, auto operation) {
    if (operation == fixture::Operation::kMisc && ++calls == 5) {
      throw std::runtime_error("next maximum refused");
    }
  };
  CHECK_THROWS(sorting::SortMisc(world, 56));
  CHECK(storage.Order(Category::kMisc) == before);
  CHECK(storage.items.State() == state);
}

TEST_CASE("Container native blade projection preserves unrelated output fields",
          "[container-sorting]") {
  fixture::World world;
  auto blade = sample::Blade();
  blade.attributes.strength = -270;
  const auto item = sample::Take(world.owners[0].items.Add(blade));
  items::EquipmentPart target{};
  target.types.fill(-128);
  target.gem_slots = 3;
  target.gem_effects = 0xA5;
  sorting::CopyEquipmentStats(target, item, world);
  CHECK(target.id == 1);
  CHECK(target.strength == -270);
  CHECK(target.types.front() == -128);
  CHECK(target.gem_slots == 3);
  CHECK(target.gem_effects == 0xA5);
}

TEST_CASE("Container projections reject missing stale and foreign instances",
          "[container-sorting]") {
  fixture::World world;
  const auto item = sample::Take(world.owners[0].items.Add(sample::Gem()));
  items::EquipmentPart target{};
  target.category = 17;
  sorting::CopyEquipmentStats(target, item, world);
  CHECK(target.category == 17);
  const auto before = target;
  world.owner = 1;
  CHECK_THROWS(sorting::CopyEquipmentStats(target, item, world));
  CHECK(target == before);
  world.owner = 0;
  sample::Accept(world.owners[0].items.Remove(item));
  CHECK_THROWS(sorting::CopyEquipmentStats(target, item, world));
  CHECK(target == before);
}

TEST_CASE("Container equipment sorting preserves signed wide native values",
          "[container-sorting]") {
  fixture::World world;
  auto low = sample::Blade();
  low.attributes.strength = -400;
  auto high = sample::Blade(2);
  high.attributes.strength = 500;
  const auto first = sample::Take(world.owners[0].items.Add(low));
  const auto second = sample::Take(world.owners[0].items.Add(high));
  world.owners[0].RebuildOrders();
  sorting::SortEquipment(world, static_cast<int>(Category::kBlade), kStrength);
  CHECK(world.owners[0].Order(Category::kBlade) == std::vector{second, first});
  CHECK(world.owners[0].items.Blade(first)->attributes.strength == -400);
}

TEST_CASE(
    "Container equipment sort refuses owner changes before committing UI order",
    "[container-sorting]") {
  fixture::World world;
  const auto first = sample::Take(world.owners[0].items.Add(sample::Gem()));
  world.owners[0].RebuildOrders();
  world.owners[1] = world.owners[0];
  const auto before = world.owners[1].Order(Category::kGem);
  world.hook = [](auto& state, auto operation) {
    if (operation == fixture::Operation::kCommit) state.owner = 1;
  };
  CHECK_THROWS(sorting::SortEquipment(world, static_cast<int>(Category::kGem),
                                      kStrength));
  CHECK(world.owners[0].Order(Category::kGem) == std::vector{first});
  CHECK(world.owners[1].Order(Category::kGem) == before);
}

TEST_CASE(
    "Container empty sorts stay empty and invalid native rows are refused",
    "[container-sorting]") {
  fixture::World world;
  CHECK_NOTHROW(sorting::SortWeapons(world, kStrength));
  CHECK_NOTHROW(sorting::SortShields(world, kStrength));
  CHECK_NOTHROW(sorting::SortMisc(world, 56));
  const auto item =
      sample::Take(world.owners[0].items.Deliver(sample::Weapon()));
  world.owners[0].RebuildOrders();
  sample::Accept(world.owners[0].items.Remove(item));
  CHECK_THROWS(sorting::SortWeapons(world, kStrength));
  CHECK_THROWS(sorting::SortEquipment(world, -1, kStrength));
}
