#include <array>
#include <cstddef>

#include <catch2/catch_test_macros.hpp>

#include "Items/ContainerTransfersLiveFixture.hpp"

namespace {
namespace items = VS::Items;
namespace sample = container_test_models;
using container_transfers_tests::LiveFixture;
using Table = items::InventoryTable;
using Category = items::ItemCategory;
}  // namespace

TEST_CASE("F02934 live misc preview uses the current receiving owner",
          "[container-transfers-live][F02934]") {
  LiveFixture fixture;
  const auto existing =
      sample::Take(fixture.storage->gadget_bag.items.Add(sample::Misc(99)));
  sample::Accept(fixture.storage->gadget_bag.items.SetOrder(
      Table::kMisc, std::array{existing}));
  const auto staged =
      sample::Take(fixture.storage->staged_transfer.Add(sample::Misc(2)));
  fixture.storage->items_to_transfer = {staged};
  items::PreviewLiveTransferredMisc();
  CHECK(fixture.storage->transfer_preview.State().misc[0].item.count == 100);
  CHECK(fixture.storage->transfer_preview.State().misc[1].item.count == 1);
  CHECK(fixture.storage->transfer_preview.State().order.misc.empty());
  VS::Menu::Framework::SessionContainer().storage = fixture.replacement.get();
  VS::Menu::container::otherStorage = &fixture.replacement->gadget_bag;
  items::PreviewLiveTransferredMisc();
  CHECK(fixture.replacement->transfer_preview.State().misc.empty());
  CHECK(fixture.storage->staged_transfer.Check(staged).has_value());
}

TEST_CASE("F02935 live count refresh follows replacement sessions",
          "[container-transfers-live][F02935]") {
  LiveFixture fixture;
  sample::Take(fixture.storage->gadget_bag.items.Add(sample::Misc()));
  items::RefreshLiveMiscTransferCount();
  CHECK(VS::Menu::container::transferredMiscCount == 1);
  VS::Menu::Framework::SessionContainer().storage = fixture.replacement.get();
  VS::Menu::container::otherStorage = &fixture.replacement->container;
  items::RefreshLiveMiscTransferCount();
  CHECK(VS::Menu::container::transferredMiscCount == 0);
  CHECK(fixture.storage->transfer_preview.State().misc.size() == 1);
}

TEST_CASE("F02936 live native copy preserves source identity and values",
          "[container-transfers-live][F02936]") {
  LiveFixture fixture;
  auto& source = fixture.storage->container.items;
  auto& target = fixture.storage->gadget_bag.items;
  const auto item = sample::Take(source.Add(sample::Misc(60)));
  const auto copied =
      sample::Take(items::CopyLiveContainerItem(target, item, source));
  CHECK(target.Misc(copied)->count == 60);
  CHECK(source.Check(item).has_value());
  CHECK_FALSE(target.Check(item).has_value());
}

TEST_CASE("Live container copy preserves full snapshots",
          "[container-transfers-live][F02936]") {
  for (const bool fits : {true, false}) {
    LiveFixture fixture;
    auto& source = fixture.storage->gadget_bag.items;
    const auto weapon =
        sample::Take(source.Deliver(sample::Weapon({sample::Gem()})));
    sample::Accept(source.SetEquipped(weapon, true));
    sample::Take(source.Add(sample::Armor()));
    const auto selected = sample::Take(source.Add(sample::Misc(fits ? 1 : 2)));
    const auto source_before = source.State();
    auto policy = items::kStoragePolicy;
    policy.capacities[static_cast<std::size_t>(Table::kMisc)] = 1;
    auto& target = fixture.storage->container.items;
    target = sample::Model(policy, sample::SparseWeapon());
    const auto held = sample::Take(target.Add(sample::Misc(99)));
    auto expected = target.State();
    if (fits) expected.misc.front().item.count = 100;
    CHECK(items::CopyLiveContainerItem(target, selected, source).has_value() ==
          fits);
    CHECK(source.State() == source_before);
    CHECK(target.State() == expected);
    CHECK(source.Check(weapon).has_value());
    CHECK(target.Check(held).has_value());
  }
}

TEST_CASE("F02936 live copy refuses a stale source without losing target items",
          "[container-transfers-live][F02936]") {
  LiveFixture fixture;
  auto& source = fixture.storage->container.items;
  auto& target = fixture.storage->gadget_bag.items;
  const auto stale = sample::Take(source.Add(sample::Gem()));
  sample::Accept(source.Remove(stale));
  const auto held = sample::Take(target.Add(sample::Gem()));
  CHECK_FALSE(items::CopyLiveContainerItem(target, stale, source).has_value());
  CHECK(target.Check(held).has_value());
  CHECK(target.State().gems.size() == 1);
}

TEST_CASE("F02937 live order rebuild drops stale generations not other owners",
          "[container-transfers-live][F02937]") {
  LiveFixture fixture;
  auto& owner = fixture.storage->container;
  const auto item = sample::Take(owner.items.Add(sample::Misc()));
  owner.RebuildOrders();
  sample::Accept(owner.items.Remove(item));
  const auto replacement = sample::Take(owner.items.Add(sample::Misc(7)));
  VS::Menu::container::containerData = &fixture.replacement->container;
  items::RebuildLiveContainerCategoryIndices(6, &owner);
  CHECK(owner.Order(Category::kMisc) == std::vector{replacement});
  CHECK(fixture.replacement->container.Order(Category::kMisc).empty());
}

TEST_CASE("F02938 live snapshots clear prior bag contents on repeated entry",
          "[container-transfers-live][F02938]") {
  LiveFixture fixture;
  const auto item = sample::Take(items::LiveInventory().Add(sample::Misc()));
  items::SnapshotLiveGadgetBag();
  const auto old =
      sample::Handle(fixture.storage->gadget_bag.items, Table::kMisc);
  sample::Accept(items::LiveInventory().Remove(item));
  items::SnapshotLiveGadgetBag();
  CHECK(fixture.storage->gadget_bag.items.State().misc.empty());
  CHECK(fixture.storage->gadget_bag.Order(Category::kMisc).empty());
  CHECK_FALSE(fixture.storage->gadget_bag.items.Check(old).has_value());
}

TEST_CASE("Live bag snapshot preserves complete inventory",
          "[container-transfers-live][F02938]") {
  LiveFixture fixture;
  auto state = sample::SparseWeapon(7, 15, 47);
  state.weapons.front().item.equipped = true;
  state.blades.front().item.recovery_delay = 32769;
  state.shields.push_back(
      {7, {.base = sample::Shield().base, .equipped = true}});
  state.armor.push_back({15, sample::Armor()});
  state.armor.front().item.worn_limb = 1;
  state.misc.push_back({63, sample::Misc(255)});
  state.order.misc = {63};
  items::ReplaceLiveInventory(sample::Model(items::kCarriedPolicy, state));
  auto& bag = fixture.storage->gadget_bag;
  const auto previous = sample::Take(bag.items.Add(sample::Grip()));
  bag.RebuildOrders();
  sample::Take(fixture.storage->container.items.Add(sample::Misc(20, 324)));
  const auto container_before = fixture.storage->container.items.State();
  items::SnapshotLiveGadgetBag();
  CHECK(bag.items.State() == state);
  CHECK(items::LiveInventory().State() == state);
  CHECK(fixture.storage->container.items.State() == container_before);
  CHECK_FALSE(bag.items.Check(previous).has_value());
}

TEST_CASE("F02939 live cancellation restores the original inventory owner",
          "[container-transfers-live][container-rollback][F02939]") {
  LiveFixture fixture;
  const auto original =
      sample::Take(items::LiveInventory().Add(sample::Misc(10)));
  const auto before = items::LiveInventory().State();
  items::SnapshotLiveGadgetBag();
  auto& bag = fixture.storage->gadget_bag;
  const auto staged = sample::Handle(bag.items, Table::kMisc);
  sample::Accept(bag.items.Update(staged, sample::Misc(7)));
  items::CommitLiveGadgetBag();
  CHECK(items::LiveInventory().Check(staged).has_value());
  CHECK_FALSE(items::LiveInventory().Check(original).has_value());
  items::RestoreLiveGadgetBag();
  CHECK(items::LiveInventory().Check(original).has_value());
  CHECK(items::LiveInventory().State() == before);
  CHECK_FALSE(items::LiveInventory().Check(staged).has_value());
  CHECK_FALSE(fixture.storage->saved_inventory);
  CHECK(VS::Menu::Framework::SessionShownItems().Get() == nullptr);
}

TEST_CASE(
    "F02939 repeated chest commit and cancellation use the current session",
    "[container-transfers-live][container-rollback][F02939]") {
  LiveFixture fixture;
  const auto original =
      sample::Take(items::LiveInventory().Add(sample::Misc()));
  for (int entry = 0; entry < 2; ++entry) {
    items::SnapshotLiveGadgetBag();
    const auto copy =
        sample::Handle(fixture.storage->gadget_bag.items, Table::kMisc);
    items::CommitLiveGadgetBag();
    CHECK(items::LiveInventory().Check(copy).has_value());
    items::RestoreLiveGadgetBag();
    CHECK(items::LiveInventory().Check(original).has_value());
  }
}

TEST_CASE("Container reset restores its owner after live inventory teardown",
          "[container-transfers-live][container-rollback]") {
  LiveFixture fixture;
  const auto original =
      sample::Take(items::LiveInventory().Add(sample::Misc()));
  items::SnapshotLiveGadgetBag();
  items::CommitLiveGadgetBag();
  items::LiveInventoryOwner().reset();
  items::RestoreLiveGadgetBag(false);
  CHECK(items::LiveInventory().Check(original).has_value());
  CHECK_FALSE(fixture.storage->saved_inventory);
  CHECK(VS::Menu::Framework::SessionShownItems().Get() == nullptr);
}

TEST_CASE("F02940 live parents resolve native assemblies beyond carried slots",
          "[container-transfers-live][F02940]") {
  LiveFixture fixture;
  auto& owner = fixture.storage->container.items;
  owner = sample::Model(items::kStoragePolicy, sample::SparseWeapon());
  const auto part = sample::Handle(owner, Table::kGrip, 63);
  CHECK(items::LiveContainerParentWeaponIndex(part, &owner) ==
        sample::Handle(owner, Table::kWeapon, 31));
  CHECK_FALSE(items::LiveContainerParentShieldIndex(part, &owner));
}

TEST_CASE("F02941 live shield parent handles never use a packed flag bit",
          "[container-transfers-live][F02941]") {
  LiveFixture fixture;
  auto& owner = fixture.storage->container.items;
  const auto shield =
      sample::Take(owner.Deliver(sample::Shield({sample::Gem()})));
  const auto gem = sample::Handle(owner, Table::kGem);
  CHECK(items::LiveContainerParentShieldIndex(gem, &owner) == shield);
  CHECK_FALSE(items::LiveContainerParentWeaponIndex(gem, &owner));
}
