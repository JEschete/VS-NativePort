#include <array>
#include <limits>

#include <catch2/catch_test_macros.hpp>

#include "Items/ContainerTransfers.hpp"
#include "Menu/ContainerCapacityWorld.hpp"

namespace {
namespace items = VS::Items;
namespace capacity = VS::Menu::container;
namespace framework = VS::Menu::Framework;
namespace samples = container_capacity_tests;
namespace model = container_test_models;
using samples::World;
using Table = items::InventoryTable;
using Category = items::ItemCategory;
constexpr std::uint32_t kGray = 0x808080;
constexpr std::uint32_t kBelowHalf = 0x804020;
}  // namespace

TEST_CASE("F02971 highlights strictly below half rather than equality",
          "[container-capacity][F02971]") {
  World world;
  constexpr auto kPosition = framework::PackXy(112, 100);
  capacity::DrawCapacityCount(
      world, {.limit = 8, .position = kPosition, .occupied = 3});
  CHECK(world.draws.at(0).value.value == 8);
  CHECK(world.draws.at(1).text == "/");
  CHECK(world.draws.at(2).value.position == kPosition - 32U);
  CHECK(world.draws.at(2).value.color == kBelowHalf);
  world.draws.clear();
  capacity::DrawCapacityCount(
      world, {.limit = 8, .position = kPosition, .occupied = 4});
  CHECK(world.draws.at(2).value.color == kGray);
}

TEST_CASE("F02971 keeps packed subtraction and signed doubling wrap",
          "[container-capacity][F02971]") {
  World world;
  capacity::DrawCapacityCount(
      world, {.limit = 1,
              .position = framework::PackXy(0, 100),
              .occupied = std::numeric_limits<std::int32_t>::max()});
  CHECK(world.draws.at(1).value.position == 0x0063FFE0);
  CHECK(world.draws.at(2).value.color == kBelowHalf);
  CHECK(world.draws.at(2).value.value ==
        std::numeric_limits<std::int32_t>::max());
}

TEST_CASE("F02972 renders seven real category counts and original labels",
          "[container-capacity][F02972]") {
  World world;
  for (std::size_t value = 0; value < items::kInventoryTableCount; ++value) {
    const auto category = static_cast<Category>(value);
    samples::Fill(world.bag, category, value + 1);
    samples::Fill(world.destination, category, value + 2);
  }
  capacity::DrawStorageCapacities(world);
  CHECK(world.draws.size() == 51);
  CHECK(world.draws.at(0).text == "GADGET BAG");
  CHECK(world.draws.at(1).text == "CONTAINER");
  CHECK(world.draws.at(5).text == "$WEAPON");
  CHECK(world.draws.at(47).text == "$MISC");
  CHECK(world.draws.back().value.value == 8);
  CHECK(world.draws.back().value.position == framework::PackXy(216, 172));
}

TEST_CASE("F02972 observes later capacities after real draw callbacks",
          "[container-capacity][F02972]") {
  World world;
  world.number_callback = [&] { world.limits.at(6) = 201; };
  capacity::DrawStorageCapacities(world);
  CHECK(world.draws.at(48).value.value == 201);
  CHECK(world.draws.at(48).value.position == framework::PackXy(248, 172));
}

TEST_CASE("F02973 counts valid sparse native weapon sockets",
          "[container-capacity][F02973]") {
  auto source = model::Storage();
  const auto weapon = samples::ArmedWeapon(source);
  CHECK(items::CountContainerWeaponGems(weapon, source) == 2);
  model::Accept(source.items.SetGems(weapon, {}));
  CHECK(items::CountContainerWeaponGems(weapon, source) == 0);
}

TEST_CASE("F02973 rejects missing stale and foreign native weapons",
          "[container-capacity][F02973]") {
  auto source = model::Storage();
  const auto weapon = samples::ArmedWeapon(source);
  auto copy = source;
  CHECK_THROWS(items::CountContainerWeaponGems(weapon, copy));
  model::Accept(source.items.Remove(weapon));
  CHECK_THROWS(items::CountContainerWeaponGems(weapon, source));
  CHECK_THROWS(items::CountContainerWeaponGems({}, source));
}

TEST_CASE("F02974 counts shield gem slots without packed parent references",
          "[container-capacity][F02974]") {
  auto source = model::Storage();
  const auto shield = model::Take(
      source.items.Deliver(model::Shield({model::Gem(), model::Gem(262)})));
  CHECK(items::CountContainerShieldGems(shield, source) == 2);
  model::Accept(source.items.SetGems(shield, {}));
  CHECK(items::CountContainerShieldGems(shield, source) == 0);
}

TEST_CASE("F02974 refuses a wrong native item category",
          "[container-capacity][F02974]") {
  auto source = model::Storage();
  const auto gem = model::Take(source.items.Add(model::Gem()));
  CHECK_THROWS(items::CountContainerShieldGems(gem, source));
  CHECK_THROWS(items::CountContainerShieldGems({}, source));
}

TEST_CASE("F02975 measures equality and one beyond every real category",
          "[container-capacity][F02975]") {
  for (std::size_t value = 0; value < items::kInventoryTableCount; ++value) {
    World world;
    const auto category = static_cast<Category>(value);
    samples::Fill(world.destination, category, world.limits[value] - 1);
    CHECK_FALSE(capacity::WouldExceedCapacity(category, 1, world));
    CHECK(capacity::WouldExceedCapacity(category, 2, world));
  }
}

TEST_CASE("F02975 includes staging without overflowing the capacity sum",
          "[container-capacity][F02975]") {
  World world;
  samples::Fill(world.destination, Category::kGem, 1);
  world.staging = &world.destination;
  world.limit_callback = [&] { world.limits.at(5) = 2; };
  CHECK_FALSE(capacity::WouldExceedCapacity(Category::kGem, 0, world));
  CHECK(capacity::WouldExceedCapacity(Category::kGem, 1, world));
  CHECK(capacity::WouldExceedCapacity(
      Category::kGem, std::numeric_limits<std::int32_t>::max(), world));
  CHECK_THROWS(capacity::WouldExceedCapacity(Category::kGem, -1, world));
}

TEST_CASE("F02976 reserves the assembly and all parts within 64 pending rows",
          "[container-capacity][F02976]") {
  World world;
  const auto weapon = samples::ArmedWeapon(world.source);
  samples::Fill(world.staged, Category::kMisc, 59);
  CHECK(capacity::TransferCapacityError(weapon, world) ==
        capacity::TransferError::kFits);
  samples::Fill(world.staged, Category::kMisc, 60);
  CHECK(capacity::TransferCapacityError(weapon, world) ==
        capacity::TransferError::kPendingListFull);
}

TEST_CASE("F02976 checks every assembly dependency using the receiving policy",
          "[container-capacity][F02976]") {
  for (const auto table :
       {Table::kWeapon, Table::kBlade, Table::kGrip, Table::kGem}) {
    World world;
    const auto weapon = samples::ArmedWeapon(world.source);
    auto policy = items::kStoragePolicy;
    policy.capacities[static_cast<std::size_t>(table)] = 0;
    world.destination = model::Storage(policy);
    CHECK(capacity::TransferCapacityError(weapon, world) ==
          capacity::TransferError::kDestinationFull);
  }
}

TEST_CASE("F02976 full pending storage still permits a complete misc merge",
          "[container-capacity][F02976]") {
  World world;
  for (std::size_t row = 0; row < capacity::kPendingTransferEntries; ++row) {
    model::Take(world.staged.items.Add(model::Misc(row == 0 ? 99 : 100)));
  }
  const auto item = model::Take(world.source.items.Add(model::Misc(1)));
  CHECK(capacity::TransferCapacityError(item, world) ==
        capacity::TransferError::kFits);
  model::Accept(world.source.items.Update(item, model::Misc(2)));
  CHECK(capacity::TransferCapacityError(item, world) ==
        capacity::TransferError::kPendingListFull);
}

TEST_CASE("F02976 rejects stale and foreign handles even when pending is full",
          "[container-capacity][F02976]") {
  World world;
  samples::Fill(world.staged, Category::kGem,
                capacity::kPendingTransferEntries);
  const auto foreign = model::Take(world.destination.items.Add(model::Gem()));
  CHECK_THROWS(capacity::TransferCapacityError(foreign, world));
  CHECK_THROWS(capacity::TransferCapacityError({}, world));
}

TEST_CASE("F02976 shield gems honor equality and staged destination occupancy",
          "[container-capacity][F02976]") {
  World world;
  const auto shield = model::Take(world.source.items.Deliver(
      model::Shield({model::Gem(), model::Gem(262)})));
  samples::Fill(world.destination, Category::kGem, items::kContainerGems - 2);
  CHECK(capacity::TransferCapacityError(shield, world) ==
        capacity::TransferError::kFits);
  model::Take(world.staged.items.Add(model::Gem()));
  CHECK(capacity::TransferCapacityError(shield, world) ==
        capacity::TransferError::kDestinationFull);
}

TEST_CASE("F02977 undo returns a staged item and immediately removes its row",
          "[container-capacity][F02977]") {
  World world;
  const auto gem = model::Take(world.staged.items.Add(model::Gem()));
  world.pending = {gem};
  capacity::UndoPendingTransfer(0, world);
  CHECK(world.pending.empty());
  CHECK(world.staged.items.State().gems.empty());
  CHECK(world.source.items.State().gems.size() == 1);
  CHECK_FALSE(world.staged.items.Check(gem).has_value());
}

TEST_CASE(
    "F02977 full undo destination retains staged items and pending handles",
    "[container-capacity][container-rollback][F02977]") {
  World world;
  samples::Fill(world.source, Category::kGem, items::kContainerGems);
  const auto gem = model::Take(world.staged.items.Add(model::Gem()));
  world.pending = {gem};
  const auto before = world.source.items.State();
  CHECK_THROWS(capacity::UndoPendingTransfer(0, world));
  CHECK(world.source.items.State() == before);
  CHECK(world.staged.items.Check(gem).has_value());
  CHECK(world.pending == std::vector{gem});
}

TEST_CASE("F02977 refuses invalid undo rows and stale pending generations",
          "[container-capacity][F02977]") {
  World world;
  const auto gem = model::Take(world.staged.items.Add(model::Gem()));
  world.pending = {gem};
  model::Accept(world.staged.items.Remove(gem));
  CHECK_THROWS(capacity::UndoPendingTransfer(-1, world));
  CHECK_THROWS(capacity::UndoPendingTransfer(1, world));
  CHECK_THROWS(capacity::UndoPendingTransfer(0, world));
  CHECK(world.source.items.State().gems.empty());
}

TEST_CASE(
    "F02978 staging moves the complete native tree into pending ownership",
    "[container-capacity][F02978]") {
  World world;
  const auto weapon = samples::ArmedWeapon(world.source);
  capacity::StageItemTransfer(weapon, world);
  CHECK(world.source.items.State().weapons.empty());
  CHECK(world.source.items.State().grips.empty());
  CHECK(world.source.items.State().gems.empty());
  CHECK(world.staged.items.State().weapons.size() == 1);
  CHECK(world.staged.items.State().gems.size() == 2);
  CHECK(world.pending.size() == 5);
  CHECK_FALSE(world.source.items.Check(weapon).has_value());
}

TEST_CASE("F02978 failed staging preserves source values and handle identity",
          "[container-capacity][container-rollback][F02978]") {
  World world;
  samples::Fill(world.destination, Category::kGem, items::kContainerGems);
  const auto gem = model::Take(world.source.items.Add(model::Gem()));
  const auto before = world.source.items.State();
  CHECK_THROWS(capacity::StageItemTransfer(gem, world));
  CHECK(world.source.items.State() == before);
  CHECK(world.source.items.Check(gem).has_value());
  CHECK(world.staged.items.State().gems.empty());
  CHECK(world.pending.empty());
}

TEST_CASE("F02978 aliased staging cannot delete the selected source",
          "[container-capacity][container-rollback][F02978]") {
  World world;
  const auto gem = model::Take(world.source.items.Add(model::Gem()));
  world.staging = &world.source;
  const auto before = world.source.items.State();
  CHECK_THROWS(capacity::StageItemTransfer(gem, world));
  CHECK(world.source.items.State() == before);
  CHECK(world.pending.empty());
}
