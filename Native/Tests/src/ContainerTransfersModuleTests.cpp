#include <type_traits>

#include <catch2/catch_test_macros.hpp>

#include "Content/ModuleData.hpp"
#include "Items/ContainerIndexingLive.hpp"
#include "Items/ContainerTransfersLiveFixture.hpp"
#include "Menu/Framework/Program.hpp"

namespace {
namespace items = VS::Items;
using container_transfers_tests::LiveFixture;

template <typename Entry>
bool IsBound(unsigned address, Entry entry) {
  const auto* resolved = VS::Content::ResolveModuleAddress(
      VS::Content::ModuleSymbols(), "MENU/MENUD.PRG", address);
  return resolved == reinterpret_cast<const void*>(entry);
}
}  // namespace

TEST_CASE("F02934 binds actual MENUD zero-argument preview entry",
          "[container-transfers-module][F02934]") {
  static_assert(
      std::is_same_v<decltype(&items::PreviewLiveTransferredMisc), void (*)()>);
  CHECK(IsBound(0x801031A0, &items::PreviewLiveTransferredMisc));
}

TEST_CASE("F02935 binds actual MENUD zero-argument refresh entry",
          "[container-transfers-module][F02935]") {
  static_assert(std::is_same_v<decltype(&items::RefreshLiveMiscTransferCount),
                               void (*)()>);
  CHECK(IsBound(0x80103270, &items::RefreshLiveMiscTransferCount));
}

TEST_CASE("F02936 binds actual MENUD four-argument int record-copy entry",
          "[container-transfers-module][F02936]") {
  static_assert(
      std::is_same_v<decltype(&items::CopyLiveContainerItem),
                     items::InventoryModel::Result<items::ItemHandle> (*)(
                         items::InventoryModel&, items::ItemHandle,
                         const items::InventoryModel&)>);
  CHECK(IsBound(0x801032AC, &items::CopyLiveContainerItem));
}

TEST_CASE("F02937 binds actual MENUD void category rebuild entry",
          "[container-transfers-module][F02937]") {
  static_assert(
      std::is_same_v<decltype(&items::RebuildLiveContainerCategoryIndices),
                     void (*)(int, items::ContainerStorage*)>);
  CHECK(IsBound(0x801037D8, &items::RebuildLiveContainerCategoryIndices));
}

TEST_CASE("F02938 binds actual MENUD zero-argument snapshot entry",
          "[container-transfers-module][F02938]") {
  CHECK(IsBound(0x801039AC, &items::SnapshotLiveGadgetBag));
}

TEST_CASE("F02939 binds actual MENUD zero-argument commit entry",
          "[container-transfers-module][F02939]") {
  CHECK(IsBound(0x80103B20, &items::CommitLiveGadgetBag));
}

TEST_CASE("F02940 binds actual MENUD three-argument int weapon parent entry",
          "[container-transfers-module][F02940]") {
  static_assert(std::is_same_v<decltype(&items::LiveContainerParentWeaponIndex),
                               std::optional<items::ItemHandle> (*)(
                                   items::ItemHandle, items::InventoryModel*)>);
  CHECK(IsBound(0x80103C9C, &items::LiveContainerParentWeaponIndex));
}

TEST_CASE("F02941 binds actual MENUD three-argument int shield parent entry",
          "[container-transfers-module][F02941]") {
  static_assert(std::is_same_v<decltype(&items::LiveContainerParentShieldIndex),
                               std::optional<items::ItemHandle> (*)(
                                   items::ItemHandle, items::InventoryModel*)>);
  CHECK(IsBound(0x80103D14, &items::LiveContainerParentShieldIndex));
}

TEST_CASE(
    "Ordinary MENUD reload retains workspace BSS and current transfer owners",
    "[container-transfers-module][F02934][F02935][F02936][F02937][F02938]["
    "F02939][F02940][F02941]") {
  LiveFixture fixture;
  auto& owner = fixture.storage->container;
  const auto item = container_test_models::Take(
      owner.items.Add(container_test_models::Misc()));
  owner.RebuildOrders();
  const auto staged = container_test_models::Take(
      fixture.storage->staged_transfer.Add(container_test_models::Misc()));
  fixture.storage->items_to_transfer = {staged};
  VS::Menu::container::transferredMiscCount = 91;
  VS::Menu::Framework::EndProgramState(
      VS::Menu::Framework::MenuProgram::kMenuD);
  CHECK(VS::Menu::Framework::SessionContainer().storage ==
        fixture.storage.get());
  CHECK(VS::Menu::container::otherStorage == &fixture.storage->gadget_bag);
  CHECK(VS::Menu::container::containerData == &owner);
  CHECK(VS::Menu::container::transferredMiscCount == 91);
  CHECK(fixture.storage->items_to_transfer == std::vector{staged});
  CHECK(items::LiveContainerCategoryIndices(6, &owner) == std::vector{item});
  CHECK(items::CountLiveContainerItems(6, &owner.items) == 1);
}
