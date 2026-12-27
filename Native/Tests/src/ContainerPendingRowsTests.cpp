#include <array>
#include <bit>
#include <cstdint>
#include <utility>

#include <catch2/catch_test_macros.hpp>

#include "Items/ContainerTransfers.hpp"
#include "Menu/ContainerPendingRowsWorld.hpp"

namespace {
namespace tests = container_pending_rows_tests;
namespace rows = VS::Menu::container;
namespace items = VS::Items;
namespace framework = VS::Menu::Framework;
namespace sample = container_test_models;
using tests::World;
using Category = items::ItemCategory;
using Table = items::InventoryTable;
}  // namespace

TEST_CASE("F02979 searches the complete 64-entry native pending list",
          "[container-pending-rows][F02979]") {
  World world;
  for (std::size_t row = 0; row < rows::kPendingTransferEntries; ++row) {
    world.first_pending.push_back(
        sample::Take(world.second.storage.items.Add(sample::Misc(100))));
  }
  CHECK(rows::FindPendingTransfer(world.first_pending.back(), world) == 64);
  const auto absent =
      sample::Take(world.second.storage.items.Add(sample::Gem()));
  CHECK(rows::FindPendingTransfer(absent, world) == 0);
}

TEST_CASE("F02979 refuses stale foreign default and invalid-table handles",
          "[container-pending-rows][F02979]") {
  World world;
  const auto item = sample::Take(world.second.storage.items.Add(sample::Gem()));
  world.first_pending = {item};
  const auto foreign =
      sample::Take(world.first.storage.items.Add(sample::Gem()));
  auto bad_table = item;
  bad_table.table = std::bit_cast<Table>(std::uint8_t{255});
  CHECK_THROWS(rows::FindPendingTransfer(foreign, world));
  CHECK_THROWS(rows::FindPendingTransfer({}, world));
  CHECK_THROWS(rows::FindPendingTransfer(bad_table, world));
  sample::Accept(world.second.storage.items.Remove(item));
  CHECK_THROWS(rows::FindPendingTransfer(item, world));
}

TEST_CASE("F02980 appends valid pending handles without duplicating them",
          "[container-pending-rows][F02980]") {
  World world;
  const auto first =
      sample::Take(world.second.storage.items.Add(sample::Misc()));
  const auto second =
      sample::Take(world.second.storage.items.Add(sample::Gem()));
  rows::AppendPendingTransfer(first, world);
  rows::AppendPendingTransfer(second, world);
  rows::AppendPendingTransfer(first, world);
  CHECK(world.first_pending == std::vector{first, second});
}

TEST_CASE("F02980 preserves full capacity on an additional append refusal",
          "[container-pending-rows][F02980]") {
  World world;
  for (std::size_t row = 0; row < rows::kPendingTransferEntries; ++row) {
    rows::AppendPendingTransfer(
        sample::Take(world.second.storage.items.Add(sample::Misc(100))), world);
  }
  const auto extra =
      sample::Take(world.second.storage.items.Add(sample::Gem()));
  const auto before = world.first_pending;
  CHECK_THROWS(rows::AppendPendingTransfer(extra, world));
  CHECK(world.first_pending == before);
  CHECK(world.second.storage.items.Check(extra).has_value());
}

TEST_CASE("F02980 pending selections do not truncate misc slots above 255",
          "[container-pending-rows][F02980][F02982]") {
  World world;
  auto policy = items::kStoragePolicy;
  policy.capacities[static_cast<std::size_t>(Table::kMisc)] = 601;
  items::InventoryState state;
  state.misc.push_back({600, sample::Misc()});
  world.second.storage = tests::NamedStorage(policy, state);
  const auto item =
      sample::Handle(world.second.storage.items, Table::kMisc, 600);
  rows::AppendPendingTransfer(item, world);
  CHECK(rows::FindPendingTransfer(item, world) == 1);
  CHECK(rows::BuildItemRows(Category::kManage, world) == 1);
  CHECK(world.output[0].item == item);
}

TEST_CASE("F02981 stably rebuilds pending handles and removes stale duplicates",
          "[container-pending-rows][F02981]") {
  World world;
  tests::Populate(world.second);
  auto& inventory = world.second.storage.items;
  const auto misc = sample::Handle(inventory, Table::kMisc);
  const auto blade = sample::Handle(inventory, Table::kBlade);
  world.first_pending = {{}, misc, blade, misc};
  rows::RebuildPendingTransfers(world);
  CHECK(world.first_pending[0] == misc);
  CHECK(world.first_pending[1] == blade);
  CHECK(world.first_pending.size() == 7);
  CHECK(std::ranges::count(world.first_pending, misc) == 1);
}

TEST_CASE("F02981 refuses oversized staging without partially replacing rows",
          "[container-pending-rows][F02981]") {
  World world;
  for (std::size_t row = 0; row <= rows::kPendingTransferEntries; ++row) {
    sample::Take(world.second.storage.items.Add(sample::Misc(100)));
  }
  const auto first = sample::Handle(world.second.storage.items, Table::kMisc);
  world.first_pending = {first};
  CHECK_THROWS(rows::RebuildPendingTransfers(world));
  CHECK(world.first_pending == std::vector{first});
}

TEST_CASE("F02981 last default misc slot remains a visible pending row",
          "[container-pending-rows][F02981][F02982]") {
  World world;
  items::InventoryState state;
  state.misc.push_back({255, sample::Misc()});
  world.second.storage = tests::NamedStorage(items::kStoragePolicy, state);
  rows::RebuildPendingTransfers(world);
  const auto item =
      sample::Handle(world.second.storage.items, Table::kMisc, 255);
  CHECK(world.first_pending == std::vector{item});
  CHECK(rows::BuildItemRows(Category::kManage, world) == 1);
  rows::RebuildPendingTransfers(world);
  CHECK(world.first_pending == std::vector{item});
}

TEST_CASE("F02981 repeated entry rebinds pending rows to the replacement owner",
          "[container-pending-rows][F02981]") {
  World world;
  const auto old = sample::Take(world.second.storage.items.Add(sample::Misc()));
  world.first_pending = {old};
  auto replacement = world.second.storage;
  world.second.storage = std::move(replacement);
  rows::RebuildPendingTransfers(world);
  const auto current = sample::Handle(world.second.storage.items, Table::kMisc);
  CHECK(current != old);
  CHECK(world.first_pending == std::vector{current});
  CHECK(rows::BuildItemRows(Category::kManage, world) == 1);
}

TEST_CASE(
    "F02982 formats every category from native model and shared templates",
    "[container-pending-rows][F02982]") {
  World world;
  tests::Populate(world.first);
  for (std::size_t value = 0; value < items::kInventoryTableCount; ++value) {
    const auto category = static_cast<Category>(value);
    CHECK(rows::BuildItemRows(category, world) == 1);
    CHECK(world.output[0].stored);
    const auto& row = world.output[0];
    if (row.label) {
      CHECK_FALSE(row.label->name.empty());
      CHECK_FALSE(row.label->help.empty());
    } else {
      CHECK_FALSE(row.text.DetailLine().empty());
      CHECK(world.host.inventory == &world.first.storage.items);
    }
  }
  CHECK(world.types[0] == (1U << 9));
}

TEST_CASE("F02982 native parent and equipment handles determine restrictions",
          "[container-pending-rows][F02982]") {
  World world;
  world.first.storage = tests::NamedStorage(items::kCarriedPolicy);
  tests::Populate(world.first);
  auto& inventory = world.first.storage.items;
  const auto weapon = sample::Handle(inventory, Table::kWeapon);
  CHECK(rows::BuildItemRows(Category::kBlade, world) == 1);
  CHECK((world.types[0] & tests::kRestrictionMask) == tests::kAttached);
  sample::Accept(inventory.SetEquipped(weapon, true));
  CHECK(rows::BuildItemRows(Category::kBlade, world) == 1);
  CHECK((world.types[0] & tests::kRestrictionMask) == tests::kEquipped);
}

TEST_CASE("Equipped shield gems retain transfer restrictions",
          "[container-pending-rows][F02982]") {
  World world;
  world.first.storage = tests::NamedStorage(items::kCarriedPolicy);
  auto& inventory = world.first.storage.items;
  const auto shield =
      sample::Take(inventory.Deliver(sample::Shield({sample::Gem()})));
  sample::Take(inventory.Add(sample::Gem(262)));
  world.first.storage.RebuildOrders();
  sample::Accept(inventory.SetEquipped(shield, true));
  CHECK(rows::BuildItemRows(Category::kGem, world) == 2);
  CHECK((world.types[0] & tests::kRestrictionMask) == tests::kEquipped);
  CHECK((world.types[1] & tests::kRestrictionMask) == 0);
  sample::Accept(inventory.SetEquipped(shield, false));
  CHECK(rows::BuildItemRows(Category::kGem, world) == 2);
  CHECK((world.types[0] & tests::kRestrictionMask) == tests::kAttached);
}

TEST_CASE("F02982 shield sockets determine native pending attachment flags",
          "[container-pending-rows][F02982]") {
  World world;
  const auto shield = sample::Take(
      world.second.storage.items.Deliver(sample::Shield({sample::Gem()})));
  rows::RebuildPendingTransfers(world);
  CHECK(rows::BuildItemRows(Category::kManage, world) == 2);
  CHECK(world.output[0].item == shield);
  CHECK((world.types[1] & tests::kRestrictionMask) == tests::kPendingAttached);
}

TEST_CASE("F02982 pending rows keep their captured owner across UI callbacks",
          "[container-pending-rows][F02982]") {
  World world;
  const auto item =
      sample::Take(world.second.storage.items.Add(sample::Misc()));
  world.first_pending = {item};
  world.on_store = [&](std::size_t) { world.staging = &world.first; };
  CHECK(rows::BuildItemRows(Category::kManage, world) == 1);
  CHECK(world.output[0].records == &world.second);
  CHECK(world.output[0].item == item);
  CHECK(world.staging_queries == 1);
}

TEST_CASE("F02982 refuses invalid pending handles without publishing a row",
          "[container-pending-rows][F02982]") {
  World world;
  world.first_pending = {
      sample::Take(world.first.storage.items.Add(sample::Misc()))};
  CHECK_THROWS(rows::BuildItemRows(Category::kManage, world));
  CHECK_FALSE(world.output[0].stored);
}

TEST_CASE(
    "F02982 captured active order cannot select another owner's same slot",
    "[container-pending-rows][F02982]") {
  World world;
  sample::Take(world.first.storage.items.Add(sample::Misc()));
  sample::Take(world.first.storage.items.Add(sample::Misc(2, 324)));
  world.first.storage.RebuildOrders();
  sample::Take(world.second.storage.items.Add(sample::Misc()));
  sample::Take(world.second.storage.items.Add(sample::Misc(9, 324)));
  world.on_store = [&](std::size_t) { world.active = &world.second; };
  CHECK_THROWS(rows::BuildItemRows(Category::kMisc, world));
  CHECK(world.output[0].records == &world.first);
  CHECK_FALSE(world.output[1].stored);
  CHECK(world.order_queries == 1);
}

TEST_CASE("F02982 equipment flags never follow an equal-slot foreign owner",
          "[container-pending-rows][F02982]") {
  World world;
  tests::Populate(world.first);
  world.second.storage = tests::NamedStorage(items::kCarriedPolicy);
  tests::Populate(world.second);
  sample::Accept(world.second.storage.items.SetEquipped(
      sample::Handle(world.second.storage.items, Table::kWeapon), true));
  world.on_store = [&](std::size_t) { world.active = &world.second; };
  CHECK(rows::BuildItemRows(Category::kWeapon, world) == 1);
  CHECK(world.output[0].records == &world.first);
  CHECK((world.types[0] & tests::kRestrictionMask) == 0);
  const auto& name = world.output[0].text.name;
  REQUIRE(name.has_value());
  if (!name) return;
  CHECK(name->item ==
        sample::Handle(world.first.storage.items, Table::kWeapon));
}

TEST_CASE("F02982 stale active generations cannot name replacement instances",
          "[container-pending-rows][F02982]") {
  World world;
  const auto old = sample::Take(world.first.storage.items.Add(sample::Misc()));
  world.first.storage.RebuildOrders();
  sample::Accept(world.first.storage.items.Remove(old));
  sample::Take(world.first.storage.items.Add(sample::Misc(8)));
  CHECK_THROWS(rows::BuildItemRows(Category::kMisc, world));
  CHECK_FALSE(world.output[0].stored);
}

TEST_CASE("F02982 formats all 256 default misc rows without byte truncation",
          "[container-pending-rows][F02982]") {
  World world;
  for (std::size_t slot = 0; slot < tests::kRowCount; ++slot) {
    sample::Take(world.first.storage.items.Add(sample::Misc()));
  }
  world.first.storage.RebuildOrders();
  CHECK(rows::BuildItemRows(Category::kMisc, world) == tests::kRowCount);
  CHECK(world.output.back().stored);
  CHECK(world.output.back().item.slot == tests::kLastMiscSlot);
  const auto& label = world.output.back().label;
  if (!label) FAIL("missing last stack label");
  CHECK(label->help == "text.consumable.item-323.help");
}

TEST_CASE("F02982 short descriptions preserve earlier rows and native contents",
          "[container-pending-rows][F02982]") {
  World world;
  sample::Take(world.first.storage.items.Add(sample::Misc()));
  sample::Take(world.first.storage.items.Add(sample::Misc()));
  world.first.storage.RebuildOrders();
  const auto before = world.first.storage.items.State();
  CHECK(rows::BuildItemRows(Category::kMisc, world) == 2);
  CHECK(world.output[0].stored);
  CHECK(world.output[1].stored);
  CHECK(world.output[1].item.slot == 1);
  CHECK(world.output[1].label.has_value());
  CHECK(world.first.storage.items.State() == before);
}
