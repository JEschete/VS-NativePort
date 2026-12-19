#include <string_view>
#include <type_traits>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/ModuleData.hpp"
#include "Items/ContainerIndexingLiveFixture.hpp"
#include "Menu/Framework/Program.hpp"

namespace {
namespace items = VS::Items;
using container_indexing_tests::LiveFixture;

template <typename Entry>
bool IsBound(unsigned address, Entry entry) {
  const auto* resolved = VS::Content::ResolveModuleAddress(
      VS::Content::ModuleSymbols(), "MENU/MENUD.PRG", address);
  return resolved == reinterpret_cast<const void*>(entry);
}
}  // namespace

TEST_CASE("F02927 binds its actual MENUD pointer two-argument entry",
          "[container-indexing-module][F02927]") {
  static_assert(
      std::is_same_v<
          decltype(&items::LiveContainerCategoryIndices),
          std::vector<items::ItemHandle>& (*)(int, items::ContainerStorage*)>);
  CHECK(IsBound(0x80102C94, &items::LiveContainerCategoryIndices));
}

TEST_CASE("F02928 binds its actual MENUD int three-argument entry",
          "[container-indexing-module][F02928]") {
  static_assert(
      std::is_same_v<decltype(&items::FindLiveContainerItemRow),
                     int (*)(items::ItemHandle, items::ContainerStorage*)>);
  CHECK(IsBound(0x80102CD0, &items::FindLiveContainerItemRow));
}

TEST_CASE("F02929 binds its actual MENUD void three-argument entry",
          "[container-indexing-module][F02929]") {
  static_assert(
      std::is_same_v<decltype(&items::AppendLiveContainerItemIndex),
                     void (*)(items::ItemHandle, items::ContainerStorage*)>);
  CHECK(IsBound(0x80102D28, &items::AppendLiveContainerItemIndex));
}

TEST_CASE("F02930 binds its actual MENUD void record-clear entry",
          "[container-indexing-module][F02930]") {
  static_assert(
      std::is_same_v<decltype(&items::ClearLiveContainerItem),
                     void (*)(items::ItemHandle, items::InventoryModel*)>);
  CHECK(IsBound(0x80102D80, &items::ClearLiveContainerItem));
}

TEST_CASE("F02931 binds its actual MENUD occupancy entry",
          "[container-indexing-module][F02931]") {
  static_assert(std::is_same_v<decltype(&items::LiveContainerItemId),
                               std::optional<items::ItemHandle> (*)(
                                   int, std::size_t, items::InventoryModel*)>);
  CHECK(IsBound(0x80102F88, &items::LiveContainerItemId));
}

TEST_CASE("F02932 binds its actual MENUD int two-argument count entry",
          "[container-indexing-module][F02932]") {
  static_assert(std::is_same_v<decltype(&items::CountLiveContainerItems),
                               int (*)(int, items::InventoryModel*)>);
  CHECK(IsBound(0x80103070, &items::CountLiveContainerItems));
}

TEST_CASE("F02933 binds its actual MENUD int two-argument empty-slot entry",
          "[container-indexing-module][F02933]") {
  static_assert(std::is_same_v<decltype(&items::FindLiveEmptyContainerSlot),
                               int (*)(int, items::InventoryModel*)>);
  CHECK(IsBound(0x80103110, &items::FindLiveEmptyContainerSlot));
}

TEST_CASE(
    "Container policies preserve ordinary MENUD table reload and retained BSS",
    "[container-indexing-module][F02927][F02930][F02932][F02933]") {
  LiveFixture fixture;
  VS::Menu::container::transferredMiscCount = 91;
  VS::Menu::container::containerData = &fixture.owner;
  const auto item = container_test_models::Take(
      fixture.owner.items.Add(container_test_models::Misc()));
  fixture.owner.RebuildOrders();
  CHECK(items::CountLiveContainerItems(6, &fixture.owner.items) == 1);
  VS::Menu::Framework::EndProgramState(
      VS::Menu::Framework::MenuProgram::kMenuD);
  CHECK(items::CountLiveContainerItems(6, &fixture.owner.items) == 1);
  CHECK(items::FindLiveEmptyContainerSlot(6, &fixture.owner.items) == 1);
  CHECK(VS::Menu::container::transferredMiscCount == 91);
  CHECK(VS::Menu::container::containerData == &fixture.owner);
  CHECK(fixture.owner.Order(items::ItemCategory::kMisc) == std::vector{item});
  CHECK(&items::LiveContainerCategoryIndices(6, &fixture.owner) ==
        &fixture.owner.Order(items::ItemCategory::kMisc));
}
