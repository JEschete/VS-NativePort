#include <array>
#include <utility>

#include <catch2/catch_test_macros.hpp>

#include "Items/ContainerTestModels.hpp"
#include "Items/ContainerTransfers.hpp"

namespace {
namespace items = VS::Items;
namespace sample = container_test_models;
using Category = items::ItemCategory;
using Table = items::InventoryTable;
}  // namespace

TEST_CASE("Container category rows belong to their native screen owner",
          "[container-indexing][F02927]") {
  auto storage = sample::Storage();
  for (std::size_t value = 0; value < items::kInventoryTableCount; ++value) {
    const auto category = static_cast<Category>(value);
    CHECK(&items::ContainerCategoryIndices(category, storage) ==
          &storage.Order(category));
    CHECK(storage.Capacity(category) == items::kContainerCapacities[value]);
  }
  CHECK_THROWS(storage.Order(Category::kManage));
}

TEST_CASE("Container row lookup uses complete generation checked handles",
          "[container-indexing][F02928]") {
  auto storage = sample::Storage();
  const auto item = sample::Take(storage.items.Add(sample::Gem()));
  storage.RebuildOrders();
  const auto& order = storage.Order(Category::kGem);
  CHECK(items::FindContainerItemRow(item, order, storage) == 1);
  auto foreign = storage;
  CHECK_THROWS(items::FindContainerItemRow(item, foreign.Order(Category::kGem),
                                           foreign));
  sample::Accept(storage.items.Remove(item));
  CHECK_THROWS(items::FindContainerItemRow(item, order, storage));
}

TEST_CASE("Valid unlisted container handles have no display row",
          "[container-indexing][F02928]") {
  auto storage = sample::Storage();
  const auto listed = sample::Take(storage.items.Add(sample::Gem()));
  const auto unlisted = sample::Take(storage.items.Add(sample::Gem(262)));
  storage.SetOrder(Category::kGem, std::array{listed});
  const auto& order = storage.Order(Category::kGem);
  CHECK(items::FindContainerItemRow(unlisted, order, storage) == 0);
  CHECK(items::FindContainerItemRow(listed, order, storage) == 1);
}

TEST_CASE("Container row append rejects stale foreign and duplicate entries",
          "[container-indexing][F02929]") {
  auto storage = sample::Storage();
  const auto item = sample::Take(storage.items.Add(sample::Misc()));
  auto& order = storage.Order(Category::kMisc);
  items::AppendContainerItemIndex(item, order, storage);
  items::AppendContainerItemIndex(item, order, storage);
  CHECK(order == std::vector{item});
  auto copy = storage;
  CHECK_THROWS(items::AppendContainerItemIndex(
      sample::Handle(copy.items, Table::kMisc), order, storage));
  sample::Accept(storage.items.Remove(item));
  CHECK_THROWS(items::AppendContainerItemIndex(item, order, storage));
}

TEST_CASE("Container order replacement validates before changing UI metadata",
          "[container-indexing][F02929]") {
  auto storage = sample::Storage();
  const auto first = sample::Take(storage.items.Add(sample::Gem()));
  const auto second = sample::Take(storage.items.Add(sample::Gem(262)));
  storage.RebuildOrders();
  const auto before = storage.Order(Category::kGem);
  CHECK_THROWS(storage.SetOrder(Category::kGem, std::array{first, first}));
  CHECK_THROWS(storage.SetOrder(Category::kBlade, std::array{second}));
  CHECK(storage.Order(Category::kGem) == before);
  storage.SetOrder(Category::kGem, std::array{second, first});
  CHECK(storage.Order(Category::kGem) == std::vector{second, first});
  CHECK(storage.items.State().order.gems.empty());
}

TEST_CASE("Removing a container weapon removes all its owned parts atomically",
          "[container-indexing][F02930]") {
  auto storage = sample::Storage(items::kStoragePolicy, sample::SparseWeapon());
  const auto weapon = sample::Handle(storage.items, Table::kWeapon, 31);
  const auto gem = sample::Handle(storage.items, Table::kGem, 191);
  const auto loose = sample::Take(storage.items.Add(sample::Gem(262)));
  const auto before = storage.items.State();
  CHECK_THROWS(items::ClearContainerItem(gem, storage));
  CHECK(storage.items.State() == before);
  items::ClearContainerItem(weapon, storage);
  CHECK(storage.items.State().weapons.empty());
  CHECK(storage.items.State().blades.empty());
  CHECK(storage.items.State().grips.empty());
  CHECK_FALSE(storage.items.Check(gem).has_value());
  CHECK(storage.items.Check(loose).has_value());
}

TEST_CASE("Removing a shield keeps unrelated gems and retires its handles",
          "[container-indexing][F02930]") {
  auto storage = sample::Storage();
  const auto shield =
      sample::Take(storage.items.Deliver(sample::Shield({sample::Gem()})));
  const auto attached = sample::Handle(storage.items, Table::kGem);
  const auto loose = sample::Take(storage.items.Add(sample::Gem(262)));
  items::ClearContainerItem(shield, storage);
  CHECK_FALSE(storage.items.Check(shield).has_value());
  CHECK_FALSE(storage.items.Check(attached).has_value());
  CHECK(storage.items.Check(loose).has_value());
}

TEST_CASE(
    "Container occupancy distinguishes missing slots from invalid handles",
    "[container-indexing][F02931]") {
  auto storage = sample::Storage();
  const auto old = sample::Take(storage.items.Add(sample::Misc()));
  CHECK(items::ContainerItemId(Category::kMisc, 0, storage) == old);
  CHECK_FALSE(items::ContainerItemId(Category::kMisc, 1, storage));
  sample::Accept(storage.items.Remove(old));
  const auto replacement = sample::Take(storage.items.Add(sample::Misc(9)));
  CHECK(old.slot == replacement.slot);
  CHECK(old != replacement);
  CHECK_THROWS(items::ClearContainerItem(old, storage));
  CHECK(storage.items.Misc(replacement)->count == 9);
}

TEST_CASE("Full default storage tables retain the last misc slot",
          "[container-indexing][F02932][F02933]") {
  auto storage = sample::Storage();
  for (std::size_t slot = 0; slot < items::kContainerMisc; ++slot) {
    sample::Take(storage.items.Add(sample::Misc(100)));
  }
  CHECK(items::CountContainerItems(Category::kMisc, storage) == 256);
  CHECK(items::FindEmptyContainerSlot(Category::kMisc, storage) == 256);
  const auto last = sample::Handle(storage.items, Table::kMisc, 255);
  items::ClearContainerItem(last, storage);
  CHECK(items::CountContainerItems(Category::kMisc, storage) == 255);
  CHECK(items::FindEmptyContainerSlot(Category::kMisc, storage) == 255);
  CHECK_FALSE(storage.items.Check(last).has_value());
}

TEST_CASE("Container display and occupancy support slots above 255",
          "[container-indexing][F02927][F02928][F02931]") {
  auto policy = items::kStoragePolicy;
  policy.capacities[static_cast<std::size_t>(Table::kMisc)] = 601;
  items::InventoryState state;
  state.misc.push_back({600, sample::Misc()});
  auto storage = sample::Storage(policy, state);
  const auto item = sample::Handle(storage.items, Table::kMisc, 600);
  CHECK(storage.Order(Category::kMisc) == std::vector{item});
  CHECK(items::FindContainerItemRow(item, storage.Order(Category::kMisc),
                                    storage) == 1);
  CHECK(items::ContainerItemId(Category::kMisc, 600, storage) == item);
  CHECK_THROWS(items::ContainerItemId(Category::kMisc, 601, storage));
}

TEST_CASE("A zero-capacity container table has no fabricated free instance",
          "[container-indexing][F02932][F02933]") {
  auto policy = items::kStoragePolicy;
  policy.capacities[static_cast<std::size_t>(Table::kGem)] = 0;
  auto storage = sample::Storage(policy);
  CHECK(items::CountContainerItems(Category::kGem, storage) == 0);
  CHECK(items::FindEmptyContainerSlot(Category::kGem, storage) == 0);
  CHECK_FALSE(storage.items.Add(sample::Gem()).has_value());
  CHECK_THROWS(items::ContainerItemId(Category::kGem, 0, storage));
}

TEST_CASE("Copied chest UI orders rebind while moved owners keep identity",
          "[container-indexing][F02927][F02929]") {
  auto storage = sample::Storage();
  const auto first = sample::Take(storage.items.Add(sample::Gem()));
  const auto second = sample::Take(storage.items.Add(sample::Gem(262)));
  storage.SetOrder(Category::kGem, std::array{second, first});
  auto copy = storage;
  const auto copied_second =
      sample::Handle(copy.items, Table::kGem, second.slot);
  CHECK(copy.Order(Category::kGem).front() == copied_second);
  CHECK_FALSE(copy.items.Check(second).has_value());
  auto moved = std::move(storage);
  CHECK(moved.items.Check(second).has_value());
  CHECK(moved.Order(Category::kGem) == std::vector{second, first});
}

TEST_CASE("Container order rebuilding drops stale rows without slot aliasing",
          "[container-indexing][F02929][F02930]") {
  auto storage = sample::Storage();
  const auto first = sample::Take(storage.items.Add(sample::Gem()));
  const auto second = sample::Take(storage.items.Add(sample::Gem(262)));
  storage.SetOrder(Category::kGem, std::array{first, second});
  sample::Accept(storage.items.Remove(first));
  const auto replacement = sample::Take(storage.items.Add(sample::Gem(263)));
  storage.RebuildOrder(Category::kGem);
  CHECK(storage.Order(Category::kGem) == std::vector{second, replacement});
  CHECK(storage.items.State().order.gems.empty());
}
