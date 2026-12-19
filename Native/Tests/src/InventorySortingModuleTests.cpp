#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/ModuleData.hpp"
#include "Menu/Inventory/InventorySortingLive.hpp"
#include "Menu/InventorySortingLiveFixture.hpp"

namespace {
namespace sorting = VS::Menu::Inventory;
using SortEntry = void (*)(int);
constexpr std::array<SortEntry, 3> kSortEntries = {
    sorting::SortLiveWeapons,
    sorting::SortLiveShields,
    sorting::SortLiveMisc,
};
constexpr std::array<unsigned, 3> kSortAddresses = {
    0x80103CC8,
    0x80103F00,
    0x8010408C,
};
constexpr unsigned kProjection = 0x801042C4;
constexpr unsigned kEquipment = 0x8010439C;
constexpr unsigned kMenubOffset = 0xD8;

template <typename Function>
Function Entry(std::string_view module, unsigned address, Function expected) {
  const auto entry = VS::Content::ResolveModuleAddress(
      VS::Content::ModuleSymbols(), module, address);
  if (entry != reinterpret_cast<void*>(expected)) {
    FAIL("inventory module entry has the wrong native signature");
  }
  return reinterpret_cast<Function>(entry);
}
}  // namespace

TEST_CASE("Inventory registry retains all five actual MENU3 signatures",
          "[inventory-sorting-module]") {
  static_assert(std::is_same_v<decltype(&sorting::CopyLiveEquipmentStats),
                               void (*)(VS::Items::EquipmentPart*, int, int)>);
  static_assert(std::is_same_v<decltype(&sorting::SortLiveEquipment),
                               void (*)(int, int)>);
  const auto symbols = VS::Content::ModuleSymbols();
  for (std::size_t row = 0; row < kSortEntries.size(); ++row) {
    CHECK(VS::Content::ResolveModuleAddress(symbols, "MENU/MENU3.PRG",
                                            kSortAddresses[row]) ==
          reinterpret_cast<const void*>(kSortEntries[row]));
    CHECK(VS::Content::ResolveModuleAddress(
              symbols, "MENU/MENUB.PRG", kSortAddresses[row] + kMenubOffset) ==
          reinterpret_cast<const void*>(kSortEntries[row]));
  }
  CHECK(VS::Content::ResolveModuleAddress(symbols, "MENU/MENU3.PRG",
                                          kProjection) ==
        reinterpret_cast<const void*>(&sorting::CopyLiveEquipmentStats));
  CHECK(VS::Content::ResolveModuleAddress(symbols, "MENU/MENU3.PRG",
                                          kEquipment) ==
        reinterpret_cast<const void*>(&sorting::SortLiveEquipment));
  CHECK(VS::Content::ResolveModuleAddress(symbols, "MENU/MENUB.PRG",
                                          kProjection + kMenubOffset) ==
        reinterpret_cast<const void*>(&sorting::CopyLiveEquipmentStats));
  CHECK(VS::Content::ResolveModuleAddress(symbols, "MENU/MENUB.PRG",
                                          kEquipment + kMenubOffset) ==
        reinterpret_cast<const void*>(&sorting::SortLiveEquipment));
}

TEST_CASE(
    "Inventory module entries sort and project native wide-slot instances",
    "[inventory-sorting-module][F02589][F02590]") {
  namespace items = VS::Items;
  namespace support = VS::test_support;
  std::string_view module = "MENU/MENU3.PRG";
  unsigned offset = 0;
  SECTION("MENU3") {}
  SECTION("MENUB") {
    module = "MENU/MENUB.PRG";
    offset = kMenubOffset;
  }
  auto policy = items::kCarriedPolicy;
  policy.capacities[static_cast<std::size_t>(items::InventoryTable::kGem)] =
      300;
  auto low = support::InventoryGem();
  low.attributes.strength = -128;
  auto high = support::InventoryGem();
  high.attributes.strength = 1024;
  items::InventoryState source;
  source.gems = {{0, low}, {299, high}};
  source.order.gems = {0, 299};
  sorting::sorting_test::LiveFixture state(
      support::InventoryValue(items::InventoryModel::FromState(
          support::InventoryCatalog(), policy, std::move(source))));
  auto& inventory = items::LiveInventory();
  const auto sort =
      Entry(module, kEquipment + offset, &sorting::SortLiveEquipment);
  const auto project =
      Entry(module, kProjection + offset, &sorting::CopyLiveEquipmentStats);
  constexpr auto kGem = static_cast<int>(items::ItemCategory::kGem);
  sort(kGem, 8);
  CHECK(inventory.State().order.gems == std::vector<std::uint16_t>{299, 0});
  items::EquipmentPart part{};
  part.gem_slots = 91;
  project(&part, kGem, 299);
  CHECK(part.strength == 1024);
  CHECK(part.gem_slots == 91);
  CHECK(part.inventory_item ==
        support::InventoryHandle(inventory, items::InventoryTable::kGem, 299));
}
