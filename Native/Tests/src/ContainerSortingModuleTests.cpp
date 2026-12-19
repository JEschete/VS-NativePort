#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

#include <catch2/catch_test_macros.hpp>

#include "Content/ModuleData.hpp"
#include "Items/ContainerIndexingLiveFixture.hpp"
#include "Menu/Container/ContainerSortingLive.hpp"
#include "Menu/Framework/Program.hpp"

namespace {
namespace sorting = VS::Menu::container;
using container_indexing_tests::LiveFixture;
using SortEntry = void (*)(int);
constexpr std::array<SortEntry, 3> kSortEntries = {
    sorting::SortLiveWeapons,
    sorting::SortLiveShields,
    sorting::SortLiveMisc,
};
constexpr std::array<unsigned, 3> kSortAddresses = {
    0x801051F8,
    0x80105454,
    0x801055F0,
};
constexpr unsigned kProjectionAddress = 0x80105844;
constexpr unsigned kEquipmentAddress = 0x8010592C;
constexpr int kGem = static_cast<int>(VS::Items::ItemCategory::kGem);
constexpr int kStrength = 8;
constexpr std::int8_t kPositive = 127;
constexpr std::int8_t kNegative = -128;
}  // namespace

TEST_CASE("Container sorting registry uses all five actual MENUD signatures",
          "[container-sorting-module]") {
  static_assert(std::is_same_v<decltype(&sorting::CopyLiveEquipmentStats),
                               void (*)(VS::Items::EquipmentPart*,
                                        VS::Items::ItemHandle)>);
  static_assert(std::is_same_v<decltype(&sorting::SortLiveEquipment),
                               void (*)(int, int)>);
  const auto symbols = VS::Content::ModuleSymbols();
  for (std::size_t row = 0; row < kSortEntries.size(); ++row) {
    CHECK(VS::Content::ResolveModuleAddress(symbols, "MENU/MENUD.PRG",
                                            kSortAddresses[row]) ==
          reinterpret_cast<const void*>(kSortEntries[row]));
  }
  CHECK(VS::Content::ResolveModuleAddress(symbols, "MENU/MENUD.PRG",
                                          kProjectionAddress) ==
        reinterpret_cast<const void*>(&sorting::CopyLiveEquipmentStats));
  CHECK(VS::Content::ResolveModuleAddress(symbols, "MENU/MENUD.PRG",
                                          kEquipmentAddress) ==
        reinterpret_cast<const void*>(&sorting::SortLiveEquipment));
}

TEST_CASE(
    "Ordinary MENUD reload retains sorted tokens and current record owner",
    "[container-sorting-module][container-sorting-reload][F02968]") {
  LiveFixture fixture;
  VS::Menu::container::containerData = &fixture.replacement;
  auto& owner = fixture.replacement;
  constexpr auto kLast = VS::Items::kContainerCapacities[kGem];
  auto low = container_test_models::Gem();
  low.attributes.strength = static_cast<std::int16_t>(kNegative);
  auto high = container_test_models::Gem(262);
  high.attributes.strength = static_cast<std::int16_t>(kPositive);
  const auto first = container_test_models::Take(owner.items.Add(low));
  const auto second = container_test_models::Take(owner.items.Add(high));
  sorting::SortLiveEquipment(kGem, kStrength);
  VS::Menu::Framework::EndProgramState(
      VS::Menu::Framework::MenuProgram::kMenuD);
  CHECK(VS::Menu::container::containerData == &owner);
  CHECK(owner.Order(VS::Items::ItemCategory::kGem) ==
        std::vector{second, first});
  CHECK(owner.items.State().order.gems.empty());
  CHECK(VS::Menu::container::ContainerItemCapacities()[kGem] == kLast);
  low.attributes.strength = static_cast<std::int16_t>(kPositive);
  high.attributes.strength = static_cast<std::int16_t>(kNegative);
  container_test_models::Accept(owner.items.Update(first, low));
  container_test_models::Accept(owner.items.Update(second, high));
  sorting::SortLiveEquipment(kGem, kStrength);
  CHECK(owner.Order(VS::Items::ItemCategory::kGem) ==
        std::vector{first, second});
}
