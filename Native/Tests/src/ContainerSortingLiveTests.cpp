#include <utility>

#include <catch2/catch_test_macros.hpp>

#include "Items/ContainerIndexingLiveFixture.hpp"
#include "Menu/Container/ContainerSortingLive.hpp"

namespace {
namespace sorting = VS::Menu::container;
namespace items = VS::Items;
namespace sample = container_test_models;
using container_indexing_tests::LiveFixture;
using Category = items::ItemCategory;
using Table = items::InventoryTable;
constexpr int kStrength = 8;
}  // namespace

TEST_CASE("F02961 live weapon sorting changes UI order but not native storage",
          "[container-sorting-live][F02961]") {
  LiveFixture fixture;
  auto& owner = fixture.owner;
  VS::Menu::container::containerData = &owner;
  const auto bronze = sample::Take(owner.items.Deliver(sample::Weapon()));
  auto iron_delivery = sample::Weapon();
  iron_delivery.blade.material = "material.iron";
  const auto iron = sample::Take(owner.items.Deliver(std::move(iron_delivery)));
  owner.RebuildOrders();
  owner.SetOrder(Category::kWeapon, std::array{iron, bronze});
  const auto before = owner.items.State();
  sorting::SortLiveWeapons(1);
  CHECK(owner.Order(Category::kWeapon) == std::vector{bronze, iron});
  CHECK(owner.items.State() == before);
}

TEST_CASE("F02963 live shield sorting includes signed native gem attributes",
          "[container-sorting-live][F02963]") {
  LiveFixture fixture;
  auto& owner = fixture.owner;
  VS::Menu::container::containerData = &owner;
  auto gem = sample::Gem();
  gem.attributes.strength = -270;
  auto low_delivery = sample::Shield({std::move(gem)});
  low_delivery.base.attributes.strength = 300;
  const auto low = sample::Take(owner.items.Deliver(std::move(low_delivery)));
  auto high_delivery = sample::Shield();
  high_delivery.base.attributes.strength = 100;
  const auto high = sample::Take(owner.items.Deliver(std::move(high_delivery)));
  owner.RebuildOrders();
  sorting::SortLiveShields(kStrength);
  CHECK(owner.Order(Category::kShield) == std::vector{high, low});
  CHECK(owner.items.State().gems.front().item.attributes.strength == -270);
}

TEST_CASE("F02965 live misc sorting retains slot 256 and equal-count order",
          "[container-sorting-live][F02965]") {
  LiveFixture fixture;
  items::InventoryState state;
  state.misc = {{0, sample::Misc(255)}, {255, sample::Misc(255, 324)}};
  fixture.owner = sample::Storage(items::kStoragePolicy, state);
  auto& owner = fixture.owner;
  VS::Menu::container::containerData = &owner;
  const auto first = sample::Handle(owner.items, Table::kMisc);
  const auto last = sample::Handle(owner.items, Table::kMisc, 255);
  owner.SetOrder(Category::kMisc, std::array{last, first});
  sorting::SortLiveMisc(56);
  CHECK(owner.Order(Category::kMisc) == std::vector{last, first});
  sorting::SortLiveMisc(0);
  CHECK(owner.Order(Category::kMisc) == std::vector{first, last});
  CHECK(owner.items.State() == state);
}

TEST_CASE("F02967 live native blade projection preserves unrelated fields",
          "[container-sorting-live][F02967]") {
  LiveFixture fixture;
  VS::Menu::container::containerData = &fixture.owner;
  auto blade = sample::Blade();
  blade.attributes.strength = -400;
  const auto item = sample::Take(fixture.owner.items.Add(blade));
  items::EquipmentPart target{};
  target.types.fill(91);
  sorting::CopyLiveEquipmentStats(&target, item);
  CHECK(target.id == 1);
  CHECK(target.strength == -400);
  CHECK(target.types.front() == 91);
  const auto next =
      sample::Take(fixture.replacement.items.Add(sample::Blade(2)));
  VS::Menu::container::containerData = &fixture.replacement;
  sorting::CopyLiveEquipmentStats(&target, next);
  CHECK(target.id == 2);
}

TEST_CASE("F02967 live grip armor and gem projections use native values",
          "[container-sorting-live][F02967]") {
  LiveFixture fixture;
  VS::Menu::container::containerData = &fixture.owner;
  const auto grip = sample::Take(fixture.owner.items.Add(sample::Grip()));
  const auto armor = sample::Take(fixture.owner.items.Add(sample::Armor()));
  const auto gem = sample::Take(fixture.owner.items.Add(sample::Gem()));
  items::EquipmentPart target{};
  target.current_dp = 65535;
  sorting::CopyLiveEquipmentStats(&target, grip);
  CHECK(target.current_dp == 65535);
  CHECK(target.strength == sample::Grip().attributes.strength);
  sorting::CopyLiveEquipmentStats(&target, armor);
  CHECK(target.strength == sample::Armor().attributes.strength);
  target.category = 9;
  sorting::CopyLiveEquipmentStats(&target, gem);
  CHECK(target.strength == sample::Gem().attributes.strength);
  CHECK(target.category == 9);
}

TEST_CASE("F02967 live equipment projection supports a slot above 255",
          "[container-sorting-live][F02967]") {
  LiveFixture fixture;
  auto policy = items::kStoragePolicy;
  policy.capacities[static_cast<std::size_t>(Table::kBlade)] = 601;
  items::InventoryState state;
  state.blades.push_back({600, sample::Blade()});
  fixture.owner = sample::Storage(policy, state);
  VS::Menu::container::containerData = &fixture.owner;
  const auto item = sample::Handle(fixture.owner.items, Table::kBlade, 600);
  items::EquipmentPart target{};
  sorting::CopyLiveEquipmentStats(&target, item);
  CHECK(target.id == 1);
  CHECK(target.strength == sample::Blade().attributes.strength);
}

TEST_CASE("F02968 live equipment sorting refreshes native values on reentry",
          "[container-sorting-live][F02968]") {
  LiveFixture fixture;
  auto& owner = fixture.owner;
  VS::Menu::container::containerData = &owner;
  CHECK_NOTHROW(sorting::SortLiveEquipment(static_cast<int>(Category::kBlade),
                                           kStrength));
  auto low = sample::Blade();
  low.attributes.strength = -270;
  auto high = sample::Blade(2);
  high.attributes.strength = 300;
  const auto first = sample::Take(owner.items.Add(low));
  const auto second = sample::Take(owner.items.Add(high));
  sorting::SortLiveEquipment(static_cast<int>(Category::kBlade), kStrength);
  CHECK(owner.Order(Category::kBlade) == std::vector{second, first});
  low.attributes.strength = 400;
  sample::Accept(owner.items.Update(first, low));
  sorting::SortLiveEquipment(static_cast<int>(Category::kBlade), kStrength);
  CHECK(owner.Order(Category::kBlade) == std::vector{first, second});
}
