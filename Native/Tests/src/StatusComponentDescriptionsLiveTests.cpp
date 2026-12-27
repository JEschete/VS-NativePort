#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string_view>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/DiscLayout.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/ModuleData.hpp"
#include "Menu/EquipmentDetailControllersLiveFixture.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/ItemRowsLiveHost.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
#include "Menu/OverlayLoadFixture.hpp"
#include "Menu/Status/ComponentDescriptionsLive.hpp"
#include "TestSupport/Inventory.hpp"

using VS::Content::disc::Locate;

namespace {
namespace status = VS::Menu::Status;
namespace fw = VS::Menu::Framework;
using VS::test_support::InventoryValue;
constexpr auto kPartAddresses = std::to_array<unsigned>({
    0x80102F64U,
    0x80103080U,
    0x80103118U,
});
constexpr int kWeaponStrength = 17;
constexpr int kComponentRow = 21;

VS::Items::WeaponLoadout Weapon() {
  VS::Items::WeaponLoadout weapon{};
  weapon.blade = {.category = 9,
                  .strength = kWeaponStrength,
                  .damage_type = 3,
                  .material = 6,
                  .definition = "blade.test"};
  weapon.grip = {.category = 4, .definition = "grip.test"};
  weapon.gems[0].definition = "gem.test";
  return weapon;
}

struct LiveFixture : equipment_detail_tests::LiveFixture {
  equipment_detail_tests::ArrayRestore<
      std::uint8_t, VS::Menu::Framework::kWeaponHandCategories>
      saved_hands{VS::Menu::Framework::BladeCategoryHands().data()};

  LiveFixture() {
    using VS::Content::ItemCatalog;
    using VS::Content::ItemKind;
    const auto catalog =
        std::make_shared<const ItemCatalog>(InventoryValue(ItemCatalog::Create({
            {.id = "blade.test",
             .kind = ItemKind::kBlade,
             .name = "text.blade",
             .help = "text.blade.help"},
            {.id = "grip.test",
             .kind = ItemKind::kGrip,
             .name = "text.grip",
             .help = "text.grip.help"},
            {.id = "gem.test",
             .kind = ItemKind::kGem,
             .name = "text.gem",
             .help = "text.gem.help"},
            {.id = "helm.test", .kind = ItemKind::kHelm, .name = "text.helm"},
            {.id = "accessory.test",
             .kind = ItemKind::kAccessory,
             .name = "text.charm",
             .help = "text.charm.help"},
        })));
    VS::Items::ReplaceLiveInventory(InventoryValue(
        VS::Items::InventoryModel::Create(catalog, VS::Items::kCarriedPolicy)));
    BindInventory();
    fw::BladeCategoryHands()[8] = 1;
    description.fill('Q');
    VS::Battle::stringContext = {};
  }
};

void CheckRetired(unsigned address) {
  CAPTURE(address);
  CHECK(VS::Content::ResolveModuleAddress(VS::Content::ModuleSymbols(),
                                          "MENU/MENU4.PRG",
                                          address) == nullptr);
}

template <typename Entry>
Entry ModuleEntry(unsigned address, Entry expected) {
  auto* resolved = VS::Content::ResolveModuleAddress(
      VS::Content::ModuleSymbols(), "MENU/MENU4.PRG", address);
  CHECK(resolved == reinterpret_cast<void*>(expected));
  if (resolved == nullptr) {
    throw std::runtime_error("missing status component module entry");
  }
  return reinterpret_cast<Entry>(resolved);
}
}  // namespace

TEST_CASE("Status part module entries preserve name and row outputs",
          "[status-components-live][F02647][F02648][F02649]") {
  LiveFixture fixture;
  const std::size_t kind = GENERATE(0U, 1U, 2U);
  CheckRetired(kPartAddresses[kind]);
  const auto weapon = Weapon();
  const std::array parts{weapon.blade, weapon.grip, weapon.gems[0]};
  const std::array format{status::FormatBladeDescription,
                          status::FormatGripDescription,
                          status::CopyGemDescription};
  constexpr std::array<std::string_view, 3> help{
      "text.blade.help", "text.grip.help", "text.gem.help"};
  fw::LiveItemRowsHost host;
  const auto buffer = fixture.description;
  fixture.rows[kComponentRow].text.front() = 0x41;
  fixture.rows[kComponentRow].row_icon = 7;
  const auto rows =
      std::bit_cast<std::array<std::byte, sizeof(fixture.rows)>>(fixture.rows);
  const auto output = format[kind](host, parts[kind], host.StringBuffer());
  REQUIRE(output);
  CHECK(output->help_id == help[kind]);
  CHECK(fixture.description == buffer);
  CHECK((std::bit_cast<std::array<std::byte, sizeof(fixture.rows)>>(
             fixture.rows) == rows));
  CHECK(std::ranges::all_of(VS::Battle::stringContext.strings,
                            [](auto* value) { return value == nullptr; }));
  if (kind == 0) {
    CHECK(output->detail.line == "text.equipment.line.weapon");
    CHECK(output->detail.material == "text.equipment.material.silver");
    CHECK(output->detail.category == "text.equipment.type.crossbow");
    CHECK(output->detail.damage == "text.equipment.type.piercing");
    CHECK(output->detail.hands == "text.equipment.hands.two");
  } else if (kind == 1) {
    CHECK(output->detail.line == "text.equipment.line.grip");
    CHECK(output->detail.grip == "text.equipment.grip.crossbow");
  } else {
    CHECK(output->detail.empty());
  }
}

TEST_CASE("Status weapon module entry publishes real blade stats and highlight",
          "[status-components-live][F02650]") {
  LiveFixture fixture;
  CheckRetired(0x8010317C);
  const auto typed = Weapon();
  auto weapon = typed;
  const auto text = fw::WithLiveContext([&](fw::Context& ctx) {
    return status::DescribeWeaponComponent(ctx, 1, weapon);
  });
  REQUIRE(text);
  CHECK(text->help_id == "text.blade.help");
  CHECK(text->detail.material == "text.equipment.material.silver");
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().primary[0] ==
        kWeaponStrength);
  CHECK(fixture.rows[kComponentRow].selected == 1);
  CHECK(weapon == typed);
}

TEST_CASE("Status shield module entry clears an empty socket but not its owner",
          "[status-components-live][F02651]") {
  LiveFixture fixture;
  CheckRetired(0x801032C4);
  VS::Items::ShieldLoadout shield{};
  VS::Menu::Framework::SessionEquipmentDetails().stats[0] = 37;
  const auto text = fw::WithLiveContext([&](fw::Context& ctx) {
    return status::DescribeShieldComponent(ctx, 1, shield);
  });
  REQUIRE(text);
  CHECK(text->help_id == "text.equipment.no-gems");
  CHECK(text->detail.empty());
  CHECK(shield == VS::Items::ShieldLoadout{});
  CHECK(VS::Menu::Framework::SessionEquipmentDetails().stats[0] == 0);
  CHECK(fixture.rows[kComponentRow].selected == 1);
  CHECK(VS::Menu::Framework::SessionWorkspace().strings.data() ==
        fixture.description.data());
}

TEST_CASE("Status armor and accessory module entries use real item text",
          "[status-components-live][F02652][F02653]") {
  LiveFixture fixture;
  CheckRetired(0x801033A4);
  CheckRetired(0x801033D4);
  fw::LiveItemRowsHost host;
  const auto buffer = fixture.description;
  VS::Items::ArmorLoadout typed_armor{};
  typed_armor.armor = {.category = 2, .material = 3, .definition = "helm.test"};
  auto armor = typed_armor;
  const auto helm = status::ArmorDescription(host, armor, host.StringBuffer());
  REQUIRE(helm);
  CHECK(helm->help_id == "");
  CHECK(helm->detail.title == "text.equipment.base.helm");
  CHECK(helm->detail.material == "text.equipment.material.bronze");
  CHECK(armor == typed_armor);
  VS::Items::AccessorySpawnLoadout typed_accessory{};
  typed_accessory.accessory = {
      .category = 7, .strength = -128, .definition = "accessory.test"};
  auto accessory = typed_accessory;
  const auto charm =
      status::AccessoryDescription(host, accessory, host.StringBuffer());
  REQUIRE(charm);
  CHECK(charm->help_id == "text.charm.help");
  CHECK(charm->detail.empty());
  CHECK(fixture.description == buffer);
  CHECK(accessory == typed_accessory);
}

TEST_CASE("Empty live accessory refuses without buffer context or row writes",
          "[status-components-live][F02653]") {
  LiveFixture fixture;
  VS::Items::AccessorySpawnLoadout accessory{};
  fixture.description.fill('Q');
  VS::Battle::stringContext.strings[0] = fixture.description.data();
  const auto buffer = fixture.description;
  const auto arguments = VS::Battle::stringContext;
  const auto rows =
      std::bit_cast<std::array<std::byte, sizeof(fixture.rows)>>(fixture.rows);
  fw::LiveItemRowsHost host;
  CHECK_FALSE(
      status::AccessoryDescription(host, accessory, host.StringBuffer()));
  CHECK(fixture.description == buffer);
  CHECK(std::equal(std::begin(arguments.strings), std::end(arguments.strings),
                   std::begin(VS::Battle::stringContext.strings)));
  CHECK((std::bit_cast<std::array<std::byte, sizeof(fixture.rows)>>(
             fixture.rows) == rows));
}

TEST_CASE("Status selectable module entry reads the current stat page",
          "[status-components-live][F02654]") {
  LiveFixture fixture;
  const auto entry =
      ModuleEntry(0x8010341C, &status::IsLiveDetailElementSelectable);
  VS::Menu::Framework::SessionEquipmentDetails().page = fw::stat_page::kType;
  CHECK(entry(5, 0xFFFF) == 0);
  VS::Menu::Framework::SessionEquipmentDetails().page = fw::stat_page::kClass;
  CHECK(entry(5, 0) == 1);
  CHECK(entry(12, 3) == 1);
  CHECK(entry(13, 3) == 0);
}

TEST_CASE("MENU4 completion preserves borrowed component text and row owners",
          "[status-components-live][menu-overlay-reload]") {
  LiveFixture fixture;
  const auto weapon = Weapon();
  const auto text = fw::WithLiveContext([&](fw::Context& ctx) {
    return status::DescribeWeaponComponent(ctx, 1, weapon);
  });
  REQUIRE(text);
  REQUIRE(text->help_id == "text.blade.help");
  const auto* owner = fw::SessionShownItems().Get();
  REQUIRE(owner == &VS::Items::LiveInventory());
  const auto blade = owner->Items().Find(weapon.blade.definition);
  REQUIRE(blade);
  REQUIRE(text->help_id->data() == owner->Items().Get(*blade)->help.data());
  const auto buffer = fixture.description;
  menu_overlay_tests::Load load(
      5, {Locate("MENU/MENU4.PRG").lba, Locate("MENU/MENU4.PRG").size});
  CHECK(load.Complete() == 1);
  REQUIRE(fw::SessionShownItems().Get() == owner);
  CHECK(text->help_id == "text.blade.help");
  CHECK(text->detail.hands == "text.equipment.hands.two");
  CHECK(VS::Menu::Framework::SessionWorkspace().strings.data() ==
        fixture.description.data());
  CHECK(VS::Menu::Framework::SessionWorkspace().rows.data() ==
        fixture.rows.data());
  CHECK(fixture.description == buffer);
}
