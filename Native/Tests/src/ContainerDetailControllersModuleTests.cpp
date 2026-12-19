#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

#include <catch2/catch_test_macros.hpp>

#include "Content/ModuleData.hpp"
#include "Menu/ContainerDetailControllersLiveFixture.hpp"
#include "Menu/Framework/Program.hpp"

namespace {
namespace detail = container_detail_controllers_tests::detail;
namespace fw = container_detail_controllers_tests::fw;
namespace model = container_test_models;
namespace items = VS::Items;
using Table = items::InventoryTable;
using container_detail_controllers_tests::kChangedStrength;
using container_detail_controllers_tests::kContainerGem;
using container_detail_controllers_tests::kContainerPart;
using container_detail_controllers_tests::kContainerRow;
using container_detail_controllers_tests::kWeaponStrength;
using LiveFixture = container_detail_controllers_tests::ContainerLiveFixture;
using Entry = int (*)(int);
constexpr std::array<Entry, 6> kEntries{
    detail::UpdateLiveWeaponDetails, detail::UpdateLiveBladeDetails,
    detail::UpdateLiveGripDetails,   detail::UpdateLiveShieldDetails,
    detail::UpdateLiveArmorDetails,  detail::UpdateLiveGemDetails,
};
constexpr std::array<unsigned, 6> kAddresses{
    0x801042D0, 0x80104534, 0x80104728, 0x8010496C, 0x80104BDC, 0x80104E14,
};

template <typename Function>
bool Bound(unsigned address, Function function) {
  return VS::Content::ResolveModuleAddress(VS::Content::ModuleSymbols(),
                                           "MENU/MENUD.PRG", address) ==
         reinterpret_cast<const void*>(function);
}
}  // namespace

TEST_CASE("F02944 registry uses the actual two-word MENUD icon signature",
          "[container-detail-controllers-module][F02944]") {
  static_assert(std::is_same_v<decltype(&detail::DrawLiveCategoryIcons),
                               void (*)(int, int)>);
  CHECK(Bound(0x80103E24, &detail::DrawLiveCategoryIcons));
}

TEST_CASE("Container controller registry covers six actual MENUD word entries",
          "[container-detail-controllers-module][F02953][F02954][F02955]"
          "[F02956][F02957][F02958]") {
  for (std::size_t index = 0; index < kEntries.size(); ++index) {
    CHECK(Bound(kAddresses[index], kEntries[index]));
  }
}

TEST_CASE("F02959 registry targets the actual native MENUD detail dispatcher",
          "[container-detail-controllers-module][F02959]") {
  static_assert(
      std::is_same_v<decltype(&detail::UpdateLiveItemDetails), Entry>);
  CHECK(Bound(0x80105008, &detail::UpdateLiveItemDetails));
}

TEST_CASE("Ordinary MENUD reload retains weapon controller BSS animation",
          "[container-detail-controllers-module][F02953]") {
  LiveFixture fixture;
  fixture.AddContainerWeapon();
  fixture.Open(detail::UpdateLiveWeaponDetails);
  auto& inventory = fixture.containers.storage->container.items;
  const auto item = model::Handle(inventory, Table::kBlade, kContainerPart);
  auto blade = *inventory.Blade(item);
  blade.attributes.strength = kChangedStrength;
  model::Accept(inventory.Update(item, blade));
  VS::Menu::Framework::EndProgramState(
      VS::Menu::Framework::MenuProgram::kMenuD);
  fixture.IdleRows();
  CHECK(detail::UpdateLiveWeaponDetails(0) == 0);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().primary[0] ==
        kWeaponStrength);
  CHECK(VS::Menu::container::containerData ==
        &fixture.containers.storage->container);
  detail::ResetLiveContainerDetailControllers();
  fixture.IdleRows();
  CHECK(detail::UpdateLiveWeaponDetails(0) == 0);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().primary[0] ==
        kChangedStrength + equipment_detail_tests::kGripStrength);
}

TEST_CASE(
    "Ordinary MENUD reload retains gem countdown rather than cold resetting",
    "[container-detail-controllers-module][F02958]") {
  LiveFixture fixture;
  fixture.AddContainerGems();
  fixture.Open(detail::UpdateLiveGemDetails);
  auto& inventory = fixture.containers.storage->container.items;
  const auto item = model::Handle(inventory, Table::kGem, kContainerGem);
  auto gem = *inventory.Gem(item);
  gem.attributes.strength = kChangedStrength;
  model::Accept(inventory.Update(item, gem));
  VS::Menu::Framework::EndProgramState(
      VS::Menu::Framework::MenuProgram::kMenuD);
  fixture.IdleRows();
  CHECK(detail::UpdateLiveGemDetails(0) == 0);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().primary[0] == 9);
  detail::ResetLiveContainerDetailControllers();
  fixture.IdleRows();
  CHECK(detail::UpdateLiveGemDetails(0) == 0);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().primary[0] ==
        kChangedStrength);
}

TEST_CASE("F02957 ordinary reload preserves full-domain armor countdown",
          "[container-detail-controllers-module][F02957][issue366]") {
  LiveFixture fixture;
  fixture.AddContainerArmor();
  auto& owner = fixture.containers.storage->container;
  const auto item = model::Handle(owner.items, Table::kArmor, kContainerPart);
  owner.SetOrder(items::ItemCategory::kArmor, std::array{item});
  fixture.Open(detail::UpdateLiveArmorDetails);
  const auto strength =
      VS::Menu::Framework::SessionEquipmentDetails().primary[0];
  auto armor = *owner.items.Armor(item);
  armor.attributes.strength = kChangedStrength;
  model::Accept(owner.items.Update(item, armor));
  VS::Menu::Framework::EndProgramState(
      VS::Menu::Framework::MenuProgram::kMenuD);
  fixture.IdleRows();
  CHECK(detail::UpdateLiveArmorDetails(0) == 0);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().primary[0] == strength);
  CHECK(VS::Menu::container::containerData == &owner);
  detail::ResetLiveContainerDetailControllers();
  fixture.IdleRows();
  CHECK(detail::UpdateLiveArmorDetails(0) == 0);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().primary[0] ==
        kChangedStrength);
}

TEST_CASE("F02959 ordinary reload retains selected category and panel BSS",
          "[container-detail-controllers-module][F02959]") {
  LiveFixture fixture;
  fixture.AddContainerGems();
  model::Take(
      fixture.containers.storage->container.items.Deliver(model::Weapon()));
  fixture.containers.storage->container.RebuildOrders();
  constexpr int kGemEntry = (((kContainerRow << fw::kByteShift) | 1) << 4) | 5;
  CHECK(detail::UpdateLiveItemDetails(kGemEntry) == 0);
  VS::Menu::Framework::EndProgramState(
      VS::Menu::Framework::MenuProgram::kMenuD);
  fixture.IdleRows();
  CHECK(detail::UpdateLiveItemDetails(0) == 0);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().subtype ==
        fw::equipment_subtype::kGem);
  CHECK(VS::Menu::container::detailsViewPhase == 1);
  detail::ResetLiveContainerDetailControllers();
  fixture.IdleRows();
  CHECK(detail::UpdateLiveItemDetails(0) == 0);
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().subtype ==
        fw::equipment_subtype::kWeapon);
}
