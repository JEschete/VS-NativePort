#include <array>

#include <catch2/catch_test_macros.hpp>

#include "Items/ContainerIndexingLiveFixture.hpp"

namespace {
namespace items = VS::Items;
namespace sample = container_test_models;
using container_indexing_tests::LiveFixture;
using Category = items::ItemCategory;
using Table = items::InventoryTable;
}  // namespace

TEST_CASE("F02927 live category rows are owned handle vectors",
          "[container-indexing-live][F02927]") {
  LiveFixture fixture;
  for (std::size_t value = 0; value < items::kInventoryTableCount; ++value) {
    CHECK(&items::LiveContainerCategoryIndices(static_cast<int>(value),
                                               &fixture.owner) ==
          &fixture.owner.Order(static_cast<Category>(value)));
  }
}

TEST_CASE("F02928 live lookup resolves full handles rather than slot bytes",
          "[container-indexing-live][F02928]") {
  LiveFixture fixture;
  items::InventoryState state;
  state.misc.push_back({255, sample::Misc()});
  fixture.owner = sample::Storage(items::kStoragePolicy, state);
  const auto item = sample::Handle(fixture.owner.items, Table::kMisc, 255);
  CHECK(items::FindLiveContainerItemRow(item, &fixture.owner) == 1);
}

TEST_CASE("F02929 live append preserves existing native display rows",
          "[container-indexing-live][F02929]") {
  LiveFixture fixture;
  const auto first = sample::Take(fixture.owner.items.Add(sample::Gem()));
  const auto second = sample::Take(fixture.owner.items.Add(sample::Gem(262)));
  items::AppendLiveContainerItemIndex(second, &fixture.owner);
  items::AppendLiveContainerItemIndex(first, &fixture.owner);
  CHECK(fixture.owner.Order(Category::kGem) == std::vector{second, first});
  CHECK(fixture.owner.items.State().order.gems.empty());
}

TEST_CASE("F02930 live weapon clearing follows native assembly ownership",
          "[container-indexing-live][F02930]") {
  LiveFixture fixture;
  fixture.owner =
      sample::Storage(items::kStoragePolicy, sample::SparseWeapon());
  const auto weapon = sample::Handle(fixture.owner.items, Table::kWeapon, 31);
  items::ClearLiveContainerItem(weapon, &fixture.owner.items);
  CHECK(fixture.owner.items.State().weapons.empty());
  CHECK(fixture.owner.items.State().blades.empty());
  CHECK(fixture.owner.items.State().grips.empty());
  CHECK(fixture.owner.items.State().gems.empty());
}

TEST_CASE("F02930 live shield clearing does not remove another owner's gem",
          "[container-indexing-live][F02930]") {
  LiveFixture fixture;
  const auto shield = sample::Take(
      fixture.owner.items.Deliver(sample::Shield({sample::Gem()})));
  const auto other = sample::Take(fixture.replacement.items.Add(sample::Gem()));
  items::ClearLiveContainerItem(shield, &fixture.owner.items);
  CHECK(fixture.owner.items.State().gems.empty());
  CHECK(fixture.replacement.items.Check(other).has_value());
}

TEST_CASE("F02931 live occupancy queries use their explicit model owner",
          "[container-indexing-live][F02931]") {
  LiveFixture fixture;
  const auto first = sample::Take(fixture.owner.items.Add(sample::Misc()));
  const auto other =
      sample::Take(fixture.replacement.items.Add(sample::Misc()));
  VS::Menu::container::containerData = &fixture.replacement;
  CHECK(items::LiveContainerItemId(6, 0, &fixture.owner.items) == first);
  CHECK(items::LiveContainerItemId(6, 0, &fixture.replacement.items) == other);
  CHECK(first != other);
  CHECK_FALSE(items::LiveContainerItemId(6, 1, &fixture.owner.items));
}

TEST_CASE("F02932 live count follows occupied instances not stack quantities",
          "[container-indexing-live][F02932]") {
  LiveFixture fixture;
  const auto first = sample::Take(fixture.owner.items.Add(sample::Misc(100)));
  sample::Take(fixture.owner.items.Add(sample::Misc(1)));
  CHECK(items::CountLiveContainerItems(6, &fixture.owner.items) == 2);
  sample::Accept(fixture.owner.items.Remove(first));
  CHECK(items::CountLiveContainerItems(6, &fixture.owner.items) == 1);
}

TEST_CASE("F02933 live full-table sentinel respects native inventory policy",
          "[container-indexing-live][F02933]") {
  LiveFixture fixture;
  auto policy = items::kStoragePolicy;
  policy.capacities[static_cast<std::size_t>(Table::kMisc)] = 2;
  fixture.owner = sample::Storage(policy);
  sample::Take(fixture.owner.items.Add(sample::Misc(100)));
  const auto last = sample::Take(fixture.owner.items.Add(sample::Misc(100)));
  CHECK(items::FindLiveEmptyContainerSlot(6, &fixture.owner.items) == 2);
  sample::Accept(fixture.owner.items.Remove(last));
  CHECK(items::FindLiveEmptyContainerSlot(6, &fixture.owner.items) == 1);
}
