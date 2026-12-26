#include <array>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Items/ContainerTransfersWorld.hpp"

namespace {
namespace items = VS::Items;
namespace sample = container_test_models;
using Table = items::InventoryTable;
using Category = items::ItemCategory;
}  // namespace

TEST_CASE("Container transfer checks leave both native owners unchanged",
          "[container-transfers][F02936]") {
  auto source = sample::Model();
  auto target = sample::Model();
  const auto item =
      sample::Take(source.Deliver(sample::Weapon({sample::Gem()})));
  const auto before = source.State();
  CHECK(items::CanTransferContainerItem(target, item, source).has_value());
  CHECK(source.State() == before);
  CHECK(target.State().weapons.empty());
  CHECK(source.Check(item).has_value());
}

TEST_CASE("Native container copy preserves full snapshots",
          "[container-transfers][F02936]") {
  for (const bool fits : {true, false}) {
    auto source_state = sample::SparseWeapon();
    source_state.misc.push_back({255, sample::Misc(8)});
    auto source = sample::Model(items::kStoragePolicy, source_state);
    const auto selected = sample::Handle(source, Table::kMisc, 255);
    auto policy = items::kCarriedPolicy;
    policy.capacities[static_cast<std::size_t>(Table::kMisc)] = 1;
    auto target = sample::Model(policy, sample::SparseWeapon(7, 15, 47));
    sample::Take(target.Deliver(sample::Shield()));
    sample::Take(target.Add(sample::Armor()));
    const auto held = sample::Take(target.Add(sample::Misc(fits ? 90 : 95)));
    sample::Accept(target.SetOrder(Table::kMisc, std::array{held}));
    const auto target_before = target.State();
    CHECK(
        items::CanTransferContainerItem(target, selected, source).has_value() ==
        fits);
    CHECK(source.State() == source_state);
    CHECK(target.State() == target_before);
    auto expected = target_before;
    if (fits) expected.misc.front().item.count = 98;
    CHECK(items::CopyContainerItem(target, selected, source).has_value() ==
          fits);
    CHECK(source.State() == source_state);
    CHECK(target.State() == expected);
  }
}

TEST_CASE("Container weapon copy preserves values and rebuilds all relations",
          "[container-transfers][F02936]") {
  auto source = sample::Model(items::kStoragePolicy, sample::SparseWeapon());
  auto target = sample::Model();
  const auto item = sample::Handle(source, Table::kWeapon, 31);
  const auto copied =
      sample::Take(items::CopyContainerItem(target, item, source));
  const auto* weapon = target.Weapon(copied);
  REQUIRE(weapon != nullptr);
  if (weapon == nullptr) return;
  const auto blade = sample::Handle(target, Table::kBlade, weapon->blade);
  const auto gem = sample::Handle(target, Table::kGem);
  CHECK(sample::Take(target.Parent(blade)) == std::optional{copied});
  CHECK(sample::Take(target.Parent(gem)) == std::optional{copied});
  CHECK(*target.Blade(blade) == sample::Blade());
  CHECK_FALSE(target.Check(item).has_value());
  CHECK(source.Check(item).has_value());
}

TEST_CASE("Container shield copy preserves sparse sockets without parent bits",
          "[container-transfers][F02936][F02941]") {
  auto source = sample::Storage();
  auto target = sample::Storage();
  const auto shield = sample::Take(source.items.Deliver(sample::Shield()));
  const auto gem = sample::Take(source.items.Add(sample::Gem()));
  sample::Accept(source.items.SetGems(shield, {std::nullopt, gem}));
  const auto copied = sample::Take(
      items::CopyContainerItem(target.items, shield, source.items));
  const auto* record = target.items.Shield(copied);
  REQUIRE(record != nullptr);
  if (record == nullptr) return;
  CHECK_FALSE(record->gems[0]);
  REQUIRE(record->gems[1]);
  if (!record->gems[1]) return;
  const auto copied_gem =
      sample::Handle(target.items, Table::kGem, *record->gems[1]);
  CHECK(items::ContainerParentShieldIndex(copied_gem, target) == copied);
  CHECK_FALSE(items::ContainerParentWeaponIndex(copied_gem, target));
}

TEST_CASE("Container copy keeps signed native attributes beyond byte storage",
          "[container-transfers][F02936]") {
  auto source = sample::Model();
  auto target = sample::Model();
  auto blade = sample::Blade();
  blade.attributes = {.strength = 300, .intelligence = -270, .agility = 500};
  const auto item = sample::Take(source.Add(blade));
  const auto copied =
      sample::Take(items::CopyContainerItem(target, item, source));
  CHECK(target.Blade(copied)->attributes == blade.attributes);
  CHECK(source.Check(item).has_value());
}

TEST_CASE("Container misc copies merge stacks before allocating another slot",
          "[container-transfers][F02936]") {
  auto source = sample::Model();
  auto target = sample::Model(items::kCarriedPolicy);
  const auto first = sample::Take(target.Add(sample::Misc(95)));
  const auto item = sample::Take(source.Add(sample::Misc(9)));
  const auto copied =
      sample::Take(items::CopyContainerItem(target, item, source));
  CHECK(target.Misc(first)->count == 100);
  CHECK(target.Misc(copied)->count == 4);
  CHECK(target.State().misc.size() == 2);
  CHECK(source.Misc(item)->count == 9);
}

TEST_CASE(
    "A full container accepts only a misc transfer that completely merges",
    "[container-transfers][F02936]") {
  auto policy = items::kStoragePolicy;
  policy.capacities[static_cast<std::size_t>(Table::kMisc)] = 1;
  auto target = sample::Model(policy);
  auto source = sample::Model();
  const auto held = sample::Take(target.Add(sample::Misc(95)));
  const auto fits = sample::Take(source.Add(sample::Misc(5)));
  const auto overflow = sample::Take(source.Add(sample::Misc(1)));
  CHECK(items::TransferContainerItem(target, fits, source).has_value());
  const auto before = source.State();
  CHECK_FALSE(
      items::TransferContainerItem(target, overflow, source).has_value());
  CHECK(target.Misc(held)->count == 100);
  CHECK(source.State() == before);
  CHECK(source.Check(overflow).has_value());
}

TEST_CASE(
    "Container transfer refuses every full assembly dependency atomically",
    "[container-transfers][F02936]") {
  for (const auto table :
       {Table::kWeapon, Table::kBlade, Table::kGrip, Table::kGem}) {
    auto policy = items::kStoragePolicy;
    policy.capacities[static_cast<std::size_t>(table)] = 0;
    auto target = sample::Model(policy);
    auto source = sample::Model();
    const auto item =
        sample::Take(source.Deliver(sample::Weapon({sample::Gem()})));
    const auto before = source.State();
    CHECK_FALSE(items::TransferContainerItem(target, item, source).has_value());
    CHECK(source.State() == before);
    CHECK(source.Check(item).has_value());
    CHECK(target.State() == items::InventoryState{});
  }
}

TEST_CASE("Invalid stale foreign and attached transfer handles cannot mutate",
          "[container-transfers][F02936][F02940]") {
  auto source = sample::Model();
  auto target = sample::Model();
  const auto weapon = sample::Take(source.Deliver(sample::Weapon()));
  const auto part = sample::Handle(source, Table::kBlade);
  const auto stale = sample::Take(source.Add(sample::Gem()));
  sample::Accept(source.Remove(stale));
  const auto foreign = sample::Take(target.Add(sample::Gem()));
  const auto before_source = source.State();
  const auto before_target = target.State();
  for (const auto invalid : {items::ItemHandle{}, stale, foreign, part}) {
    CHECK_FALSE(
        items::TransferContainerItem(target, invalid, source).has_value());
  }
  CHECK(source.State() == before_source);
  CHECK(target.State() == before_target);
  CHECK(source.Check(weapon).has_value());
}

TEST_CASE("Equipped gadget bag equipment cannot be staged for chest transfer",
          "[container-transfers][F02936]") {
  auto source = sample::Model(items::kCarriedPolicy);
  auto target = sample::Model();
  const auto weapon = sample::Take(source.Deliver(sample::Weapon()));
  sample::Accept(source.SetEquipped(weapon, true));
  const auto before = source.State();
  CHECK_FALSE(items::TransferContainerItem(target, weapon, source).has_value());
  CHECK(source.State() == before);
  CHECK(target.State().weapons.empty());
}

TEST_CASE("Misc preview handles the last default storage slot without packing",
          "[container-transfers][F02934][F02935]") {
  auto preview = sample::Storage();
  auto receiving = sample::Storage(items::kCarriedPolicy);
  items::InventoryState state;
  state.misc.push_back({255, sample::Misc(9)});
  auto staged = sample::Storage(items::kStoragePolicy, state);
  const auto existing = sample::Take(receiving.items.Add(sample::Misc(95)));
  sample::Accept(receiving.items.SetOrder(Table::kMisc, std::array{existing}));
  const std::array pending{sample::Handle(staged.items, Table::kMisc, 255)};
  CHECK(items::RefreshMiscTransferCount(preview, receiving, staged, pending) ==
        2);
  CHECK(preview.items.State().misc[0].item.count == 100);
  CHECK(preview.items.State().misc[1].item.count == 4);
  CHECK(preview.items.State().order.misc.empty());
  CHECK(staged.items.State() == state);
  CHECK(receiving.items.State().misc[0].item.count == 95);
}

TEST_CASE(
    "Carried misc previews replace stale ordering for either source policy",
    "[container-transfers][F02934]") {
  for (const bool carried : {false, true}) {
    auto receiving = sample::Storage(carried ? items::kCarriedPolicy
                                             : items::kStoragePolicy);
    const auto first = sample::Take(receiving.items.Add(sample::Misc(5)));
    const auto second = sample::Take(receiving.items.Add(sample::Misc(6, 324)));
    if (carried) {
      sample::Accept(
          receiving.items.SetOrder(Table::kMisc, std::array{second, first}));
    }
    items::InventoryState initial;
    initial.misc.push_back({3, sample::Misc(1)});
    initial.order.misc = {3};
    auto preview = sample::Storage(items::kCarriedPolicy, initial);
    sample::Take(preview.items.Add(sample::Gem()));
    auto expected = preview.items.State();
    const auto receiving_before = receiving.items.State();
    expected.misc = receiving_before.misc;
    expected.order.misc = receiving_before.order.misc;
    auto staged = sample::Storage();
    items::PreviewTransferredMisc(preview, receiving, staged, {});
    CHECK(preview.items.State() == expected);
    CHECK(receiving.items.State() == receiving_before);
  }
}

TEST_CASE("Native misc preview preserves non-misc snapshot contents",
          "[container-transfers][F02934]") {
  auto preview = sample::Storage(items::kStoragePolicy, sample::SparseWeapon());
  sample::Take(preview.items.Add(sample::Armor()));
  auto receiving = sample::Storage();
  sample::Take(receiving.items.Add(sample::Misc(95)));
  auto staged = sample::Storage();
  const auto misc = sample::Take(staged.items.Add(sample::Misc(8)));
  const auto blade = sample::Take(staged.items.Add(sample::Blade(2)));
  const auto receiving_before = receiving.items.State();
  const auto staged_before = staged.items.State();
  auto expected = preview.items.State();
  expected.misc = {{0, sample::Misc(100)}, {1, sample::Misc(3)}};
  items::PreviewTransferredMisc(preview, receiving, staged,
                                std::array{blade, misc});
  CHECK(preview.items.State() == expected);
  CHECK(receiving.items.State() == receiving_before);
  CHECK(staged.items.State() == staged_before);
}

TEST_CASE("Failed container previews retain their owned state and handles",
          "[container-transfers][container-rollback][F02934]") {
  auto preview = sample::Storage();
  auto receiving = sample::Storage();
  auto staged = sample::Storage();
  const auto held = sample::Take(preview.items.Add(sample::Gem()));
  const auto item = sample::Take(staged.items.Add(sample::Misc()));
  const auto before = preview.items.State();
  CHECK_THROWS(items::PreviewTransferredMisc(preview, receiving, staged,
                                             std::array{item, item}));
  CHECK(preview.items.State() == before);
  sample::Accept(staged.items.Remove(item));
  CHECK_THROWS(items::PreviewTransferredMisc(preview, receiving, staged,
                                             std::array{item}));
  CHECK(preview.items.State() == before);
  CHECK(preview.items.Check(held).has_value());
}

TEST_CASE("Misc previews validate the destination policy before replacement",
          "[container-transfers][container-rollback][F02934]") {
  auto policy = items::kStoragePolicy;
  policy.capacities[static_cast<std::size_t>(items::InventoryTable::kMisc)] = 1;
  auto preview = sample::Storage(policy, sample::SparseWeapon());
  const auto held =
      sample::Handle(preview.items, items::InventoryTable::kWeapon, 31);
  auto receiving = sample::Storage();
  sample::Take(receiving.items.Add(sample::Misc(5)));
  sample::Take(receiving.items.Add(sample::Misc(6, 324)));
  auto staged = sample::Storage();
  const auto before = preview.items.State();
  const auto receiving_before = receiving.items.State();
  CHECK_THROWS(items::PreviewTransferredMisc(preview, receiving, staged, {}));
  CHECK(preview.items.State() == before);
  CHECK(preview.items.Policy() == policy);
  CHECK(preview.items.Check(held));
  CHECK(receiving.items.State() == receiving_before);
}

TEST_CASE("Misc previews keep the destination catalog on incompatible input",
          "[container-transfers][container-rollback][F02934]") {
  auto catalog = std::make_shared<const VS::Content::ItemCatalog>(
      sample::Take(VS::Content::ItemCatalog::Create(
          {{.id = "consumable.foreign",
            .legacy_id = 323,
            .kind = VS::Content::ItemKind::kConsumable}})));
  items::ContainerStorage receiving(sample::Take(
      items::InventoryModel::Create(catalog, items::kStoragePolicy)));
  sample::Take(receiving.items.Add(
      items::MiscItem{.definition = "consumable.foreign", .count = 5}));
  auto preview = sample::Storage();
  auto staged = sample::Storage();
  const auto held = sample::Take(preview.items.Add(sample::Gem()));
  const auto before = preview.items.State();
  CHECK_THROWS(items::PreviewTransferredMisc(preview, receiving, staged, {}));
  CHECK(preview.items.State() == before);
  CHECK(preview.items.SharedCatalog() == sample::Catalog());
  CHECK(preview.items.Check(held));
}

TEST_CASE("Batch chest commit preflights every transfer before mutating owners",
          "[container-transfers][container-rollback]") {
  auto policy = items::kStoragePolicy;
  policy.capacities[static_cast<std::size_t>(Table::kMisc)] = 1;
  auto target = sample::Model(policy);
  auto source = sample::Model();
  const auto held = sample::Take(target.Add(sample::Misc(75)));
  const auto first = sample::Take(source.Add(sample::Misc(20)));
  const auto second = sample::Take(source.Add(sample::Misc(20)));
  const auto before = source.State();
  CHECK_FALSE(
      items::CommitContainerTransfers(target, source, std::array{first, second})
          .has_value());
  CHECK(target.Misc(held)->count == 75);
  CHECK(source.State() == before);
  CHECK(source.Check(first).has_value());
  CHECK(source.Check(second).has_value());
}

TEST_CASE("Batch chest commit moves assemblies once and retires staged handles",
          "[container-transfers][container-rollback]") {
  auto source = sample::Model();
  auto target = sample::Model(items::kCarriedPolicy);
  const auto held = sample::Take(target.Add(sample::Misc()));
  const auto weapon =
      sample::Take(source.Deliver(sample::Weapon({sample::Gem()})));
  std::vector<items::ItemHandle> pending;
  items::RebuildPendingContainerItems(source, pending);
  CHECK(pending.size() == 4);
  CHECK(items::CommitContainerTransfers(target, source, pending).has_value());
  CHECK(source.State().weapons.empty());
  CHECK(source.State().gems.empty());
  CHECK_FALSE(source.Check(weapon).has_value());
  CHECK(target.Check(held).has_value());
  CHECK(target.State().weapons.size() == 1);
}

TEST_CASE("Batch chest commit rejects stale foreign duplicate and orphan rows",
          "[container-transfers][container-rollback]") {
  auto source = sample::Model();
  auto target = sample::Model();
  const auto weapon =
      sample::Take(source.Deliver(sample::Weapon({sample::Gem()})));
  const auto part = sample::Handle(source, Table::kBlade);
  const auto before = source.State();
  CHECK_FALSE(items::CommitContainerTransfers(target, source,
                                              std::array{weapon, weapon})
                  .has_value());
  CHECK_FALSE(items::CommitContainerTransfers(target, source, std::array{part})
                  .has_value());
  auto copy = source;
  CHECK_FALSE(items::CommitContainerTransfers(target, copy, std::array{weapon})
                  .has_value());
  CHECK(source.State() == before);
  CHECK(target.State().weapons.empty());
}

TEST_CASE("Native assembly transfers preserve references beyond byte slots",
          "[container-transfers][F02936][F02940]") {
  auto policy = items::kStoragePolicy;
  policy.capacities.fill(601);
  auto source = sample::Model(policy, sample::SparseWeapon(500, 550, 600));
  auto target = sample::Model(items::kCarriedPolicy);
  const auto weapon = sample::Handle(source, Table::kWeapon, 500);
  const auto moved =
      sample::Take(items::TransferContainerItem(target, weapon, source));
  const auto blade = sample::Handle(target, Table::kBlade);
  const auto gem = sample::Handle(target, Table::kGem);
  CHECK(sample::Take(target.Parent(blade)) == std::optional{moved});
  CHECK(sample::Take(target.Parent(gem)) == std::optional{moved});
  CHECK_FALSE(source.Check(weapon).has_value());
  CHECK(source.State().gems.empty());
}

TEST_CASE(
    "Gadget bag snapshots keep carried policy and independent row handles",
    "[container-transfers][F02938]") {
  container_transfers_tests::BagWorld world;
  const auto first = sample::Take(world.inventory.Add(sample::Misc(10)));
  const auto second = sample::Take(world.inventory.Add(sample::Misc(20, 324)));
  sample::Accept(
      world.inventory.SetOrder(Table::kMisc, std::array{second, first}));
  items::SnapshotGadgetBag(world);
  const auto copied_second =
      sample::Handle(world.storage.items, Table::kMisc, second.slot);
  CHECK(world.storage.items.Policy() == items::kCarriedPolicy);
  CHECK(world.storage.Order(Category::kMisc).front() == copied_second);
  CHECK_FALSE(world.storage.items.Check(second).has_value());
  CHECK(world.inventory.Check(second).has_value());
}

TEST_CASE("Gadget bag commit preserves the staged owner and native row order",
          "[container-transfers][F02939]") {
  container_transfers_tests::BagWorld world;
  const auto first = sample::Take(world.storage.items.Add(sample::Misc(10)));
  const auto second =
      sample::Take(world.storage.items.Add(sample::Misc(20, 324)));
  world.storage.SetOrder(Category::kMisc, std::array{second, first});
  items::CommitGadgetBag(world);
  CHECK(world.replacements == 1);
  CHECK(world.inventory.Check(first).has_value());
  CHECK(world.inventory.Check(second).has_value());
  CHECK(world.inventory.State().order.misc ==
        std::vector<std::uint16_t>{second.slot, first.slot});
}

TEST_CASE("Native-only loot survives storage withdrawal and bag commit",
          "[container-transfers][native-item-identity]") {
  using Kind = VS::Content::ItemKind;
  const auto catalog = std::make_shared<const VS::Content::ItemCatalog>(
      sample::Take(VS::Content::ItemCatalog::Create({
          {.id = "blade.practice", .kind = Kind::kBlade},
          {.id = "consumable.tonic", .kind = Kind::kConsumable},
      })));
  container_transfers_tests::BagWorld world;
  world.inventory = sample::Take(
      items::InventoryModel::Create(catalog, items::kCarriedPolicy));
  items::SnapshotGadgetBag(world);
  auto storage = sample::Take(
      items::InventoryModel::Create(catalog, items::kStoragePolicy));
  auto blade = sample::Blade();
  blade.definition = "blade.practice";
  const items::MiscItem tonic{"consumable.tonic", 4};
  const auto part = sample::Take(storage.Add(blade));
  const auto stack = sample::Take(storage.Add(tonic));
  CHECK_FALSE(storage.ToContainerRecords());
  const auto moved = sample::Take(
      items::TransferContainerItem(world.storage.items, part, storage));
  const auto withdrawn = sample::Take(
      items::TransferContainerItem(world.storage.items, stack, storage));
  items::CommitGadgetBag(world);
  REQUIRE(world.inventory.Blade(moved) != nullptr);
  REQUIRE(world.inventory.Misc(withdrawn) != nullptr);
  CHECK(*world.inventory.Blade(moved) == blade);
  CHECK(*world.inventory.Misc(withdrawn) == tonic);
  CHECK(storage.State().blades.empty());
  CHECK(storage.State().misc.empty());
  CHECK_FALSE(world.inventory.ToInventoryRecords());
}

TEST_CASE("Container parent lookup returns native owner handles for parts",
          "[container-transfers][F02940][F02941]") {
  auto storage = sample::Storage();
  const auto weapon =
      sample::Take(storage.items.Deliver(sample::Weapon({sample::Gem()})));
  const auto gem = sample::Handle(storage.items, Table::kGem);
  const auto loose = sample::Take(storage.items.Add(sample::Gem(262)));
  CHECK(items::ContainerParentWeaponIndex(gem, storage) == weapon);
  CHECK_FALSE(items::ContainerParentShieldIndex(gem, storage));
  CHECK_FALSE(items::ContainerParentWeaponIndex(loose, storage));
  auto copy = storage;
  CHECK_THROWS(items::ContainerParentWeaponIndex(gem, copy));
}
