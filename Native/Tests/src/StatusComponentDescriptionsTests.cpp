#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/ItemCatalog.hpp"
#include "Items/ItemRecords.hpp"
#include "Menu/Status/ComponentDescriptions.hpp"
#include "Menu/StatusComponentsWorld.hpp"

namespace {
namespace fixture = vs_test::status_components;
namespace status = VS::Menu::Status;
using fixture::World;
using VS::Content::ItemKind;

void CheckNativeComponent(const World& world,
                          const VS::Items::WeaponLoadout& weapon, int row) {
  if (row == 1) {
    CHECK(world.shown_weapon == weapon);
  } else if (row == 2) {
    CHECK(world.shown_part == weapon.grip);
  } else {
    CHECK(world.shown_part ==
          weapon.gems.at(static_cast<std::size_t>(row - 3)));
  }
}
}  // namespace

TEST_CASE("F02647 blade description expands material category damage and hands",
          "[status-components][F02647]") {
  World world;
  const auto before = world.buffer;
  const auto blade = fixture::Blade();
  const auto result =
      status::FormatBladeDescription(world, blade, world.buffer);
  REQUIRE(result);
  CHECK(result->help_id == "text.blade.crossbow.help");
  CHECK(result->detail.line == "text.equipment.line.weapon");
  CHECK(result->detail.material == "text.equipment.material.silver");
  CHECK(result->detail.category == "text.equipment.type.crossbow");
  CHECK(result->detail.damage == "text.equipment.type.piercing");
  CHECK(result->detail.hands == "text.equipment.hands.two");
  CHECK(world.buffer == before);
  CHECK(world.refusals.empty());
}

TEST_CASE("F02647 missing hand category refuses without publishing text",
          "[status-components][F02647]") {
  World world;
  auto blade = fixture::Blade();
  const auto before = world.buffer;
  for (const auto category : {0, 11, 255}) {
    blade.category = static_cast<std::uint8_t>(category);
    CHECK_FALSE(status::FormatBladeDescription(world, blade, world.buffer));
  }
  CHECK(world.buffer == before);
  CHECK(world.refusals.size() == 3);
}

TEST_CASE("F02647 malformed expansion and short destination are refused",
          "[status-components][F02647]") {
  World world;
  const auto before = world.buffer;
  auto blade = fixture::Blade();
  blade.material_id = "material.missing";
  CHECK_FALSE(status::FormatBladeDescription(world, blade, world.buffer));
  blade = fixture::Blade();
  blade.damage_type = 4;
  CHECK_FALSE(status::FormatBladeDescription(world, blade, world.buffer));
  blade = fixture::Blade();
  world.hands[blade.category - 1] = 2;
  CHECK_FALSE(status::FormatBladeDescription(world, blade, world.buffer));
  CHECK(world.buffer == before);
  CHECK(world.refusals.size() == 3);
}

TEST_CASE("F02648 grip uses full unsigned category and id-minus-six entry",
          "[status-components][F02648]") {
  World world;
  const auto before = world.buffer;
  const auto grip = fixture::Weapon().grip;
  const auto result = status::FormatGripDescription(
      world, grip, std::span(world.buffer).first(2));
  REQUIRE(result);
  CHECK(result->help_id == "text.grip.stock.help");
  CHECK(result->detail.line == "text.equipment.line.grip");
  CHECK(result->detail.grip == "text.equipment.grip.crossbow");
  CHECK(world.buffer == before);
  CHECK(world.refusals.empty());
}

TEST_CASE("F02648 negative entry and truncated help refuse without writes",
          "[status-components][F02648]") {
  World world;
  const auto before = world.buffer;
  auto grip = fixture::Weapon().grip;
  grip.category = 255;
  CHECK_FALSE(status::FormatGripDescription(world, grip, world.buffer));
  grip.category = 1;
  grip.definition = "grip.missing";
  CHECK_FALSE(status::FormatGripDescription(world, grip, world.buffer));
  CHECK_FALSE(
      status::FormatGripDescription(world, fixture::Blade(), world.buffer));
  CHECK(world.buffer == before);
  CHECK(world.refusals.size() == 3);
}

TEST_CASE("F02649 gem copies exactly 96 bytes including bytes after terminator",
          "[status-components][F02649]") {
  World world;
  const auto before = world.buffer;
  const auto result =
      status::CopyGemDescription(world, {.id = 261}, world.buffer);
  REQUIRE(result);
  REQUIRE(result->help_id == "text.gem.moon.help");
  const auto* gem = world.NamedDefinition("gem.moon");
  REQUIRE(gem != nullptr);
  CHECK(result->help_id->data() == gem->help.data());
  CHECK(result->detail.empty());
  CHECK(world.buffer == before);
  CHECK(world.refusals.empty());
}

TEST_CASE("F02649 short copy or invalid help offset leaves buffer unchanged",
          "[status-components][F02649]") {
  World world;
  const auto before = world.buffer;
  CHECK_FALSE(status::CopyGemDescription(world, {.id = 263}, world.buffer));
  CHECK_FALSE(status::CopyGemDescription(world, {.id = 262}, world.buffer));
  CHECK_FALSE(
      status::CopyGemDescription(world, fixture::Blade(), world.buffer));
  CHECK_FALSE(status::CopyGemDescription(
      world, {.id = 261, .definition = "gem.missing"}, world.buffer));
  CHECK(world.buffer == before);
  CHECK(world.refusals.size() == 4);
}

TEST_CASE("F02650 weapon parts format before stats and highlight the right row",
          "[status-components][F02650]") {
  for (const int row : {1, 2, 3, 5}) {
    World world;
    const auto weapon = fixture::Weapon();
    auto context = world.Context();
    const auto result = status::SelectWeaponComponent(context, row, weapon);
    REQUIRE(result);
    const auto help = row == 1   ? "text.blade.crossbow.help"
                      : row == 2 ? "text.grip.stock.help"
                      : row == 3 ? "text.gem.star.help"
                                 : "text.gem.moon.help";
    CHECK(result->help_id == help);
    CHECK(world.events == std::vector<std::uint32_t>{
                              static_cast<std::uint32_t>(row < 3 ? row : 3), 6,
                              static_cast<std::uint32_t>(row + 20)});
    CHECK(world.selected[static_cast<std::size_t>(row + 20)] == 1);
    CHECK(world.refusals.empty());
    CheckNativeComponent(world, weapon, row);

    world.inventory.reset();
    world.events.clear();
    CHECK_FALSE(status::SelectWeaponComponent(context, row, weapon));
    CHECK(world.events.empty());
    CHECK(world.refusals.size() == 1);
  }
}

TEST_CASE("Alias-free gems refuse numeric descriptions instead of showing none",
          "[status-components][native-equipment-identity]") {
  World world;
  auto weapon = fixture::Weapon();
  weapon.gems[0] = {.definition = "gem.native",
                    .kind = VS::Content::ItemKind::kGem};
  auto context = world.Context();
  const auto before = world.buffer;
  const auto result = status::SelectWeaponComponent(context, 3, weapon);
  CHECK_FALSE(result);
  CHECK(world.buffer == before);
  CHECK(world.events.empty());
  REQUIRE(world.refusals.size() == 1);
  CHECK(world.refusals.front().contains("no named definition"));
}

TEST_CASE("Status uses the inspected gem definition for named help",
          "[status-components][named-equipment]") {
  World world;
  auto weapon = fixture::Weapon();
  REQUIRE(weapon.gems[0].id == 0);
  auto context = world.Context();
  const auto result = status::SelectWeaponComponent(context, 3, weapon);
  REQUIRE(result);
  CHECK(result->help_id == "text.gem.star.help");
  CHECK(result->detail.empty());
  CHECK(world.shown_part == weapon.gems[0]);
  CHECK(world.selected[23] == 1);
  CHECK(world.refusals.empty());
}

TEST_CASE("F02650 empty socket hides bars before clearing stats",
          "[status-components][F02650]") {
  World world;
  const auto weapon = fixture::Weapon();
  auto context = world.Context();
  const auto result = status::SelectWeaponComponent(context, 4, weapon);
  REQUIRE(result);
  CHECK(result->help_id == "text.equipment.no-gems");
  CHECK(result->detail.empty());
  CHECK(world.events == std::vector<std::uint32_t>{4, 8, 5, 6, 24});
  CHECK(world.selected[24] == 1);
}

TEST_CASE("F02650 whole weapon and default rows retain original boundaries",
          "[status-components][F02650]") {
  for (const int row : {0, -20, -1, 6, 19}) {
    World world;
    const auto weapon = fixture::Weapon();
    auto context = world.Context();
    const auto result = status::SelectWeaponComponent(context, row, weapon);
    REQUIRE(result);
    if (row == 0) {
      CHECK(result->help_id == "");
      CHECK(result->detail.title == "text.equipment.base.crossbow");
      CHECK(result->detail.prefix == "text.equipment.prefix.none");
    } else {
      CHECK(result->help_id == "text.equipment.no-gems");
      CHECK(result->detail.empty());
    }
    CHECK(world.events ==
          std::vector<std::uint32_t>{6, static_cast<std::uint32_t>(row + 20)});
    CHECK(world.selected[static_cast<std::size_t>(row + 20)] == 1);
  }
}

TEST_CASE("F02650 invalid or missing row storage produces an explicit refusal",
          "[status-components][F02650]") {
  World world;
  const auto weapon = fixture::Weapon();
  auto context = world.Context();
  for (const int row : {-21, 20, std::numeric_limits<int>::max()}) {
    CHECK_FALSE(status::SelectWeaponComponent(context, row, weapon));
  }
  CHECK(world.events.empty());
  world.rows_available = false;
  CHECK_FALSE(status::SelectWeaponComponent(context, -1, weapon));
  CHECK(world.refusals.size() == 4);
}

TEST_CASE("F02651 shield has three selectable gem slots not four",
          "[status-components][F02651]") {
  for (const int row : {1, 2, 3, 4}) {
    World world;
    VS::Items::ShieldLoadout shield{};
    for (auto& gem : shield.gems) {
      gem = {.definition = "gem.star", .kind = ItemKind::kGem};
    }
    auto context = world.Context();
    const auto result = status::SelectShieldComponent(context, row, shield);
    REQUIRE(result);
    CHECK(result->help_id ==
          (row == 4 ? "text.equipment.no-gems" : "text.gem.star.help"));
    REQUIRE_FALSE(world.events.empty());
    CHECK(world.events.front() == (row == 4 ? 6 : 3));
    CHECK(world.events.back() == row + 20);
    CHECK(world.selected[static_cast<std::size_t>(row + 20)] == 1);
    if (row < 4) {
      CHECK(world.shown_part ==
            shield.gems.at(static_cast<std::size_t>(row - 1)));
    } else {
      CHECK_FALSE(world.shown_part);
    }
  }
}

TEST_CASE("F02651 empty shield socket resets but negative row only highlights",
          "[status-components][F02651]") {
  World world;
  VS::Items::ShieldLoadout shield{};
  auto context = world.Context();
  const auto result = status::SelectShieldComponent(context, 3, shield);
  REQUIRE(result);
  CHECK(result->help_id == "text.equipment.no-gems");
  CHECK(world.events == std::vector<std::uint32_t>{4, 8, 5, 6, 23});
  world.events.clear();
  CHECK(status::SelectShieldComponent(context, -1, shield));
  CHECK(world.events == std::vector<std::uint32_t>{6, 19});
  CHECK_FALSE(status::SelectShieldComponent(context, 20, shield));
}

TEST_CASE("F02652 armor returns buffer text or borrowed accessory help",
          "[status-components][F02652]") {
  World world;
  const auto before = world.buffer;
  VS::Items::ArmorLoadout armor{};
  armor.armor = {.category = 2,
                 .material = 3,
                 .definition = "helm.test",
                 .kind = ItemKind::kHelm};
  const auto helm = status::ArmorDescription(world, armor, world.buffer);
  REQUIRE(helm);
  CHECK(helm->help_id == "");
  CHECK(helm->detail.line == "text.equipment.line.armor");
  CHECK(helm->detail.title == "text.equipment.base.helm");
  CHECK(helm->detail.category == "text.equipment.type.helm");
  CHECK(helm->detail.material == "text.equipment.material.bronze");
  armor.armor = {.category = 7,
                 .definition = "accessory.ring",
                 .kind = ItemKind::kAccessory};
  const auto ring = status::ArmorDescription(world, armor, world.buffer);
  REQUIRE(ring);
  REQUIRE(ring->help_id == "text.ring.help");
  const auto* definition = world.NamedDefinition("accessory.ring");
  REQUIRE(definition != nullptr);
  CHECK(ring->help_id->data() == definition->help.data());
  CHECK(ring->detail.empty());
  CHECK(world.buffer == before);
  CHECK(world.events.empty());
  CHECK(world.refusals.empty());
}

TEST_CASE("F02652 unavailable shared item text is refused",
          "[status-components][F02652]") {
  World world;
  VS::Items::ArmorLoadout armor{};
  armor.armor = {.category = 7,
                 .definition = "accessory.ring",
                 .kind = ItemKind::kAccessory};
  world.inventory.reset();
  CHECK_FALSE(status::ArmorDescription(world, armor, world.buffer));
  CHECK_FALSE(world.refusals.empty());
}

TEST_CASE("F02653 accessory uses inventory conversion and preserves source",
          "[status-components][F02653]") {
  World world;
  VS::Items::AccessorySpawnLoadout accessory{};
  accessory.accessory = {.category = 7,
                         .strength = -128,
                         .definition = "accessory.ring",
                         .kind = ItemKind::kAccessory};
  const auto before = accessory;
  const auto buffer = world.buffer;
  const auto result =
      status::AccessoryDescription(world, accessory, world.buffer);
  REQUIRE(result);
  CHECK(result->help_id == "text.ring.help");
  CHECK(result->detail.empty());
  CHECK(accessory == before);
  CHECK(world.buffer == buffer);
  CHECK(world.refusals.empty());
}

TEST_CASE("F02653 empty accessory refuses stale stack dependent lookup",
          "[status-components][F02653]") {
  World world;
  VS::Items::AccessorySpawnLoadout accessory{};
  const auto before = world.buffer;
  CHECK_FALSE(status::AccessoryDescription(world, accessory, world.buffer));
  CHECK(world.buffer == before);
  CHECK(world.refusals.size() == 1);
  CHECK(world.events.empty());
}

TEST_CASE("F02654 flags and page independently gate detail elements",
          "[status-components][F02654]") {
  CHECK(status::IsDetailElementSelectable(0, 0x80000020U, 0));
  CHECK_FALSE(status::IsDetailElementSelectable(1, 0x20, 0));
  CHECK(status::IsDetailElementSelectable(1, 0x40, 0));
  CHECK_FALSE(status::IsDetailElementSelectable(5, 0xFFFF, 2));
  CHECK(status::IsDetailElementSelectable(7, 0, 255));
  CHECK(status::IsDetailElementSelectable(8, 0, 1));
  CHECK_FALSE(status::IsDetailElementSelectable(8, 0, 0));
  CHECK(status::IsDetailElementSelectable(17, 0x10, 0));
  CHECK_FALSE(status::IsDetailElementSelectable(16, 0xEF, 0));
}

TEST_CASE(
    "F02654 inclusive socket limit ignores high bits and rejects outsiders",
    "[status-components][F02654]") {
  for (int maximum = 0; maximum < 16; ++maximum) {
    for (int element = 9; element <= 15; ++element) {
      CHECK(status::IsDetailElementSelectable(
                element, 0xFFFFFF00U | static_cast<std::uint32_t>(maximum),
                2) == (element - 9 <= maximum));
    }
  }
  for (const int element : {2, 3, 4, 18, 19, 20}) {
    CHECK(status::IsDetailElementSelectable(element, 0, 2));
  }
  for (const int element : {-1, 21, std::numeric_limits<int>::min(),
                            std::numeric_limits<int>::max()}) {
    CHECK_FALSE(status::IsDetailElementSelectable(element, 0xFFFFFFFFU, 1));
  }
}
