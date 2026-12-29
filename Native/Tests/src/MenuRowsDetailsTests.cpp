// Hand-maintained tests for the typed menu item rows and equipment details
// (#276).
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Battle/TargetingState.hpp"
#include "Content/DataStore.hpp"
#include "Content/ItemHelpText.hpp"
#include "Items/EquipmentStats.hpp"
#include "Items/InventoryModel.hpp"
#include "Items/ItemRecords.hpp"
#include "Menu/Framework/EquipmentDetails.hpp"
#include "Menu/Framework/EquipmentDetailsLive.hpp"
#include "Menu/Framework/EquipmentDetailsLiveState.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/ItemRows.hpp"
#include "Menu/Framework/ItemRowsLive.hpp"
#include "Menu/Framework/ItemRowsLiveHost.hpp"
#include "Menu/Framework/ItemRowsLiveState.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Status/ComponentDescriptions.hpp"
#include "Render/EncodedText.hpp"
#include "Render/UiPackets.hpp"
#include "TestSupport/ChannelWarnings.hpp"
#include "TestSupport/Inventory.hpp"
#include "TestSupport/ItemCatalogRoot.hpp"

namespace {
namespace fw = VS::Menu::Framework;
namespace items = VS::Items;
using fw::TextRef;
using fw::TextSource;

constexpr std::uint8_t kTerminator = 0xE7;
constexpr std::size_t kHandCategories = 10;
namespace content = VS::Content;
const TextRef kEmptyText{.source = TextSource::kEmpty};
TextRef WeaponName(items::ItemHandle weapon) {
  return {.source = TextSource::kWeaponName, .item = weapon};
}

template <typename Value>
Value Required(std::expected<Value, std::string> result) {
  if (!result) FAIL(result.error());
  return std::move(*result);
}

void RequireOk(const std::expected<void, std::string>& result) {
  if (!result) FAIL(result.error());
}

const items::InventoryModel::Catalog& MenuCatalog() {
  static const auto catalog = VS::test_support::AllItemCatalog(true);
  return catalog;
}

items::InventoryModel MakeInventory(
    const items::InventoryPolicy& policy = items::kCarriedPolicy) {
  static const auto catalog = MenuCatalog();
  return Required(items::InventoryModel::Create(catalog, policy));
}

items::BladeItem Blade() {
  return {.definition = "blade.item-5",
          .category = 1,
          .damage_type = 3,
          .cost_type = 4,
          .material = "material.bronze"};
}

items::GripItem Grip() {
  return {.definition = "grip.item-100", .category = 3, .gem_capacity = 2};
}

items::ArmorItem Armor() {
  return {.definition = "helm.item-143",
          .category = 2,
          .material = "material.iron"};
}

items::GemItem Gem() { return {.definition = "gem.item-262"}; }

items::WeaponDelivery Weapon() {
  items::ItemName name{};
  name.fill(static_cast<char>(kTerminator));
  name[0] = 0x31;
  return {.blade = Blade(), .grip = Grip(), .gems = {Gem()}, .name = name};
}

items::ShieldDelivery Shield() {
  return {.base = {.definition = "shield.item-127",
                   .category = 1,
                   .gem_capacity = 2,
                   .material = "material.hagane"},
          .gems = {Gem()}};
}

// "name(a,b)" in decimal, the form the fakes log their calls in.
std::string Call(std::string_view name,
                 std::initializer_list<std::int64_t> args) {
  std::string text(name);
  text += '(';
  bool first = true;
  for (const std::int64_t arg : args) {
    if (!first) {
      text += ',';
    }
    text += std::to_string(arg);
    first = false;
  }
  return text + ')';
}

class FakeRows final : public fw::ItemRowsHost {
 public:
  void Refuse(std::string_view what) override { refusals.emplace_back(what); }
  std::span<const std::uint8_t> WeaponHands() override { return hands; }
  const items::InventoryModel* Inventory() override {
    return bound ? &inventory : nullptr;
  }
  std::optional<items::WeaponLoadout> InventoryWeaponLoadout(
      items::ItemHandle weapon) override {
    if (!bound || inventory.Weapon(weapon) == nullptr) return std::nullopt;
    if (weapon_loadout) {
      auto loadout = *weapon_loadout;
      loadout.inventory_item = weapon;
      return loadout;
    }
    return ItemTextHost::InventoryWeaponLoadout(weapon);
  }
  std::optional<items::ShieldLoadout> InventoryShieldLoadout(
      items::ItemHandle shield) override {
    if (!bound || inventory.Shield(shield) == nullptr) return std::nullopt;
    if (shield_loadout) {
      auto loadout = *shield_loadout;
      loadout.inventory_item = shield;
      return loadout;
    }
    return ItemTextHost::InventoryShieldLoadout(shield);
  }
  [[nodiscard]] items::ItemHandle Handle(items::InventoryTable table,
                                         std::uint16_t slot = 0) const {
    const auto handle = inventory.HandleAt(table, slot);
    if (!handle) FAIL("missing native item fixture");
    return *handle;
  }
  std::span<std::uint8_t> StringBuffer() override { return buffer; }
  void DeactivateRow(int row_index) override {
    placements.push_back(Call("Deactivate", {row_index}));
  }
  fw::MenuRow* SetMenuItemLabel(const fw::RowPlacement& placement,
                                std::string_view id) override {
    placements.push_back(
        Call("Place", {placement.row, placement.x, placement.y, placement.w,
                       placement.background_width}));
    labels.emplace_back(placement.row, id);
    if (refuse_rows) return nullptr;
    row = {};
    return &row;
  }

  std::array<std::uint8_t, kHandCategories> hands{0, 0, 1, 0, 1, 0, 1, 1, 1, 0};
  std::optional<items::WeaponLoadout> weapon_loadout;
  std::optional<items::ShieldLoadout> shield_loadout;
  items::InventoryModel inventory = MakeInventory();
  bool bound = true;
  std::array<std::uint8_t, fw::kRowDescriptionBufferBytes> buffer{};
  std::vector<std::string> placements;
  std::vector<std::pair<int, std::string>> labels;
  fw::MenuRow row;
  bool refuse_rows = false;
  std::vector<std::string> refusals;
};

struct ShownItemsRestore {
  fw::ShownItems previous = fw::SessionShownItems();
  ShownItemsRestore() = default;
  ~ShownItemsRestore() { fw::SessionShownItems() = previous; }
  ShownItemsRestore(const ShownItemsRestore&) = delete;
  ShownItemsRestore& operator=(const ShownItemsRestore&) = delete;
};

// A weapon whose greatest total is class 1 (60, rank 1) and whose runner-up
// is affinity 2 (25, rank 2).
items::ClassAffinityCurrent RankedTotals() {
  items::ClassAffinityCurrent totals;
  totals.classes[1][1] = 60;
  totals.affinities[1][2] = 25;
  return totals;
}

items::WeaponLoadout SampleWeapon() {
  items::WeaponLoadout weapon;
  weapon.blade.category = 2;
  weapon.blade.material = 2;
  weapon.blade.damage_type = 1;
  weapon.class_affinity = RankedTotals();
  return weapon;
}

items::ShieldLoadout SampleShield() {
  items::ShieldLoadout shield;
  shield.base.id = 127;
  shield.base.material = 5;
  shield.class_affinity = RankedTotals();
  return shield;
}

TEST_CASE("Item help texts stay inside the text", "[menu][menu-rows-details]") {
  content::NativeTextCatalog catalog;
  const auto missing =
      content::BindEquipmentHelp(catalog, "text.blade.help", {});
  REQUIRE_FALSE(missing);
  CHECK(missing.error().contains("text.blade.help"));
  catalog.strings["text.blade.help"] =
      Required(content::ParseNativeText("Help", "test"));
  const auto no_line = content::BindEquipmentHelp(
      catalog, "text.blade.help", {.line = content::kWeaponLine});
  REQUIRE_FALSE(no_line);
  CHECK(no_line.error().contains(content::kWeaponLine));
}

TEST_CASE("Equipment title ranks rank the greatest and runner-up totals",
          "[menu][menu-rows-details]") {
  CHECK(fw::EquipmentTitleRanks(RankedTotals()) == 0x10102);
  items::ClassAffinityCurrent affinity;
  affinity.classes[1][0] = 95;
  affinity.affinities[1][3] = 100;
  CHECK(fw::EquipmentTitleRanks(affinity) == 0x90209);
  items::ClassAffinityCurrent tied;
  tied.classes[1][0] = 40;
  tied.classes[1][3] = 40;
  CHECK(fw::EquipmentTitleRanks(tied) == 4);
  items::ClassAffinityCurrent saturated;
  saturated.classes[1][2] = 32767;
  CHECK(fw::EquipmentTitleRanks(saturated) == 0x20000);
}

TEST_CASE("Equipment title ranks ignore the first totals and negatives",
          "[menu][menu-rows-details]") {
  CHECK(fw::EquipmentTitleRanks({}) == 0);
  items::ClassAffinityCurrent first_row;
  first_row.classes[0][1] = 99;
  first_row.affinities[0][1] = 99;
  CHECK(fw::EquipmentTitleRanks(first_row) == 0);
  items::ClassAffinityCurrent negative;
  negative.classes[1][1] = -5;
  negative.affinities[1][6] = -40;
  CHECK(fw::EquipmentTitleRanks(negative) == 0);
}

// ---------------------------------------------------------------- weapons

TEST_CASE("Weapon rows format the class template into the buffer",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  const auto row = fw::FormatWeaponRow(fake, SampleWeapon(), {});
  CHECK_FALSE(row.name);
  CHECK(row.row_type == 0x08020000);
  const auto line = row.DetailLine();
  CHECK(line.prefix == "text.equipment.prefix.knightly");
  CHECK(line.title == "text.equipment.prestige.weapon.beast.high");
  CHECK(line.hands == "text.equipment.hands.one");
  CHECK(line.damage == "text.equipment.type.blunt");
  CHECK(line.category == "text.equipment.type.sword");
  CHECK(line.material == "text.equipment.material.leather");
  CHECK(fake.refusals.empty());
}

TEST_CASE("Unranked weapon rows show the category's base title",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  items::WeaponLoadout weapon;
  weapon.blade.category = 3;
  weapon.blade.material = 1;
  weapon.blade.damage_type = 2;
  const fw::ItemRowText row = fw::FormatWeaponRow(fake, weapon, fake.buffer);
  CHECK(row.row_type == 0x0C010000);
  const auto line = row.DetailLine();
  CHECK(line.prefix == content::kNoEquipmentPrefix);
  CHECK(line.title == "text.equipment.base.great-sword");
  CHECK(line.hands == "text.equipment.hands.two");
  CHECK(line.damage == "text.equipment.type.edged");
  CHECK(line.category == "text.equipment.type.great-sword");
  CHECK(line.material == "text.equipment.material.wood");
  CHECK(fake.refusals.empty());
}

TEST_CASE("Weapon rows before the text load are refused and emptied",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  const auto row = fw::FormatWeaponRow(fake, SampleWeapon(), {});
  CHECK_FALSE(row.name);
  const auto missing = content::BindEquipmentHelp({}, {}, row.DetailLine());
  REQUIRE_FALSE(missing);
  CHECK(missing.error().contains(content::kClassLine));
}

TEST_CASE("Weapon rows refuse a blade category past the hand table",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  items::WeaponLoadout weapon;
  weapon.blade.category = 11;
  weapon.blade.material = 1;
  weapon.blade.damage_type = 1;
  const fw::ItemRowText row = fw::FormatWeaponRow(fake, weapon, fake.buffer);
  CHECK(fake.refusals == std::vector<std::string>{
                             "item text: blade category past the hand table"});
  CHECK(row.description == kEmptyText);
  weapon.blade.category = 0;
  fake.refusals.clear();
  (void)fw::FormatWeaponRow(fake, weapon, fake.buffer);
  CHECK(fake.refusals == std::vector<std::string>{
                             "item text: blade category past the hand table"});
}

TEST_CASE("Weapon rows refuse templates that do not fit the buffer",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  std::array<std::uint8_t, 1> scratch{0x55};
  const auto row = fw::FormatWeaponRow(fake, SampleWeapon(), scratch);
  CHECK(fake.refusals.empty());
  CHECK(scratch.front() == 0x55);
  CHECK(row.DetailLine().line == content::kWeaponLine);
  CHECK(row.DetailLine().title == "text.equipment.prestige.weapon.beast.high");
}

TEST_CASE("Inventory weapon rows name the weapon and format its stats",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  auto source = Weapon();
  source.blade.category = 2;
  source.blade.material = "material.leather";
  const auto weapon = Required(fake.inventory.Deliver(std::move(source)));
  const fw::ItemRowText row =
      fw::FormatInventoryWeaponRow(fake, weapon, fake.buffer);
  CHECK(row.name == WeaponName(weapon));
  CHECK(row.DetailLine().category == "text.equipment.type.sword");
  CHECK(row.row_type == 0x08020000);
  CHECK(fake.refusals.empty());
}

TEST_CASE("Inventory weapon rows without stats are refused",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  fake.buffer[0] = 0x55;
  const fw::ItemRowText row =
      fw::FormatInventoryWeaponRow(fake, items::ItemHandle{}, fake.buffer);
  CHECK(fake.refusals ==
        std::vector<std::string>{
            "item text: no stats for the weapon's inventory table"});
  CHECK(row.name == WeaponName(items::ItemHandle{}));
  CHECK(row.description == kEmptyText);
  CHECK(row.row_type == 0);
  CHECK(fake.buffer[0] == kTerminator);
}

TEST_CASE("Inventory weapon rows do not alias equal instances or stale handles",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  const auto first = Required(fake.inventory.Deliver(Weapon()));
  const auto second = Required(fake.inventory.Deliver(Weapon()));
  const auto row = fw::FormatInventoryWeaponRow(fake, second, fake.buffer);
  CHECK(row.name == WeaponName(second));
  auto copy = fake.inventory;
  const auto foreign =
      copy.HandleAt(items::InventoryTable::kWeapon, second.slot);
  if (!foreign) FAIL("missing copied weapon");
  CHECK(fw::FormatInventoryWeaponRow(fake, *foreign, fake.buffer).row_type ==
        0);
  RequireOk(fake.inventory.Remove(first));
  const auto replacement = Required(fake.inventory.Deliver(Weapon()));
  CHECK(replacement.slot == first.slot);
  CHECK(fw::FormatInventoryWeaponRow(fake, first, fake.buffer).row_type == 0);
  CHECK(fw::FormatInventoryWeaponRow(fake, replacement, fake.buffer).row_type ==
        0x04030000);
  fake.inventory = std::move(copy);
  CHECK(fw::FormatInventoryWeaponRow(fake, second, fake.buffer).row_type == 0);
  CHECK(fake.refusals.size() == 3);
}

// ---------------------------------------------------------------- parts

TEST_CASE("Native material names and appearances reach item descriptions",
          "[menu][menu-rows-details][native-materials]") {
  FakeRows fake;
  auto materials = content::OriginalMaterialDefinitions();
  materials.push_back({.id = "material.mithril",
                       .legacy_id = std::nullopt,
                       .name = "{spacing:256}Mithril",
                       .appearance = "material.silver"});
  const auto catalog = std::make_shared<const content::ItemCatalog>(
      Required(MenuCatalog()->WithMaterials(std::move(materials))));
  fake.inventory =
      Required(items::InventoryModel::Create(catalog, items::kCarriedPolicy));
  auto blade = Blade();
  blade.material = "material.mithril";
  const auto row = fw::FormatBladeRow(fake, blade, {});
  const auto line = row.DetailLine();
  CHECK(row.name_id == "text.blade.item-5");
  CHECK(row.row_type == 0x04060000);
  CHECK(line.material.empty());
  CHECK(Required(content::FormatNativeText(
            line.material_name, blade.material)) == "{spacing:256}Mithril");
  items::EquipmentPart part;
  RequireOk(items::ReadInventoryBladeStats(part, blade, *catalog));
  const auto status = VS::Menu::Status::FormatBladeDescription(fake, part, {});
  if (!status) FAIL("missing blade detail");
  CHECK(status->detail == line);
  CHECK(fake.refusals.empty());
}

TEST_CASE("Blade rows format the blade's description",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  const auto row = fw::FormatBladeRow(fake, Blade(), {});
  CHECK(row.name_id == "text.blade.item-5");
  CHECK(row.help_id == "text.blade.item-5.help");
  CHECK(row.row_type == 0x04030000);
  const auto line = row.DetailLine();
  CHECK(line.damage == "text.equipment.type.piercing");
  CHECK(line.hands == "text.equipment.hands.one");
  CHECK(line.category == "text.equipment.type.dagger");
  CHECK(line.material == "text.equipment.material.bronze");
}

TEST_CASE("Grip rows format the grip's description",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  const auto row = fw::FormatGripRow(fake, Grip(), {});
  CHECK(row.name_id == "text.grip.item-100");
  CHECK(row.help_id == "text.grip.item-100.help");
  CHECK(row.row_type == 0x34000000);
  CHECK(row.DetailLine().grip == "text.equipment.grip.polearm");
}

TEST_CASE("Shield rows format the armour template",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  const auto row = fw::FormatShieldRow(fake, SampleShield(), {});
  CHECK(row.name_id == "text.shield.item-127");
  CHECK(row.row_type == 0x3C050000);
  CHECK(row.DetailLine().prefix == "text.equipment.prefix.knightly");
  CHECK(row.DetailLine().title == "text.equipment.prestige.armor.beast.high");
  CHECK(row.DetailLine().category == "text.equipment.type.shield");
  CHECK(row.DetailLine().material == "text.equipment.material.hagane");
  auto base = SampleShield();
  base.class_affinity = {};
  CHECK(fw::FormatShieldRow(fake, base, {}).DetailLine().title ==
        "text.equipment.base.shield");
  CHECK(fake.refusals.empty());
}

TEST_CASE("Inventory shield rows need the shield's stats",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  const fw::ItemRowText refused =
      fw::FormatInventoryShieldRow(fake, items::ItemHandle{}, fake.buffer);
  CHECK(fake.refusals ==
        std::vector<std::string>{
            "item text: no stats for the shield's inventory table"});
  CHECK(refused.name == kEmptyText);
  CHECK(refused.description == kEmptyText);
  CHECK(refused.row_type == 0);
  fake.refusals.clear();
  const auto shield = Required(fake.inventory.Deliver(Shield()));
  const fw::ItemRowText row =
      fw::FormatInventoryShieldRow(fake, shield, fake.buffer);
  CHECK(row.name_id == "text.shield.item-127");
  CHECK(row.row_type == 0x3C050000);
  CHECK(fake.refusals.empty());
}

TEST_CASE("Armor rows format the armour template",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  items::ArmorLoadout armor;
  armor.armor.id = 143;
  armor.armor.category = 2;
  armor.armor.material = 4;
  const auto row = fw::FormatArmorRow(fake, armor, {});
  CHECK(row.name_id == "text.helm.item-143");
  CHECK(row.row_type == 0x40040000);
  CHECK(row.DetailLine().prefix == content::kNoEquipmentPrefix);
  CHECK(row.DetailLine().title == "text.equipment.base.helm");
  CHECK(row.DetailLine().category == "text.equipment.type.helm");
  CHECK(row.DetailLine().material == "text.equipment.material.iron");
  CHECK(fake.refusals.empty());
}

TEST_CASE("Accessory rows show the accessory's own description",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  items::ArmorLoadout accessory;
  accessory.armor.id = 225;
  accessory.armor.category = 7;
  const fw::ItemRowText row = fw::FormatArmorRow(fake, accessory, fake.buffer);
  CHECK(row.name_id == "text.accessory.item-225");
  CHECK(row.help_id == "text.accessory.item-225.help");
  CHECK(row.row_type == 0x54000000);
  CHECK(row.DetailLine().Empty());
}

TEST_CASE("Inventory armor rows assemble the armour's stats",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  const auto row = fw::FormatInventoryArmorRow(fake, Armor(), {});
  CHECK(row.name_id == "text.helm.item-143");
  CHECK(row.row_type == 0x40040000);
  CHECK(row.DetailLine().title == "text.equipment.base.helm");
  CHECK(row.DetailLine().material == "text.equipment.material.iron");
}

TEST_CASE("Gem rows copy the gem's description", "[menu][menu-rows-details]") {
  FakeRows fake;
  const auto row = fw::FormatGemRow(fake, Gem(), {});
  CHECK(row.name_id == "text.gem.item-262");
  CHECK(row.help_id == "text.gem.item-262.help");
  CHECK(row.row_type == 0x58000000);
  CHECK_FALSE(row.description);
}

TEST_CASE("Gem rows refuse a copy past the buffer",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  std::array<std::uint8_t, 1> small{0x53};
  const auto row = fw::FormatGemRow(fake, Gem(), small);
  CHECK(row.help_id == "text.gem.item-262.help");
  CHECK(small.front() == 0x53);
  CHECK(fake.refusals.empty());
}

TEST_CASE("Gem rows refuse a description copy past the text",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  const auto row = fw::FormatGemRow(fake, {.definition = "gem.missing"}, {});
  CHECK(row.description == kEmptyText);
  CHECK_FALSE(row.help_id);
  CHECK_FALSE(fake.refusals.empty());
}

TEST_CASE("Misc item rows copy the description and count",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  const items::MiscItem misc{.definition = "consumable.item-324", .count = 7};
  const auto row = fw::FormatMiscItemRow(fake, misc, {});
  CHECK(row.name_id == "text.consumable.item-324");
  CHECK(row.help_id == "text.consumable.item-324.help");
  CHECK(row.row_type == 0xE00);
  const auto refused = fw::FormatMiscItemRow(
      fake, {.definition = "gem.item-262", .count = 1}, {});
  CHECK(fake.refusals ==
        std::vector<std::string>{
            "item text: misc item definition has the wrong kind"});
  CHECK(refused.name == kEmptyText);
  CHECK(refused.description == kEmptyText);
}

TEST_CASE("Native part rows refuse missing definitions and materials",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  auto blade = Blade();
  blade.definition = "grip.item-100";
  CHECK(fw::FormatBladeRow(fake, blade, fake.buffer).name == kEmptyText);
  auto armor = Armor();
  armor.material = "material.unknown";
  CHECK(fw::FormatInventoryArmorRow(fake, armor, fake.buffer).description ==
        kEmptyText);
  const items::MiscItem misc{.definition = "consumable.unknown", .count = 1};
  CHECK(fw::FormatMiscItemRow(fake, misc, fake.buffer).name == kEmptyText);
  CHECK(fake.refusals == std::vector<std::string>{
                             "equipment 'grip.item-100' has the wrong kind",
                             "unknown equipment material 'material.unknown'",
                             "item text: unknown misc item definition"});
  CHECK(fake.buffer.front() == kTerminator);
}

TEST_CASE("Native part rows refuse an unbound catalog",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  fake.bound = false;
  const auto row = fw::FormatGemRow(fake, Gem(), fake.buffer);
  CHECK(row.name == kEmptyText);
  CHECK(row.description == kEmptyText);
  CHECK(fake.refusals ==
        std::vector<std::string>{"item text: gem has no named definition"});
}

TEST_CASE("Alias-free equipment refuses numeric-only row text explicitly",
          "[menu][menu-rows-details][native-equipment-identity]") {
  using VS::Content::ItemKind;
  const auto catalog = std::make_shared<const VS::Content::ItemCatalog>(
      Required(VS::Content::ItemCatalog::Create(
          {{.id = "blade.native", .kind = ItemKind::kBlade},
           {.id = "grip.native", .kind = ItemKind::kGrip},
           {.id = "shield.native", .kind = ItemKind::kShield},
           {.id = "helm.native", .kind = ItemKind::kHelm},
           {.id = "gem.native", .kind = ItemKind::kGem}})));
  FakeRows fake;
  fake.inventory =
      Required(items::InventoryModel::Create(catalog, items::kCarriedPolicy));
  fw::ItemRowText row;
  SECTION("blade") {
    auto blade = Blade();
    blade.definition = "blade.native";
    row = fw::FormatBladeRow(fake, blade, fake.buffer);
  }
  SECTION("grip") {
    auto grip = Grip();
    grip.definition = "grip.native";
    row = fw::FormatGripRow(fake, grip, fake.buffer);
  }
  SECTION("gem") {
    row = fw::FormatGemRow(fake, {.definition = "gem.native"}, fake.buffer);
  }
  SECTION("armor") {
    auto armor = Armor();
    armor.definition = "helm.native";
    row = fw::FormatInventoryArmorRow(fake, armor, fake.buffer);
  }
  SECTION("shield") {
    auto shield = Shield();
    shield.base.definition = "shield.native";
    shield.gems.clear();
    const auto handle = Required(fake.inventory.Deliver(shield));
    row = fw::FormatInventoryShieldRow(fake, handle, fake.buffer);
  }
  CHECK(row.description == kEmptyText);
  CHECK(row.name_id.empty());
  REQUIRE(fake.refusals.size() == 1);
  CHECK(fake.refusals.front().contains("no named definition"));
}

TEST_CASE("Assembled weapon class text does not require blade or grip aliases",
          "[menu][menu-rows-details][native-equipment-identity]") {
  using VS::Content::ItemKind;
  const auto catalog = std::make_shared<const VS::Content::ItemCatalog>(
      Required(VS::Content::ItemCatalog::Create({
          {.id = "blade.training",
           .kind = ItemKind::kBlade,
           .model = "model.weapon.battle-axe"},
          {.id = "grip.training", .kind = ItemKind::kGrip},
      })));
  FakeRows fake;
  fake.inventory =
      Required(items::InventoryModel::Create(catalog, items::kCarriedPolicy));
  auto weapon = Weapon();
  weapon.blade.definition = "blade.training";
  weapon.blade.material = "material.leather";
  weapon.grip.definition = "grip.training";
  weapon.gems.clear();
  const auto handle = Required(fake.inventory.Deliver(weapon));
  const auto row = fw::FormatInventoryWeaponRow(fake, handle, fake.buffer);
  CHECK(row.name == WeaponName(handle));
  CHECK(row.DetailLine().material == "text.equipment.material.leather");
  CHECK(row.DetailLine().title == "text.equipment.base.dagger");
  CHECK(row.row_type == 0x04020000);
  CHECK(fake.refusals.empty());
}

// ---------------------------------------------------------------- detail rows

items::ItemHandle AddSampleWeapon(FakeRows& fake) {
  return Required(fake.inventory.Deliver(Weapon()));
}

void BindNamedParts(FakeRows& fake) {
  using VS::Content::ItemKind;
  const auto catalog = std::make_shared<const VS::Content::ItemCatalog>(
      Required(VS::Content::ItemCatalog::Create({
          {.id = "blade.item-5",
           .kind = ItemKind::kBlade,
           .name = "text.blade",
           .help = "text.blade.help",
           .model = "model.weapon.battle-axe"},
          {.id = "grip.item-100", .kind = ItemKind::kGrip, .name = "text.grip"},
          {.id = "shield.item-127",
           .kind = ItemKind::kShield,
           .name = "text.shield",
           .model = "model.weapon.buckler"},
          {.id = "gem.item-262", .kind = ItemKind::kGem, .name = "text.gem"},
          {.id = "helm.item-143", .kind = ItemKind::kHelm, .name = "text.helm"},
          {.id = "accessory.star",
           .kind = ItemKind::kAccessory,
           .name = "text.star",
           .help = "text.star.help"},
      })));
  fake.inventory =
      Required(items::InventoryModel::Create(catalog, items::kCarriedPolicy));
}

TEST_CASE("Unnumbered shields and armor keep their composed equipment layout",
          "[menu-rows-details][named-equipment]") {
  FakeRows fake;
  BindNamedParts(fake);
  const auto handle = Required(fake.inventory.Deliver(Shield()));
  const auto shield = fw::FormatInventoryShieldRow(fake, handle, fake.buffer);
  CHECK(shield.name_id == "text.shield");
  CHECK(shield.row_type == 0x3C050000);
  CHECK(shield.DetailLine().category == "text.equipment.type.shield");
  CHECK(shield.DetailLine().material == "text.equipment.material.hagane");
  const auto helm = fw::FormatInventoryArmorRow(fake, Armor(), fake.buffer);
  CHECK(helm.name_id == "text.helm");
  CHECK(helm.row_type == 0x40040000);
  CHECK(helm.DetailLine().title == "text.equipment.base.helm");
  CHECK(helm.DetailLine().material == "text.equipment.material.iron");
  CHECK(fake.refusals.empty());
}

TEST_CASE("Named accessory pages keep the catalog owner and reject stale slots",
          "[menu-rows-details][named-equipment]") {
  FakeRows fake;
  BindNamedParts(fake);
  const auto handle = Required(
      fake.inventory.Add(items::ArmorItem{.definition = "accessory.star",
                                          .category = 7,
                                          .material = "material.iron"}));
  fw::LiveItemRowsHost host(fake.inventory);
  const auto detail = Required(host.DetailRow(handle));
  CHECK(detail.View().name_id == "text.star");
  CHECK(detail.View().help_id == "text.star.help");
  CHECK(detail.View().description.empty());
  RequireOk(fake.inventory.Remove(handle));
  CHECK_FALSE(host.DetailRow(handle));
}

TEST_CASE("Named picker help keeps its shared equipment line separate",
          "[menu][menu-rows-details][named-picker]") {
  FakeRows fake;
  BindNamedParts(fake);
  const auto blade = fw::FormatPartRow(fake, Blade(), fake.buffer);
  CHECK(blade.name_id == "text.blade");
  CHECK(blade.help_id == "text.blade.help");
  CHECK(blade.row_type == 0x04030000);
  CHECK(blade.DetailLine().damage == "text.equipment.type.piercing");
  CHECK(blade.DetailLine().material == "text.equipment.material.bronze");
  const auto gem = fw::FormatPartRow(fake, Gem(), fake.buffer);
  CHECK(gem.help_id == "");
  CHECK_FALSE(gem.description);
  CHECK(fake.refusals.empty());
}

TEST_CASE("Named weapon components need neither original item table",
          "[menu][menu-rows-details][named-parts]") {
  FakeRows fake;
  BindNamedParts(fake);
  const auto handle = AddSampleWeapon(fake);
  REQUIRE(fw::CreateWeaponComponentRow(fake, 1, handle, true));
  CHECK(fake.row.material == 3);
  CHECK(fake.row.target0 == 162);
  REQUIRE(fw::CreateWeaponComponentRow(fake, 2, handle, false));
  CHECK(fake.row.row_icon == 13);
  REQUIRE(fw::CreateWeaponComponentRow(fake, 3, handle, false));
  CHECK(fake.row.unselectable == 0);
  CHECK(fake.labels ==
        std::vector<std::pair<int, std::string>>{
            {11, "text.blade"}, {12, "text.grip"}, {13, "text.gem"}});
  CHECK(fake.refusals.empty());
}

TEST_CASE("A named shield gem uses its socket and a refused label stays absent",
          "[menu][menu-rows-details][named-parts]") {
  FakeRows fake;
  BindNamedParts(fake);
  const auto handle = Required(fake.inventory.Deliver(Shield()));
  REQUIRE(fw::CreateShieldGemRow(fake, 1, handle, true));
  CHECK(fake.row.row_icon == 22);
  CHECK(fake.row.target0 == 169);
  CHECK(fake.labels ==
        std::vector<std::pair<int, std::string>>{{11, "text.gem"}});
  fake.refuse_rows = true;
  CHECK_FALSE(fw::CreateShieldGemRow(fake, 1, handle, false));
  CHECK(fake.labels.back().second == "text.gem");
}

TEST_CASE("Weapon component rows place the blade and grip",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  const auto weapon = AddSampleWeapon(fake);
  CHECK(fw::CreateWeaponComponentRow(fake, 1, weapon, false) == &fake.row);
  CHECK(fw::CreateWeaponComponentRow(fake, 2, weapon, true) == &fake.row);
  CHECK(fake.placements ==
        std::vector<std::string>{"Deactivate(11)", "Place(11,162,34,158,0)",
                                 "Deactivate(12)", "Place(12,162,50,158,0)"});
  CHECK(fake.labels ==
        std::vector<std::pair<int, std::string>>{{11, "text.blade.item-5"},
                                                 {12, "text.grip.item-100"}});
  CHECK(fake.refusals.empty());
}

TEST_CASE(
    "Alias-free components refuse insertion instead of drawing empty rows",
    "[menu][menu-rows-details][native-equipment-identity]") {
  FakeRows fake;
  const auto original = fake.inventory.Items().Definitions();
  std::vector<VS::Content::ItemDefinition> definitions(original.begin(),
                                                       original.end());
  definitions.push_back(
      {.id = "gem.native", .kind = VS::Content::ItemKind::kGem});
  const auto catalog = std::make_shared<const VS::Content::ItemCatalog>(
      Required(VS::Content::ItemCatalog::Create(std::move(definitions))));
  fake.inventory =
      Required(items::InventoryModel::Create(catalog, items::kCarriedPolicy));
  auto weapon = Weapon();
  weapon.gems = {items::GemItem{.definition = "gem.native"}};
  const auto handle = Required(fake.inventory.Deliver(weapon));
  CHECK(fw::CreateWeaponComponentRow(fake, 3, handle, false) == nullptr);
  CHECK(fake.placements.empty());
  CHECK(fake.labels.empty());
  CHECK(std::ranges::any_of(fake.refusals, [](const auto& refusal) {
    return refusal.contains("has no name");
  }));
}

TEST_CASE("Weapon component rows style the blade row",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  const auto weapon = AddSampleWeapon(fake);
  REQUIRE(fw::CreateWeaponComponentRow(fake, 1, weapon, false) == &fake.row);
  CHECK(fake.row.row_icon == 1);
  CHECK(fake.row.material == 3);
  CHECK(fake.row.unselectable == 0);
  CHECK(fake.row.state == fw::RowState::kInactive);
}

TEST_CASE("Weapon component rows slide the grip row in",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  const auto weapon = AddSampleWeapon(fake);
  REQUIRE(fw::CreateWeaponComponentRow(fake, 2, weapon, true) == &fake.row);
  CHECK(fake.row.row_icon == 13);
  CHECK(fake.row.x == 320);
  CHECK(fake.row.state == fw::RowState::kSlideX);
  CHECK(fake.row.target0 == 162);
}

TEST_CASE("Weapon component rows place the gem slots",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  const auto weapon = AddSampleWeapon(fake);
  CHECK(fw::CreateWeaponComponentRow(fake, 3, weapon, false) == &fake.row);
  CHECK(fw::CreateWeaponComponentRow(fake, 4, weapon, false) == &fake.row);
  CHECK(fw::CreateWeaponComponentRow(fake, 5, weapon, false) == nullptr);
  CHECK(fake.placements ==
        std::vector<std::string>{"Deactivate(13)", "Place(13,169,66,151,0)",
                                 "Deactivate(14)", "Place(14,169,82,151,0)",
                                 "Deactivate(15)"});
  REQUIRE(fake.labels.size() == 2);
  CHECK(fake.labels[0].second == "text.gem.item-262");
  CHECK(fake.labels[1].second == "text.equipment.none");
  CHECK(fake.refusals.empty());
}

TEST_CASE("Weapon component rows style filled and empty gem slots",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  const auto weapon = AddSampleWeapon(fake);
  REQUIRE(fw::CreateWeaponComponentRow(fake, 3, weapon, false) == &fake.row);
  CHECK(fake.row.row_icon == 0x16);
  CHECK(fake.row.unselectable == 0);
  REQUIRE(fw::CreateWeaponComponentRow(fake, 4, weapon, false) == &fake.row);
  CHECK(fake.row.row_icon == 0x16);
  CHECK(fake.row.unselectable == 1);
}

TEST_CASE("Weapon component rows refuse stale, foreign and wrong-kind handles",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  const auto weapon = AddSampleWeapon(fake);
  auto other = MakeInventory();
  const auto foreign = Required(other.Deliver(Weapon()));
  const auto blade = fake.Handle(items::InventoryTable::kBlade);
  CHECK(fw::CreateWeaponComponentRow(fake, 1, foreign, false) == nullptr);
  CHECK(fw::CreateWeaponComponentRow(fake, 1, blade, false) == nullptr);
  CHECK(fw::CreateWeaponComponentRow(fake, 0, weapon, false) == nullptr);
  RequireOk(fake.inventory.Remove(weapon));
  const auto replacement = AddSampleWeapon(fake);
  CHECK(replacement.slot == weapon.slot);
  CHECK(fw::CreateWeaponComponentRow(fake, 1, weapon, false) == nullptr);
  CHECK(fake.refusals == std::vector<std::string>{
                             "weapon component row: no such weapon",
                             "weapon component row: no such weapon",
                             "weapon component row: a gem slot past the weapon",
                             "weapon component row: no such weapon"});
  CHECK(fake.placements.empty());
}

TEST_CASE("Weapon component rows return no row the menu refused",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  const auto weapon = AddSampleWeapon(fake);
  fake.refuse_rows = true;
  CHECK(fw::CreateWeaponComponentRow(fake, 1, weapon, true) == nullptr);
  CHECK(fake.placements ==
        std::vector<std::string>{"Deactivate(11)", "Place(11,162,34,158,0)"});
}

items::ItemHandle AddSampleShield(FakeRows& fake) {
  return Required(fake.inventory.Deliver(Shield()));
}

TEST_CASE("Shield gem rows place the shield's gem slots",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  const auto shield = AddSampleShield(fake);
  CHECK(fw::CreateShieldGemRow(fake, 1, shield, false) == &fake.row);
  CHECK(fw::CreateShieldGemRow(fake, 2, shield, true) == &fake.row);
  CHECK(fake.row.state == fw::RowState::kSlideX);
  CHECK(fake.row.target0 == 169);
  CHECK(fw::CreateShieldGemRow(fake, 3, shield, false) == nullptr);
  CHECK(fake.placements ==
        std::vector<std::string>{"Deactivate(11)", "Place(11,169,34,151,0)",
                                 "Deactivate(12)", "Place(12,169,50,151,0)",
                                 "Deactivate(13)"});
  REQUIRE(fake.labels.size() == 2);
  CHECK(fake.labels[0].second == "text.gem.item-262");
  CHECK(fake.labels[1].second == "text.equipment.none");
}

TEST_CASE("Shield gem rows style filled and empty gem slots",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  const auto shield = AddSampleShield(fake);
  REQUIRE(fw::CreateShieldGemRow(fake, 1, shield, false) == &fake.row);
  CHECK(fake.row.row_icon == 0x16);
  CHECK(fake.row.unselectable == 0);
  REQUIRE(fw::CreateShieldGemRow(fake, 2, shield, true) == &fake.row);
  CHECK(fake.row.row_icon == 0x16);
  CHECK(fake.row.unselectable == 1);
}

TEST_CASE("Shield gem rows refuse stale, foreign and wrong-kind handles",
          "[menu][menu-rows-details]") {
  FakeRows fake;
  const auto shield = AddSampleShield(fake);
  auto other = MakeInventory();
  const auto foreign = Required(other.Deliver(Shield()));
  const auto gem = fake.Handle(items::InventoryTable::kGem);
  CHECK(fw::CreateShieldGemRow(fake, 0, shield, false) == nullptr);
  CHECK(fw::CreateShieldGemRow(fake, 1, foreign, false) == nullptr);
  CHECK(fw::CreateShieldGemRow(fake, 1, gem, false) == nullptr);
  RequireOk(fake.inventory.Remove(shield));
  const auto replacement = AddSampleShield(fake);
  CHECK(replacement.slot == shield.slot);
  CHECK(fw::CreateShieldGemRow(fake, 1, shield, false) == nullptr);
  CHECK(fake.refusals ==
        std::vector<std::string>{"shield gem row: a gem slot past the shield",
                                 "shield gem row: no such shield",
                                 "shield gem row: no such shield",
                                 "shield gem row: no such shield"});
  CHECK(fake.placements.empty());
}

// ---------------------------------------------------------------- text load

TEST_CASE("Item text loads start and poll the read",
          "[menu][menu-rows-details]") {
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::OpenShared(R"(Native\data)"));
  const auto* store = content::DataStore::Get();
  fw::ItemTextLoadState state;
  REQUIRE(fw::LoadItemText(state, store));
  CHECK(state.Ready(store));
  CHECK_FALSE(state.Ready(nullptr));
  REQUIRE(fw::LoadItemText(state, store));
  CHECK(state.Ready(store));
}

TEST_CASE("Item text polls with no queued read are refused",
          "[menu][menu-rows-details]") {
  fw::ItemTextLoadState state{MenuCatalog()};
  CHECK_FALSE(fw::LoadItemText(state, nullptr));
  CHECK_FALSE(state.owner);
}

TEST_CASE("Item text unloads wait for a pending read",
          "[menu][menu-rows-details]") {
  fw::ItemTextLoadState state{MenuCatalog()};
  const auto owner = state.owner;
  fw::UnloadItemTextWhenReady(state);
  CHECK_FALSE(state.owner);
  CHECK(owner->Find("gem.item-262").has_value());
  fw::UnloadItemTextWhenReady(state);
  CHECK_FALSE(state.owner);
}

TEST_CASE("Item text unloads free an idle block", "[menu][menu-rows-details]") {
  content::DataStore::ScopedOverride restore;
  REQUIRE(content::DataStore::OpenShared(R"(Native\data)"));
  REQUIRE(fw::LoadLiveItemText(1));
  CHECK(fw::LiveItemTextReady());
  CHECK_FALSE(fw::LoadLiveItemText(0));
  fw::AdvanceItemMenuEntrance();
  CHECK_FALSE(fw::LoadLiveItemText(0));
  CHECK_FALSE(fw::LoadLiveItemText(0));
  fw::AdvanceItemMenuEntrance();
  CHECK(fw::LoadLiveItemText(0));
  fw::EndProgramState(fw::MenuProgram::kMainMenu);
  CHECK_FALSE(fw::LiveItemTextBound());
  CHECK_FALSE(fw::LiveItemTextReady());
}

// ---------------------------------------------------------------- live rows

TEST_CASE("Live item rows refuse a null record", "[menu][menu-rows-details]") {
  fw::LiveItemRowsHost host;
  const ShownItemsRestore restore;
  fw::SessionShownItems().Clear();
  const auto result = host.DetailRow({});
  REQUIRE_FALSE(result);
  CHECK(result.error().contains("inventory"));
}

TEST_CASE("Live gem rows point into the loaded text block",
          "[menu][menu-rows-details]") {
  auto inventory = MakeInventory();
  const auto gem = Required(inventory.Add(Gem()));
  fw::LiveItemRowsHost host(inventory);
  const auto row = Required(host.DetailRow(gem));
  CHECK(row.name_id == "text.gem.item-262");
  CHECK(row.help_id == "text.gem.item-262.help");
  CHECK(row.row_type == 0x58000000);
  CHECK(row.description.empty());
}

void CheckWideRowAttributes(const items::WeaponLoadout& loadout) {
  CHECK(loadout.blade.strength == 350);
  CHECK(loadout.blade.agility == 70000);
  CHECK(loadout.attributes.current_strength == 280);
  CHECK(loadout.attributes.current_intelligence == -387);
  CHECK(loadout.attributes.current_agility == 10009);
}

TEST_CASE("Native item row loadouts retain wide signed attributes and identity",
          "[menu][menu-rows-details]") {
  auto inventory = MakeInventory();
  auto source = Weapon();
  source.blade.attributes = {350, -500, 70000};
  source.grip.attributes = {-75, 125, -60000};
  if (source.gems.empty()) FAIL("fixture has no gem socket");
  auto& gem = source.gems.front();
  if (!gem) FAIL("fixture has no native gem");
  gem->attributes = {5, -12, 9};
  const auto first = Required(inventory.Deliver(source));
  const auto second = Required(inventory.Deliver(source));
  fw::LiveItemRowsHost host(inventory);
  const auto loadout = host.InventoryWeaponLoadout(second);
  if (!loadout) FAIL("missing native weapon loadout");
  CHECK(loadout->inventory_item == second);
  CHECK(loadout->inventory_item != first);
  CheckWideRowAttributes(*loadout);
}

TEST_CASE("Live item row hosts follow explicit shown-owner changes",
          "[menu][menu-rows-details]") {
  auto first = MakeInventory();
  auto next = MakeInventory(items::kStoragePolicy);
  const auto first_weapon = Required(first.Deliver(Weapon()));
  const auto next_weapon = Required(next.Deliver(Weapon()));
  const ShownItemsRestore restore;
  fw::SessionShownItems().Show(first);
  fw::LiveItemRowsHost host;
  CHECK(host.Inventory() == &first);
  fw::SessionShownItems().Show(next);
  CHECK_FALSE(fw::SessionShownItems().Shows(first));
  CHECK(host.Inventory() == &next);
  VS::test_support::ChannelWarnings warnings{"menu.framework"};
  CHECK_FALSE(host.InventoryWeaponLoadout(first_weapon).has_value());
  const auto loadout = host.InventoryWeaponLoadout(next_weapon);
  if (!loadout) FAIL("missing newly shown weapon");
  CHECK(loadout->inventory_item == next_weapon);
  fw::SessionShownItems().Clear();
  CHECK_FALSE(host.InventoryWeaponLoadout(next_weapon).has_value());
  CHECK(warnings.messages.size() == 2);
}

TEST_CASE("Live row formatting uses an explicit model instead of shown items",
          "[menu][menu-rows-details]") {
  FakeRows text;
  const auto weapon = AddSampleWeapon(text);
  auto other = MakeInventory(items::kStoragePolicy);
  Required(other.Deliver(Weapon()));
  const ShownItemsRestore restore;
  fw::SessionShownItems().Show(other);
  VS::test_support::ChannelWarnings warnings{"menu.framework"};
  fw::LiveItemRowsHost host(text.inventory);
  const auto row = Required(host.DetailRow(weapon));
  const auto* current = text.inventory.Weapon(weapon);
  if (current == nullptr) FAIL("missing current weapon");
  CHECK(row.name.data() == current->name.data());
  CHECK(row.detail.line == content::kWeaponLine);
  CHECK(row.row_type == 0x04030000);
  CHECK(warnings.messages.empty());
}

void CheckRenamedWeapon(FakeRows& text, items::ItemHandle weapon,
                        const TextRef& name_ref) {
  auto name = Weapon().name;
  name[0] = 0x44;
  RequireOk(text.inventory.Rename(weapon, name));
  AddSampleWeapon(text);
  const auto* current = text.inventory.Weapon(weapon);
  if (current == nullptr) FAIL("missing renamed weapon");
  fw::LiveItemRowsHost host(text.inventory);
  const auto resolved = host.TextBytes(name_ref);
  REQUIRE_FALSE(resolved.empty());
  CHECK(resolved.data() ==
        reinterpret_cast<const std::uint8_t*>(current->name.data()));
  CHECK(resolved[0] == 0x44);
}

TEST_CASE("Weapon name references resolve the current model-owned name",
          "[menu][menu-rows-details]") {
  FakeRows text;
  const auto weapon = AddSampleWeapon(text);
  const auto row = fw::FormatInventoryWeaponRow(text, weapon, text.buffer);
  if (!row.name) FAIL("missing weapon name reference");
  CheckRenamedWeapon(text, weapon, *row.name);
  fw::LiveItemRowsHost host(text.inventory);
  auto foreign = text.inventory;
  VS::test_support::ChannelWarnings warnings{"menu.framework"};
  CHECK(fw::LiveItemRowsHost(foreign).TextBytes(*row.name).empty());
  RequireOk(text.inventory.Remove(weapon));
  CHECK(host.TextBytes(*row.name).empty());
  CHECK(warnings.messages ==
        std::vector<std::string>{"item rows: no such weapon for its name",
                                 "item rows: no such weapon for its name"});
}

TEST_CASE("Live item text unloads with no block report it freed",
          "[menu][menu-rows-details]") {
  CHECK(fw::UnloadLiveItemTextWhenReady() == 1);
  CHECK_FALSE(fw::LiveItemTextBound());
  CHECK(fw::UnloadLiveItemTextWhenReady() == 1);
}

TEST_CASE("Live item row statics reset the hand table",
          "[menu][menu-rows-details]") {
  const fw::WeaponHandTable saved_hands = fw::BladeCategoryHands();
  fw::BladeCategoryHands()[0] = 9;
  fw::EndProgramState(fw::MenuProgram::kMainMenu);
  CHECK(fw::BladeCategoryHands() ==
        fw::WeaponHandTable{0, 0, 1, 0, 1, 0, 1, 1, 1, 0});
  CHECK_FALSE(fw::LiveItemTextBound());
  fw::BladeCategoryHands() = saved_hands;
}

// ---------------------------------------------------------------- details

using Stats = std::array<std::int16_t, fw::kEquipmentStatCount>;
using Primary = std::array<std::int32_t, fw::kPrimaryStatCount>;
using RangeRisk = std::array<std::uint8_t, fw::kRangeRiskBytes>;
using Comparison = std::array<std::int32_t, fw::kComparisonStatCount>;

constexpr std::uint32_t kGray = fw::kStatTextGray;
constexpr std::uint32_t kDim = fw::kStatTextDim;
constexpr std::uint32_t kGain = fw::kStatTextGain;
constexpr int kStatSlot = fw::detail_layer::kStatPage;
constexpr std::size_t kLinesPerStat = 29;
constexpr int kPanelSlot = fw::detail_layer::kPrimaryPanel;
const TextRef kNoGems{.help_id = "text.equipment.no-gems"};
// The shape of vs_mainMenu_rowAnimationSteps: a slide's offset by step.
constexpr std::array<std::uint8_t, 16> kSlideSteps{
    0, 1, 2, 4, 8, 16, 24, 32, 48, 64, 80, 96, 112, 128, 144, 160,
};

constexpr std::uint32_t Xy(int x, int y) { return fw::PackXy(x, y); }

std::string TextCall(const char* text, std::uint32_t xy, std::uint32_t color,
                     int slot) {
  return Call(std::string("Text:") + (text == nullptr ? "(null)" : text),
              {xy, color, slot});
}

struct StatDigit {
  VS::Render::NumericSprite sprite;
  std::uint32_t color;
  int layer;
};

std::string SmallStatDigits(std::span<const StatDigit> submitted, int row,
                            int left, int right) {
  constexpr unsigned kSmallDigitTextureStride = 6;
  std::vector<std::pair<int, char>> digits;
  for (const auto& digit : submitted) {
    const auto position = digit.sprite.geometry.packed_position;
    const auto x = static_cast<std::int16_t>(position);
    const auto y = static_cast<std::int16_t>(position >> 16);
    if (y != row || x < left || x >= right) continue;
    const auto texture = digit.sprite.uv;
    REQUIRE(texture % kSmallDigitTextureStride == 0);
    digits.emplace_back(
        x, static_cast<char>('0' + texture / kSmallDigitTextureStride));
  }
  std::ranges::sort(digits);
  std::string text;
  for (const auto& [position, digit] : digits) {
    static_cast<void>(position);
    text += digit;
  }
  return text;
}

bool SmallStatsFitColumns(std::span<const StatDigit> digits) {
  return std::ranges::all_of(digits, [](const auto& digit) {
    const auto x =
        static_cast<std::int16_t>(digit.sprite.geometry.packed_position);
    const auto width =
        static_cast<std::uint16_t>(digit.sprite.geometry.packed_size);
    return digit.layer == kPanelSlot &&
           ((x >= 180 && x + width <= 244) || (x >= 244 && x + width <= 308));
  });
}

// The rows, equipment, actors, input and draws the details reach; every call
// lands in the fake's logs.
class FakeDetails final : public fw::EquipmentDetailsHost {
 public:
  void Refuse(std::string_view what) override { refusals.emplace_back(what); }
  fw::ItemRowsHost& Rows() override { return rows; }
  std::optional<items::WeaponLoadout> EquippedWeapon(
      items::ItemHandle weapon) override {
    calls.emplace_back("EquippedWeapon()");
    equipment_requests.push_back(weapon);
    return equipped_weapon;
  }
  std::optional<items::ShieldLoadout> EquippedShield(
      items::ItemHandle shield) override {
    calls.emplace_back("EquippedShield()");
    equipment_requests.push_back(shield);
    return equipped_shield;
  }
  std::optional<items::ArmorLoadout> EquippedArmor(
      items::ItemHandle armor) override {
    equipment_requests.push_back(armor);
    const auto* item = rows.inventory.Armor(armor);
    if (item == nullptr) return std::nullopt;
    calls.push_back(Call("EquippedArmor", {item->worn_limb - 1}));
    return armor_loadout;
  }
  std::optional<items::ArmorLoadout> InventoryArmorLoadout(
      items::ItemHandle armor) override {
    calls.emplace_back("InventoryArmor()");
    if (!rows.bound || rows.inventory.Armor(armor) == nullptr ||
        !armor_loadout) {
      return std::nullopt;
    }
    auto loadout = *armor_loadout;
    loadout.inventory_item = armor;
    return loadout;
  }
  std::optional<fw::ActorComparisonStats> ActorStats(int actor) override {
    calls.push_back(Call("ActorStats", {actor}));
    if (actor < 0 || static_cast<std::size_t>(actor) >= actors.size()) {
      return std::nullopt;
    }
    return actors[static_cast<std::size_t>(actor)];
  }
  fw::Buttons Input() override { return input; }
  std::span<const std::uint8_t> RowAnimationSteps() override { return steps; }
  void PlaySound(fw::MenuSound sound) override {
    calls.push_back(Call("Sound", {static_cast<int>(sound)}));
  }
  void PlayPageSound() override { calls.emplace_back("PageSound()"); }
  void SetRowSelected(int row, bool selected) override {
    calls.push_back(Call("RowSelected", {row, selected ? 1 : 0}));
  }
  void SetInformationMessage(TextRef text) override {
    messages.push_back(text);
  }
  int DrawCursor(std::uint32_t step, std::uint32_t position) override {
    calls.push_back(Call("Cursor", {step, position}));
    return static_cast<int>(step) + 1;
  }
  bool DrawLines(int slot,
                 std::span<const VS::Render::DrawPolygon> row) override {
    if (slot != kStatSlot || refuse_lines) return false;
    lines.insert(lines.end(), row.begin(), row.end());
    return true;
  }
  bool DrawDigit(int slot, const VS::Render::NumericSprite& sprite,
                 std::uint32_t color) override {
    digits.push_back({sprite, color, slot});
    return true;
  }
  std::uint32_t DrawComparedInteger(int value, std::uint32_t xy, int threshold,
                                    int slot) override {
    draws.push_back(Call("Compared", {value, xy, threshold, slot}));
    return xy + 8;
  }
  void DrawColoredInteger(int value, std::uint32_t xy, std::uint32_t color,
                          int slot) override {
    draws.push_back(Call("Colored", {value, xy, color, slot}));
  }
  void DrawNeutralInteger(int value, std::uint32_t xy, int slot) override {
    draws.push_back(Call("Neutral", {value, xy, slot}));
  }
  void DrawCompactText(const char* text, std::uint32_t xy, std::uint32_t color,
                       int slot) override {
    draws.push_back(TextCall(text, xy, color, slot));
  }
  std::uint32_t DrawRightAlignedInteger(int font, std::uint32_t xy, int value,
                                        int slot) override {
    draws.push_back(Call("Right", {font, xy, value, slot}));
    return xy - 6;
  }
  void DrawStatGauge(int color, int fill_width, std::uint32_t xy,
                     int slot) override {
    draws.push_back(Call("Gauge", {color, fill_width, xy, slot}));
  }
  void DrawButtonPromptBackground(int x, int y, int w, int h) override {
    draws.push_back(Call("Prompt", {x, y, w, h}));
  }
  void DrawButtonIcon(fw::ButtonIcon button, int x, int y, int slot) override {
    draws.push_back(Call("Icon", {std::to_underlying(button), x, y, slot}));
  }
  void SetFontStyle(int palette_offset) override {
    styles.push_back(palette_offset);
  }
  int DrawGlyph(std::uint8_t glyph, int x, int y, int slot) override {
    glyphs.push_back(Call("Glyph", {glyph, x, y, slot}));
    return x + 1;
  }

  FakeRows rows;
  std::optional<items::WeaponLoadout> equipped_weapon;
  std::optional<items::ShieldLoadout> equipped_shield;
  std::optional<items::ArmorLoadout> armor_loadout;
  std::vector<items::ItemHandle> equipment_requests;
  std::vector<fw::ActorComparisonStats> actors;
  fw::Buttons input;
  std::vector<std::uint8_t> steps{kSlideSteps.begin(), kSlideSteps.end()};
  bool refuse_lines = false;
  std::vector<VS::Render::DrawPolygon> lines;
  std::vector<StatDigit> digits;
  std::vector<std::string> calls;
  std::vector<std::string> draws;
  std::vector<std::string> glyphs;
  std::vector<int> styles;
  std::vector<TextRef> messages;
  std::vector<std::string> refusals;
};

// A detail screen over the fakes.
struct Details {
  FakeDetails host;
  fw::EquipmentDetailsState state;
  fw::EquipmentDetailsDisplay display;
  fw::EquipmentDetailsContext ctx{
      .state = state, .display = display, .host = host};
};

std::vector<std::int16_t> StatRange(const fw::EquipmentDetailsState& state,
                                    std::size_t first, std::size_t count) {
  const auto stats = std::span(state.stats).subspan(first, count);
  return {stats.begin(), stats.end()};
}

// The shown current DP, max DP, current PP and max PP.
fw::DpPpValues DpPp(const fw::EquipmentDetailsDisplay& display) {
  return {display.current_dp, display.max_dp, display.current_pp,
          display.max_pp};
}

items::LoadoutAttributes Attributes(std::array<std::int32_t, 6> values) {
  return {.current_strength = values[0],
          .base_strength = values[1],
          .current_intelligence = values[2],
          .base_intelligence = values[3],
          .current_agility = values[4],
          .base_agility = values[5]};
}

// A weapon loadout with every stat the details copy set.
items::WeaponLoadout StatWeapon() {
  items::WeaponLoadout weapon = SampleWeapon();
  weapon.grip.types = {1, 2, 3, 4};
  weapon.damage_type = 2;
  weapon.current_dp = 250;
  weapon.max_dp = 1000;
  weapon.current_pp = 7;
  weapon.max_pp = 20;
  weapon.attributes = Attributes({11, 21, 12, 22, 13, 23});
  weapon.range.range = 5;
  weapon.risk = 9;
  return weapon;
}

items::ShieldLoadout StatShield() {
  items::ShieldLoadout shield = SampleShield();
  shield.types = {5, 6, 7, 8};
  shield.current_dp = 120;
  shield.max_dp = 200;
  shield.current_pp = 3;
  shield.max_pp = 4;
  shield.attributes = Attributes({1, 2, 3, 4, 5, 6});
  return shield;
}

items::ArmorLoadout StatArmor(std::uint8_t category) {
  items::ArmorLoadout armor;
  armor.armor.category = category;
  armor.current_dp = 500;
  armor.max_dp = 800;
  armor.attributes = Attributes({4, 1, 5, 2, 6, 3});
  armor.types = {1, 2, 3, 4};
  armor.class_affinity = RankedTotals();
  return armor;
}

// Inventory armour 1 shown on the detail screen, the cursor on the item.
void ShowArmor(Details& details) {
  Required(details.host.rows.inventory.Add(Armor()));
  details.state.subtype = fw::equipment_subtype::kArmor;
  details.state.item = 1;
  details.state.selected = fw::kFirstDetailElement;
}

// One detail frame's calls: `before`, the component rows' deselection, then
// `after`.
std::vector<std::string> DetailFrame(std::vector<std::string> before,
                                     const std::vector<std::string>& after) {
  for (int row = 11; row <= 15; ++row) {
    before.push_back(Call("RowSelected", {row, 0}));
  }
  before.insert(before.end(), after.begin(), after.end());
  return before;
}

std::string ReachableElements(fw::EquipmentDetailsContext& ctx) {
  std::string marks;
  for (int element = 0; element < static_cast<int>(fw::kStatusViewElementCount);
       ++element) {
    marks += fw::IsItemDetailElementReachable(ctx, element) ? 'T' : 'F';
  }
  return marks;
}

TEST_CASE("Equipment stats reset the stats", "[menu][menu-rows-details]") {
  fw::EquipmentDetailsState state;
  fw::EquipmentDetailsDisplay display;
  state.stats.fill(5);
  state.range_risk.fill(4);
  display.max_dp = 9;
  fw::ResetEquipmentStats(state, display);
  CHECK(state.stats == Stats{});
  CHECK(state.primary == Primary{0, 0, 0, 1, 0, 0, 0, 1});
  // The original leaves the comparison half of the range data (C48.c:973).
  CHECK(state.range_risk == RangeRisk{0, 0, 0, 0, 4, 4, 4, 4});
  CHECK(display.max_dp == 0);
}

TEST_CASE("Equipment stat setters set the primary, range and DP/PP stats",
          "[menu][menu-rows-details]") {
  fw::EquipmentDetailsState state;
  state.range_risk.fill(4);
  fw::SetPrimaryStats(state, {11, 12, 13, 1});
  CHECK(state.primary == Primary{11, 12, 13, 1, 11, 12, 13, 1});
  fw::SetRangeAndRisk(state, {300, 5, 9, 1});
  CHECK(state.range_risk == RangeRisk{44, 5, 9, 1, 4, 4, 4, 4});
  fw::EquipmentDetailsDisplay display;
  fw::SetDpPp(display, {250, 1000, 7, 20});
  CHECK(DpPp(display) == fw::DpPpValues{3, 10, 7, 20});
  fw::ResetItemDetailCursor(state);
  CHECK(state.selected == 9);
}

TEST_CASE("Stat pages cycle to the next enabled page",
          "[menu][menu-rows-details]") {
  fw::EquipmentDetailsState state;
  state.enabled_pages = fw::stat_page::kAllEnabled;
  CHECK(fw::NextEnabledStatPage(state, 0) == 1);
  CHECK(fw::NextEnabledStatPage(state, 2) == 0);
  CHECK(fw::NextEnabledStatPage(state, 3) == 0);
  state.enabled_pages = fw::stat_page::kTypeEnabled;
  CHECK(fw::NextEnabledStatPage(state, 2) == 2);
  state.enabled_pages = 8;
  CHECK(fw::NextEnabledStatPage(state, 0) == 3);
  state.enabled_pages = 0;
  CHECK(fw::NextEnabledStatPage(state, 1) == std::nullopt);
}

TEST_CASE("Enabling stat pages leaves a page that is not enabled",
          "[menu][menu-rows-details]") {
  Details d;
  d.state.page = fw::stat_page::kType;
  fw::SetEnabledStatPages(d.ctx, 3);
  CHECK(d.state.enabled_pages == 3);
  CHECK(d.state.page == fw::stat_page::kClass);
  d.state.page = fw::stat_page::kType;
  fw::SetEnabledStatPages(d.ctx, fw::stat_page::kTypeEnabled);
  CHECK(d.state.page == fw::stat_page::kType);
  fw::SetEnabledStatPages(d.ctx, 0);
  CHECK(d.state.enabled_pages == 0);
  CHECK(d.state.page == fw::stat_page::kType);
  CHECK(d.host.refusals ==
        std::vector<std::string>{"stat pages with none enabled"});
}

TEST_CASE("Stat bar coordinates shift by the scanline",
          "[menu][menu-rows-details]") {
  CHECK(fw::OffsetStatBarCoordinate(10, 5, 97) == 102);
  CHECK(fw::OffsetStatBarCoordinate(0, 200, 97) == 65433);
}

// ---------------------------------------------------------------- setters

// Inventory weapon 1 with StatWeapon's loadout, set from the affinity page.
void ShowWeaponStats(Details& details) {
  AddSampleWeapon(details.host.rows);
  details.host.rows.weapon_loadout = StatWeapon();
  details.state.page = fw::stat_page::kAffinity;
  fw::SetWeaponStats(details.ctx, 1);
}

TEST_CASE("Weapon stats copy the inventory weapon's loadout",
          "[menu][menu-rows-details]") {
  Details d;
  ShowWeaponStats(d);
  CHECK(d.state.stats[9] == 60);
  CHECK(d.state.stats[26] == 25);
  CHECK(StatRange(d.state, 32, 5) == std::vector<std::int16_t>{1, 2, 3, 4, 2});
  CHECK(DpPp(d.display) == fw::DpPpValues{3, 10, 7, 20});
  CHECK(d.state.primary == Primary{11, 12, 13, 1, 21, 22, 23, 1});
  CHECK(d.state.range_risk == RangeRisk{5, 9, 0, 1, 0, 0, 0, 0});
}

TEST_CASE("Weapon stats show every page of the inventory weapon",
          "[menu][menu-rows-details]") {
  Details d;
  ShowWeaponStats(d);
  CHECK(d.state.subtype == fw::equipment_subtype::kWeapon);
  CHECK(d.state.item == 1);
  CHECK(d.state.enabled_pages == fw::stat_page::kAllEnabled);
  CHECK(d.state.page == fw::stat_page::kAffinity);
  CHECK(d.host.calls.empty());
  CHECK(d.host.refusals.empty());
}

TEST_CASE("Weapon stats read an equipped weapon from Ashley",
          "[menu][menu-rows-details]") {
  Details d;
  const auto weapon = AddSampleWeapon(d.host.rows);
  RequireOk(d.host.rows.inventory.SetEquipped(weapon, true));
  d.host.equipped_weapon = StatWeapon();
  d.host.equipped_weapon->inventory_item = weapon;
  fw::SetWeaponStats(d.ctx, 1);
  CHECK(d.host.calls == std::vector<std::string>{"EquippedWeapon()"});
  CHECK(d.state.primary == Primary{11, 12, 13, 1, 21, 22, 23, 1});
  d.state.stats[0] = 5;
  fw::SetWeaponStats(d.ctx, 0);
  CHECK(d.state.stats == Stats{});
  CHECK(d.state.primary == Primary{0, 0, 0, 1, 0, 0, 0, 1});
  CHECK(d.state.range_risk == RangeRisk{0, 0, 0, 1, 0, 0, 0, 0});
  CHECK(d.state.item == 0);
  CHECK(d.host.refusals.empty());
}

TEST_CASE("Weapon stats refuse a missing weapon or loadout",
          "[menu][menu-rows-details]") {
  Details d;
  const auto weapon = AddSampleWeapon(d.host.rows);
  RequireOk(d.host.rows.inventory.SetEquipped(weapon, true));
  fw::SetWeaponStats(d.ctx, 1);
  fw::SetWeaponStats(d.ctx, 2);
  CHECK(d.host.refusals ==
        std::vector<std::string>{"weapon stats without the weapon's loadout",
                                 "weapon stats of a weapon past the table"});
  CHECK(d.state.primary == Primary{0, 0, 0, 1, 0, 0, 0, 1});
  CHECK(d.state.range_risk == RangeRisk{0, 0, 0, 1, 0, 0, 0, 0});
  CHECK(d.state.subtype == fw::equipment_subtype::kWeapon);
  CHECK(d.state.item == 2);
}

TEST_CASE("Weapon stats require the actor loadout's exact native instance",
          "[menu][menu-rows-details]") {
  Details d;
  const auto first = AddSampleWeapon(d.host.rows);
  const auto selected = AddSampleWeapon(d.host.rows);
  RequireOk(d.host.rows.inventory.SetEquipped(selected, true));
  d.host.equipped_weapon = StatWeapon();
  d.host.equipped_weapon->inventory_item = first;
  fw::SetWeaponStats(d.ctx, 2);
  CHECK(d.host.equipment_requests == std::vector<items::ItemHandle>{selected});
  CHECK(d.state.primary == Primary{0, 0, 0, 1, 0, 0, 0, 1});
  CHECK(d.host.refusals ==
        std::vector<std::string>{"weapon stats without the weapon's loadout"});
}

TEST_CASE("Weapon stats refuse an actor loadout from the replaced owner",
          "[menu][menu-rows-details]") {
  Details d;
  const auto weapon = AddSampleWeapon(d.host.rows);
  RequireOk(d.host.rows.inventory.SetEquipped(weapon, true));
  d.host.equipped_weapon = StatWeapon();
  d.host.equipped_weapon->inventory_item = weapon;
  const auto copied = d.host.rows.inventory;
  d.host.rows.inventory = copied;
  const auto replacement = d.host.rows.Handle(items::InventoryTable::kWeapon);
  fw::SetWeaponStats(d.ctx, 1);
  CHECK(d.host.equipment_requests ==
        std::vector<items::ItemHandle>{replacement});
  CHECK(replacement != weapon);
  CHECK(d.state.primary == Primary{0, 0, 0, 1, 0, 0, 0, 1});
  CHECK(d.host.refusals ==
        std::vector<std::string>{"weapon stats without the weapon's loadout"});
}

// Inventory shield 1 with StatShield's loadout over a stale range.
void ShowShieldStats(Details& details) {
  AddSampleShield(details.host.rows);
  details.host.rows.shield_loadout = StatShield();
  details.state.range_risk[0] = 9;
  fw::SetShieldStats(details.ctx, 1);
}

TEST_CASE("Shield stats copy the shield's loadout",
          "[menu][menu-rows-details]") {
  Details d;
  ShowShieldStats(d);
  CHECK(d.state.stats[9] == 60);
  CHECK(StatRange(d.state, 32, 5) == std::vector<std::int16_t>{5, 6, 7, 8, 0});
  CHECK(DpPp(d.display) == fw::DpPpValues{2, 2, 3, 4});
  CHECK(d.state.primary == Primary{1, 3, 5, 1, 2, 4, 6, 1});
  CHECK(d.state.range_risk == RangeRisk{});
}

TEST_CASE("Shield stats show every page of the inventory shield",
          "[menu][menu-rows-details]") {
  Details d;
  ShowShieldStats(d);
  CHECK(d.state.subtype == fw::equipment_subtype::kShield);
  CHECK(d.state.item == 1);
  CHECK(d.state.enabled_pages == fw::stat_page::kAllEnabled);
  CHECK(d.host.calls.empty());
  CHECK(d.host.refusals.empty());
}

TEST_CASE("Shield stats read an equipped shield and refuse missing ones",
          "[menu][menu-rows-details]") {
  Details d;
  const auto shield = AddSampleShield(d.host.rows);
  RequireOk(d.host.rows.inventory.SetEquipped(shield, true));
  fw::SetShieldStats(d.ctx, 1);
  d.host.equipped_shield = StatShield();
  d.host.equipped_shield->inventory_item = shield;
  fw::SetShieldStats(d.ctx, 1);
  CHECK(d.state.primary == Primary{1, 3, 5, 1, 2, 4, 6, 1});
  fw::SetShieldStats(d.ctx, 3);
  CHECK(d.host.calls ==
        std::vector<std::string>{"EquippedShield()", "EquippedShield()"});
  CHECK(d.host.refusals ==
        std::vector<std::string>{"shield stats without the shield's loadout",
                                 "shield stats of a shield past the table"});
  CHECK(d.state.item == 3);
  CHECK(d.state.primary == Primary{0, 0, 0, 1, 0, 0, 0, 1});
}

TEST_CASE("Shield stats require the actor loadout's exact native instance",
          "[menu][menu-rows-details]") {
  Details d;
  const auto first = AddSampleShield(d.host.rows);
  const auto selected = AddSampleShield(d.host.rows);
  RequireOk(d.host.rows.inventory.SetEquipped(selected, true));
  d.host.equipped_shield = StatShield();
  d.host.equipped_shield->inventory_item = first;
  fw::SetShieldStats(d.ctx, 2);
  CHECK(d.host.equipment_requests == std::vector<items::ItemHandle>{selected});
  CHECK(d.state.primary == Primary{0, 0, 0, 1, 0, 0, 0, 1});
  CHECK(d.host.refusals ==
        std::vector<std::string>{"shield stats without the shield's loadout"});
}

// Inventory armour 1 for limb 2, whose equipped armour is StatArmor(2).
void ShowArmorStats(Details& details) {
  const auto armor = Required(details.host.rows.inventory.Add(Armor()));
  RequireOk(details.host.rows.inventory.Wear(armor, 2));
  details.host.armor_loadout = StatArmor(2);
  details.host.armor_loadout->inventory_item = armor;
  fw::SetArmorStats(details.ctx, 1);
}

TEST_CASE("Armor stats read the limb's equipped armour",
          "[menu][menu-rows-details]") {
  Details d;
  ShowArmorStats(d);
  CHECK(d.host.calls == std::vector<std::string>{"EquippedArmor(1)"});
  CHECK(d.state.stats[26] == 25);
  CHECK(StatRange(d.state, 32, 4) == std::vector<std::int16_t>{1, 2, 3, 4});
  CHECK(DpPp(d.display) == fw::DpPpValues{5, 8, 0, 0});
  CHECK(d.state.primary == Primary{4, 5, 6, 1, 1, 2, 3, 1});
}

TEST_CASE("Armor stats show every page of the armour",
          "[menu][menu-rows-details]") {
  Details d;
  ShowArmorStats(d);
  CHECK(d.state.subtype == fw::equipment_subtype::kArmor);
  CHECK(d.state.item == 1);
  CHECK(d.state.enabled_pages == fw::stat_page::kAllEnabled);
  CHECK(d.host.refusals.empty());
}

TEST_CASE("Armor stats require the worn loadout's exact native instance",
          "[menu][menu-rows-details]") {
  Details d;
  const auto first = Required(d.host.rows.inventory.Add(Armor()));
  const auto selected = Required(d.host.rows.inventory.Add(Armor()));
  RequireOk(d.host.rows.inventory.Wear(selected, 2));
  d.host.armor_loadout = StatArmor(2);
  d.host.armor_loadout->inventory_item = first;
  fw::SetArmorStats(d.ctx, 2);
  CHECK(d.host.equipment_requests == std::vector<items::ItemHandle>{selected});
  CHECK(d.host.calls == std::vector<std::string>{"EquippedArmor(1)"});
  CHECK(d.state.primary == Primary{0, 0, 0, 1, 0, 0, 0, 1});
  CHECK(d.host.refusals ==
        std::vector<std::string>{"armor stats without the armor's loadout"});
}

TEST_CASE("Accessory stats read the inventory loadout",
          "[menu][menu-rows-details]") {
  Details d;
  Required(d.host.rows.inventory.Add(
      items::ArmorItem{.definition = "accessory.item-225",
                       .category = 7,
                       .material = "material.none"}));
  d.host.armor_loadout = StatArmor(7);
  fw::SetArmorStats(d.ctx, 1);
  CHECK(d.host.calls == std::vector<std::string>{"InventoryArmor()"});
  CHECK(d.state.primary == Primary{4, 5, 6, 2, 1, 2, 3, 2});
  CHECK(d.state.subtype == fw::equipment_subtype::kAccessory);
  CHECK(d.host.refusals.empty());
}

TEST_CASE("Armor stats refuse a missing armour or loadout",
          "[menu][menu-rows-details]") {
  Details d;
  Required(d.host.rows.inventory.Add(Armor()));
  fw::SetArmorStats(d.ctx, 1);
  fw::SetArmorStats(d.ctx, 2);
  fw::SetArmorStats(d.ctx, 0);
  CHECK(d.host.refusals ==
        std::vector<std::string>{"armor stats without the armor's loadout",
                                 "armor stats of an armor past the table"});
  CHECK(d.host.calls == std::vector<std::string>{"InventoryArmor()"});
  CHECK(d.state.subtype == fw::equipment_subtype::kArmor);
  CHECK(d.state.item == 0);
}

// A blade with a class and an affinity for every stat row.
items::BladeItem StatBlade() {
  auto blade = Blade();
  blade.classes = {1, 2, 3, 4, 5, 6, 7, 8};
  blade.affinities = {-1, -2, -3, -4, -5, -6, -7, -8};
  blade.durability = {.dp = 150, .max_dp = 300, .pp = 4, .max_pp = 8};
  blade.attributes = {.strength = 300, .intelligence = -500, .agility = 70000};
  blade.range.range = 6;
  blade.cost = 12;
  return blade;
}

items::InventoryModel WideInventory() {
  constexpr std::uint16_t kSlot = 259;
  auto policy = items::kCarriedPolicy;
  policy.scope = "wide-menu";
  policy.capacities.fill(300);
  items::InventoryState state;
  items::WeaponItem weapon{
      .blade = kSlot, .grip = kSlot, .name = Weapon().name};
  weapon.gems[0] = kSlot;
  state.weapons.push_back({kSlot, weapon});
  state.blades.push_back({kSlot, StatBlade()});
  state.grips.push_back({kSlot, Grip()});
  state.gems.push_back({kSlot, Gem()});
  state.shields.push_back({kSlot, {.base = Shield().base}});
  state.armor.push_back({kSlot, Armor()});
  return Required(items::InventoryModel::FromState(MenuCatalog(), policy,
                                                   std::move(state)));
}

TEST_CASE("Equipment detail setters and cursor retain native high-slot tokens",
          "[menu][menu-rows-details]") {
  Details d;
  d.host.rows.inventory = WideInventory();
  d.host.armor_loadout = StatArmor(2);
  const std::array setters{fw::SetWeaponStats, fw::SetShieldStats,
                           fw::SetArmorStats,  fw::SetBladeStats,
                           fw::SetGripStats,   fw::SetGemStats};
  for (const auto set : setters) {
    set(d.ctx, 260);
    CHECK(d.state.item == 260);
    CHECK(d.host.refusals.empty());
  }
  d.state.selected = fw::kFirstDetailElement;
  fw::UpdateItemDetails(d.ctx);
  CHECK(d.display.previous_item == 260);
  REQUIRE(d.host.messages.size() == 1);
  CHECK(d.host.messages.front().help_id == "text.gem.item-262.help");
  CHECK(d.host.refusals.empty());
}

TEST_CASE("Native weapon and shield details preserve their high-slot selection",
          "[menu][menu-rows-details]") {
  Details d;
  d.host.rows.inventory = WideInventory();
  fw::SetWeaponStats(d.ctx, 260);
  CHECK(fw::SelectWeaponDetailRow(d.ctx, 1).value_or(TextRef{}).detail.line ==
        "text.equipment.line.weapon");
  CHECK(d.state.primary == Primary{300, -500, 70000, 1, 300, -500, 70000, 1});
  CHECK(d.state.item == 260);
  fw::SetShieldStats(d.ctx, 260);
  CHECK(fw::SelectShieldDetailRow(d.ctx, 0).value_or(TextRef{}).detail.line ==
        "text.equipment.line.armor");
  CHECK(d.state.item == 260);
  CHECK(d.host.refusals.empty());
  CHECK(d.host.rows.refusals.empty());
}

TEST_CASE("Equipment detail tokens outside uint16 do not wrap to another item",
          "[menu][menu-rows-details]") {
  Details d;
  AddSampleWeapon(d.host.rows);
  d.host.rows.weapon_loadout = StatWeapon();
  fw::SetWeaponStats(d.ctx, 65537);
  CHECK(d.state.item == 0);
  CHECK(d.state.primary == Primary{0, 0, 0, 1, 0, 0, 0, 1});
  fw::SetShieldStats(d.ctx, -1);
  CHECK(d.state.item == 0);
  fw::SetArmorStats(d.ctx, 65536);
  CHECK(d.state.item == 0);
  CHECK(d.host.refusals ==
        std::vector<std::string>{"weapon stats of a weapon past the table",
                                 "shield stats of a shield past the table",
                                 "armor stats of an armor past the table"});
}

// Inventory blade 1 set from the type page, whose stat 33 the copy keeps.
void ShowBladeStats(Details& details) {
  Required(details.host.rows.inventory.Add(StatBlade()));
  details.state.page = fw::stat_page::kType;
  details.state.stats[33] = 9;
  fw::SetBladeStats(details.ctx, 1);
}

TEST_CASE("Blade stats copy the blade's parts", "[menu][menu-rows-details]") {
  Details d;
  ShowBladeStats(d);
  CHECK(StatRange(d.state, 0, 16) == std::vector<std::int16_t>{1, 2, 3, 4, 5, 6,
                                                               7, 8, 1, 2, 3, 4,
                                                               5, 6, 7, 8});
  CHECK(StatRange(d.state, 16, 16) ==
        std::vector<std::int16_t>{-1, -2, -3, -4, -5, -6, -7, -8, -1, -2, -3,
                                  -4, -5, -6, -7, -8});
  CHECK(d.state.stats[33] == 9);
  CHECK(DpPp(d.display) == fw::DpPpValues{2, 3, 4, 8});
  CHECK(d.state.primary == Primary{300, -500, 70000, 1, 300, -500, 70000, 1});
  CHECK(d.state.range_risk == RangeRisk{6, 12, 0, 1, 0, 0, 0, 0});
}

TEST_CASE("Blade stats show the class and affinity pages",
          "[menu][menu-rows-details]") {
  Details d;
  ShowBladeStats(d);
  CHECK(d.state.subtype == fw::equipment_subtype::kBlade);
  CHECK(d.state.enabled_pages == 3);
  CHECK(d.state.page == fw::stat_page::kClass);
  CHECK(d.host.refusals.empty());
}

TEST_CASE("Grip stats copy the grip's types", "[menu][menu-rows-details]") {
  Details d;
  auto grip = Grip();
  grip.types = {1, -2, 3, 0};
  grip.attributes = {.strength = -400, .agility = 70000};
  Required(d.host.rows.inventory.Add(grip));
  fw::SetGripStats(d.ctx, 1);
  CHECK(StatRange(d.state, 32, 4) == std::vector<std::int16_t>{1, -2, 3, 0});
  CHECK(d.state.primary == Primary{-400, 0, 70000, 1, -400, 0, 70000, 1});
  CHECK(d.state.subtype == fw::equipment_subtype::kGrip);
  CHECK(d.state.enabled_pages == fw::stat_page::kTypeEnabled);
  CHECK(d.state.page == fw::stat_page::kType);
  CHECK(d.host.refusals.empty());
}

TEST_CASE("Gem stats copy the gem's classes and affinities",
          "[menu][menu-rows-details]") {
  Details d;
  auto gem = Gem();
  gem.classes = {2, 0, 0, 0, 0, 0, 0, 0};
  gem.affinities = {0, 3, 0, 0, 0, 0, 0, 0};
  gem.attributes = {.strength = -300, .intelligence = 400, .agility = 70000};
  Required(d.host.rows.inventory.Add(gem));
  d.state.page = fw::stat_page::kType;
  fw::SetGemStats(d.ctx, 1);
  const std::array<std::int16_t, 4> copied{
      d.state.stats[0], d.state.stats[8], d.state.stats[17], d.state.stats[25]};
  CHECK(copied == std::array<std::int16_t, 4>{2, 2, 3, 3});
  CHECK(d.state.primary == Primary{-300, 400, 70000, 1, -300, 400, 70000, 1});
  CHECK(d.state.subtype == fw::equipment_subtype::kGem);
  CHECK(d.state.enabled_pages == 3);
  CHECK(d.state.page == fw::stat_page::kClass);
  CHECK(d.host.refusals.empty());
}

TEST_CASE("Part stats refuse parts past their tables",
          "[menu][menu-rows-details]") {
  Details d;
  d.state.subtype = fw::equipment_subtype::kArmor;
  fw::SetBladeStats(d.ctx, 1);
  fw::SetGripStats(d.ctx, 1);
  fw::SetGemStats(d.ctx, 1);
  CHECK(d.host.refusals ==
        std::vector<std::string>{"blade stats of a blade past the table",
                                 "grip stats of a grip past the table",
                                 "gem stats of a gem past the table"});
  CHECK(d.state.subtype == fw::equipment_subtype::kArmor);
}

// ---------------------------------------------------------------- detail
// screen

TEST_CASE("Detail descriptions format the shown part",
          "[menu][menu-rows-details]") {
  Details d;
  AddSampleWeapon(d.host.rows);
  Required(d.host.rows.inventory.Add(Armor()));
  d.state.item = 1;
  CHECK(fw::BladeDetailDescription(d.ctx).value_or(TextRef{}).detail.line ==
        "text.equipment.line.weapon");
  CHECK(fw::GripDetailDescription(d.ctx).value_or(TextRef{}).detail.line ==
        "text.equipment.line.grip");
  CHECK(fw::ArmorDetailDescription(d.ctx).value_or(TextRef{}).detail.line ==
        "text.equipment.line.armor");
  CHECK(fw::GemDetailDescription(d.ctx).value_or(TextRef{}).help_id ==
        "text.gem.item-262.help");
  CHECK(d.host.refusals.empty());
}

TEST_CASE("Inspecting a named weapon part preserves the catalog help reference",
          "[menu-rows-details][named-equipment]") {
  Details d;
  BindNamedParts(d.host.rows);
  AddSampleWeapon(d.host.rows);
  d.state.item = 1;
  const auto blade = fw::SelectWeaponDetailRow(d.ctx, 1);
  if (!blade) FAIL("no blade description");
  CHECK(blade->help_id == "text.blade.help");
  CHECK(blade->detail.category == "text.equipment.type.dagger");
  CHECK(blade->detail.line == "text.equipment.line.weapon");
  const auto gem = fw::SelectWeaponDetailRow(d.ctx, 3);
  if (!gem) FAIL("no gem description");
  CHECK(gem->help_id == "");
  CHECK(gem->source == TextSource::kNone);
  CHECK(d.host.rows.refusals.empty());
}

TEST_CASE("Detail descriptions refuse parts past their tables",
          "[menu][menu-rows-details]") {
  Details d;
  d.state.item = 1;
  CHECK(fw::BladeDetailDescription(d.ctx) == std::nullopt);
  CHECK(fw::GripDetailDescription(d.ctx) == std::nullopt);
  CHECK(fw::ArmorDetailDescription(d.ctx) == std::nullopt);
  CHECK(fw::GemDetailDescription(d.ctx) == std::nullopt);
  CHECK(d.host.refusals == std::vector<std::string>{
                               "detail description of a blade past the table",
                               "detail description of a grip past the table",
                               "detail description of an armor past the table",
                               "detail description of a gem past the table"});
}

// Inventory weapon 1 and its loadout on the detail screen.
void ShowWeaponDetails(Details& details) {
  AddSampleWeapon(details.host.rows);
  details.host.rows.weapon_loadout = SampleWeapon();
  details.state.item = 1;
}

TEST_CASE("Weapon detail rows show the weapon and its blade",
          "[menu][menu-rows-details]") {
  Details d;
  ShowWeaponDetails(d);
  CHECK(fw::SelectWeaponDetailRow(d.ctx, 0).value_or(TextRef{}).detail.line ==
        "text.equipment.line.weapon");
  CHECK(fw::SelectWeaponDetailRow(d.ctx, 1).value_or(TextRef{}).detail.line ==
        "text.equipment.line.weapon");
  CHECK(d.state.subtype == fw::equipment_subtype::kWeapon);
  CHECK(d.state.enabled_pages == 3);
  CHECK(d.display.bars_target == 3);
  CHECK(d.host.calls ==
        std::vector<std::string>{"RowSelected(10,1)", "RowSelected(11,1)"});
  CHECK(d.host.refusals.empty());
}

TEST_CASE("Weapon detail rows show the grip's types and the gem's pages",
          "[menu][menu-rows-details]") {
  Details d;
  ShowWeaponDetails(d);
  d.display.bars_target = 3;
  CHECK(fw::SelectWeaponDetailRow(d.ctx, 2).value_or(TextRef{}).detail.line ==
        "text.equipment.line.grip");
  CHECK(d.state.enabled_pages == fw::stat_page::kTypeEnabled);
  CHECK(d.display.bars_target == 0);
  CHECK(fw::SelectWeaponDetailRow(d.ctx, 3).value_or(TextRef{}).help_id ==
        "text.gem.item-262.help");
  CHECK(d.state.enabled_pages == 3);
  CHECK(d.host.calls ==
        std::vector<std::string>{"RowSelected(12,1)", "RowSelected(13,1)"});
  CHECK(d.host.refusals.empty());
}

TEST_CASE("Weapon detail rows show no gems in empty slots",
          "[menu][menu-rows-details]") {
  Details d;
  ShowWeaponDetails(d);
  CHECK(fw::SelectWeaponDetailRow(d.ctx, 4) == kNoGems);
  CHECK(d.state.primary == Primary{0, 0, 0, 1, 0, 0, 0, 1});
  CHECK(fw::SelectWeaponDetailRow(d.ctx, 6) == kNoGems);
  CHECK(d.state.subtype == fw::equipment_subtype::kWeapon);
  CHECK(d.state.item == 1);
  CHECK(d.host.calls ==
        std::vector<std::string>{"RowSelected(14,1)", "RowSelected(16,1)"});
  CHECK(d.host.refusals.empty());
}

TEST_CASE("Weapon detail rows refuse missing and removed weapons",
          "[menu][menu-rows-details]") {
  Details d;
  const auto weapon = AddSampleWeapon(d.host.rows);
  d.state.item = 3;
  CHECK(fw::SelectWeaponDetailRow(d.ctx, 0) == kNoGems);
  CHECK(d.state.item == 3);
  d.state.item = 1;
  RequireOk(d.host.rows.inventory.Remove(weapon));
  CHECK(fw::SelectWeaponDetailRow(d.ctx, 1) == kNoGems);
  CHECK(fw::SelectWeaponDetailRow(d.ctx, 2) == kNoGems);
  CHECK(fw::SelectWeaponDetailRow(d.ctx, 3) == kNoGems);
  CHECK(d.host.refusals ==
        std::vector<std::string>{"detail row of a weapon past the table",
                                 "detail row of a weapon past the table",
                                 "detail row of a weapon past the table",
                                 "detail row of a weapon past the table"});
}

// Inventory shield 1 and its loadout on the detail screen.
void ShowShieldDetails(Details& details) {
  AddSampleShield(details.host.rows);
  details.host.rows.shield_loadout = SampleShield();
  details.state.item = 1;
}

TEST_CASE("Shield detail rows show the shield and its first gem",
          "[menu][menu-rows-details]") {
  Details d;
  ShowShieldDetails(d);
  CHECK(fw::SelectShieldDetailRow(d.ctx, 0).value_or(TextRef{}).detail.line ==
        "text.equipment.line.armor");
  CHECK(fw::SelectShieldDetailRow(d.ctx, 1).value_or(TextRef{}).help_id ==
        "text.gem.item-262.help");
  CHECK(d.state.subtype == fw::equipment_subtype::kShield);
  CHECK(d.state.enabled_pages == 3);
  CHECK(d.display.bars_state == 2);
  CHECK(d.host.calls ==
        std::vector<std::string>{"RowSelected(10,1)", "RowSelected(11,1)"});
  CHECK(d.host.refusals.empty());
}

TEST_CASE("Shield detail rows show no gems in empty slots or missing shields",
          "[menu][menu-rows-details]") {
  Details d;
  ShowShieldDetails(d);
  CHECK(fw::SelectShieldDetailRow(d.ctx, 2) == kNoGems);
  CHECK(fw::SelectShieldDetailRow(d.ctx, 4) == kNoGems);
  d.state.item = 2;
  CHECK(fw::SelectShieldDetailRow(d.ctx, 0) == kNoGems);
  CHECK(d.state.item == 2);
  CHECK(d.host.calls == std::vector<std::string>{"RowSelected(12,1)",
                                                 "RowSelected(14,1)",
                                                 "RowSelected(10,1)"});
  CHECK(d.host.refusals ==
        std::vector<std::string>{"detail row of a shield past the table"});
}

TEST_CASE("Weapon details reach the grip's gem slots",
          "[menu][menu-rows-details]") {
  Details d;
  AddSampleWeapon(d.host.rows);
  d.state.subtype = fw::equipment_subtype::kWeapon;
  d.state.item = 1;
  CHECK(ReachableElements(d.ctx) == "TTTTTTTTFTTTTTFFTTTTT");
  d.state.page = fw::stat_page::kAffinity;
  CHECK(fw::IsItemDetailElementReachable(d.ctx, 8));
  d.display.element15_enabled = 1;
  CHECK(fw::IsItemDetailElementReachable(d.ctx, 15));
  CHECK_FALSE(fw::IsItemDetailElementReachable(d.ctx, 21));
  CHECK_FALSE(fw::IsItemDetailElementReachable(d.ctx, -1));
  d.state.item = 2;
  CHECK(fw::IsItemDetailElementReachable(d.ctx, 11));
  CHECK_FALSE(fw::IsItemDetailElementReachable(d.ctx, 12));
  CHECK(d.host.refusals ==
        std::vector<std::string>{"detail element of a weapon past the tables"});
}

TEST_CASE("Shield details reach the shield's gem slots",
          "[menu][menu-rows-details]") {
  Details d;
  auto shield = Shield();
  shield.base.gem_capacity = 1;
  Required(d.host.rows.inventory.Deliver(std::move(shield)));
  d.state.subtype = fw::equipment_subtype::kShield;
  d.state.item = 1;
  d.state.page = fw::stat_page::kType;
  CHECK(ReachableElements(d.ctx) == "TTTTTFFFFTTFFFFFFFTTT");
  d.state.item = 2;
  CHECK_FALSE(fw::IsItemDetailElementReachable(d.ctx, 10));
  CHECK(d.host.refusals ==
        std::vector<std::string>{"detail element of a shield past the table"});
  d.state.subtype = 0;
  d.state.item = 0;
  CHECK(ReachableElements(d.ctx) == "FFTTTFFFFTFFFFFFFFTTT");
}

TEST_CASE("Item details keep a selection the input cannot move",
          "[menu][menu-rows-details]") {
  Details d;
  ShowArmor(d);
  d.host.input.repeat = 0x1000;
  fw::UpdateItemDetails(d.ctx);
  CHECK(d.state.selected == 9);
  CHECK(d.display.previous_item == 1);
  CHECK(d.display.bars_state == 2);
  CHECK(d.display.bars_target == 1);
  CHECK(d.display.cursor_step == 1);
  REQUIRE(d.host.messages.size() == 1);
  CHECK(d.host.messages.front().detail.line == "text.equipment.line.armor");
  CHECK(d.host.calls == DetailFrame({}, {Call("Cursor", {0, Xy(141, 10)})}));
  CHECK(d.host.refusals.empty());
}

TEST_CASE("Item details skip unreachable elements and play the move",
          "[menu][menu-rows-details]") {
  Details d;
  ShowArmor(d);
  d.display.previous_item = 1;
  d.host.input.repeat = 0x4000;
  fw::UpdateItemDetails(d.ctx);
  CHECK(d.state.selected == 18);
  CHECK(d.host.messages ==
        std::vector<TextRef>{{.help_id = "text.equipment.defense.strength"}});
  CHECK(d.host.calls ==
        DetailFrame({"Sound(0)"}, {Call("Cursor", {0, Xy(152, 146)})}));
}

TEST_CASE("Item details step off an unreachable selection",
          "[menu][menu-rows-details]") {
  Details d;
  ShowArmor(d);
  d.state.selected = 10;
  d.display.previous_item = 1;
  fw::UpdateItemDetails(d.ctx);
  CHECK(d.state.selected == 9);
  CHECK(d.host.calls ==
        DetailFrame({"Sound(0)"}, {Call("Cursor", {0, Xy(141, 10)})}));
}

TEST_CASE("Item detail help follows the selected element",
          "[menu][menu-rows-details]") {
  Details d;
  AddSampleWeapon(d.host.rows);
  d.host.rows.weapon_loadout = SampleWeapon();
  d.state.subtype = fw::equipment_subtype::kWeapon;
  d.state.item = 1;
  d.state.page = fw::stat_page::kAffinity;
  for (const int element : {0, 1, 2, 16, 19}) {
    d.state.selected = static_cast<std::uint8_t>(element);
    fw::UpdateItemDetails(d.ctx);
  }
  CHECK(
      d.host.messages ==
      std::vector<TextRef>{{.help_id = "text.equipment.stat.phantom-points"},
                           {.help_id = "text.equipment.stat.damage-points"},
                           {.help_id = "text.equipment.stat.affinity.physical"},
                           {.help_id = "text.equipment.stat.range"},
                           {.help_id = "text.equipment.attack.intelligence"}});
  CHECK(d.display.bars_target == 3);
  CHECK(d.state.page == fw::stat_page::kAffinity);
  CHECK(d.host.refusals.empty());
}

TEST_CASE("Item detail help names the stat page's row",
          "[menu][menu-rows-details]") {
  Details d;
  ShowArmor(d);
  d.state.selected = 3;
  for (const std::uint8_t page :
       {fw::stat_page::kClass, fw::stat_page::kAffinity,
        fw::stat_page::kType}) {
    d.state.page = page;
    fw::UpdateItemDetails(d.ctx);
  }
  CHECK(d.host.messages ==
        std::vector<TextRef>{{.help_id = "text.equipment.stat.class.beast"},
                             {.help_id = "text.equipment.stat.affinity.air"},
                             {.help_id = "text.equipment.stat.damage.edged"}});
  d.state.page = fw::stat_page::kNone;
  fw::UpdateItemDetails(d.ctx);
  CHECK(d.host.messages.size() == 3);
  CHECK(d.host.refusals == std::vector<std::string>{
                               "detail help of a stat page past the type page",
                               "item details without a help text"});
}

TEST_CASE("Item detail cursor offsets the unused element",
          "[menu][menu-rows-details]") {
  Details d;
  ShowArmor(d);
  d.state.selected = 15;
  d.display.element15_enabled = 1;
  fw::UpdateItemDetails(d.ctx);
  CHECK(d.host.messages ==
        std::vector<TextRef>{{.help_id = "text.equipment.ends-setup"}});
  CHECK(d.host.calls.back() == Call("Cursor", {0, Xy(180, 24) + (1U << 20)}));
  CHECK(d.display.element15_enabled == 0);
}

TEST_CASE("Shield details describe the selected gem slot",
          "[menu][menu-rows-details]") {
  Details d;
  AddSampleShield(d.host.rows);
  d.host.rows.shield_loadout = SampleShield();
  d.state.subtype = fw::equipment_subtype::kShield;
  d.state.item = 1;
  d.state.selected = 10;
  d.display.previous_item = 1;
  fw::UpdateItemDetails(d.ctx);
  REQUIRE(d.host.messages.size() == 1);
  CHECK(d.host.messages.front().help_id == "text.gem.item-262.help");
  CHECK(d.host.calls ==
        DetailFrame(
            {}, {"RowSelected(11,1)", Call("Cursor", {0, Xy(148, 26) + 7})}));
  CHECK(d.state.subtype == fw::equipment_subtype::kShield);
  CHECK(d.state.item == 1);
  CHECK(d.display.bars_target == 0);
  CHECK(d.host.refusals.empty());
}

TEST_CASE("Item details refuse selections and maps past the elements",
          "[menu][menu-rows-details]") {
  Details d;
  ShowArmor(d);
  d.state.selected = 21;
  fw::UpdateItemDetails(d.ctx);
  d.state.selected = 9;
  d.display.navigation[9][0] = 30;
  d.host.input.repeat = 0x1000;
  fw::UpdateItemDetails(d.ctx);
  CHECK(d.state.selected == 9);
  d.display.navigation[9][0] = 10;
  d.display.navigation[10][0] = 11;
  d.display.navigation[11][0] = 10;
  fw::UpdateItemDetails(d.ctx);
  CHECK(d.host.refusals ==
        std::vector<std::string>{
            "item details with a selection past the elements",
            "detail navigation to an element past the map",
            "detail navigation found nothing reachable"});
  CHECK(d.host.calls.empty());
  CHECK(d.host.messages.empty());
}

TEST_CASE("Item details without a subtype have no help text",
          "[menu][menu-rows-details]") {
  Details d;
  d.state.selected = 9;
  fw::UpdateItemDetails(d.ctx);
  CHECK(d.host.refusals ==
        std::vector<std::string>{"detail description without an item subtype",
                                 "item details without a help text"});
  CHECK(d.host.calls == DetailFrame({}, {Call("Cursor", {0, Xy(141, 10)})}));
}

// ---------------------------------------------------------------- stat page

// The class page with the first class at 50 (40 equipped) and the second at
// -50.
void DrawClassPage(Details& details) {
  details.state.enabled_pages = 3;
  details.state.stats[0] = 50;
  details.state.stats[8] = 40;
  details.state.stats[1] = -50;
  fw::DrawEquipmentStatPage(details.ctx, 0);
}

TEST_CASE("Class stat pages draw each row's bars",
          "[menu][menu-rows-details]") {
  Details d;
  DrawClassPage(d);
  using VS::Render::DrawCorner;
  const auto& lines = d.host.lines;
  REQUIRE(lines.size() == 6 * kLinesPerStat);
  CHECK(lines[0].corners[0] == DrawCorner{116, 66, 0x30, 0xE0, 0xD0});
  CHECK(lines[0].corners[1] == DrawCorner{116, 69, 0x30, 0xE0, 0xD0});
  CHECK(lines[1].corners[0] == DrawCorner{116, 64, 0x18, 0x89, 0x97});
  CHECK(lines[1].corners[1] == DrawCorner{116, 71, 0x18, 0x89, 0x97});
  CHECK(lines[2].corners[1] == DrawCorner{128, 66, 0x18, 0x73, 0x81});
  CHECK(lines[6].corners[0] == DrawCorner{95, 66, 0, 5, 0x33});
  CHECK(lines[6].corners[1] == DrawCorner{140, 66, 0, 5, 0x33});
}

TEST_CASE("Class stat pages draw the background and frame",
          "[menu][menu-rows-details]") {
  Details d;
  DrawClassPage(d);
  using VS::Render::DrawCorner;
  const auto& lines = d.host.lines;
  REQUIRE(lines.size() == 6 * kLinesPerStat);
  CHECK(lines[17].material.dither == false);
  CHECK(lines[18].material.dither == true);
  CHECK(lines[18].corners[0] == DrawCorner{0, 64, 0, 5, 0x33});
  CHECK(lines[18].corners[1] == DrawCorner{96, 64, 0, 0x32, 0x5D});
  CHECK(lines[28].material.dither == true);
  CHECK(lines[31].corners[0] == DrawCorner{116, 85, 0x6E, 0x3F, 0x69});
  CHECK(lines[31].corners[1] == DrawCorner{104, 85, 0x6E, 0x3F, 0x69});
}

TEST_CASE("Stat rows stop before the tabs when the scene refuses their lines",
          "[menu][menu-rows-details]") {
  Details d;
  d.host.refuse_lines = true;
  DrawClassPage(d);
  CHECK(d.host.refusals == std::vector<std::string>{"field refused stat row"});
  CHECK(d.host.glyphs.empty());
  CHECK(d.host.lines.empty());
}

TEST_CASE("Class stat pages draw each row's value and name",
          "[menu][menu-rows-details]") {
  Details d;
  DrawClassPage(d);
  const auto& draws = d.host.draws;
  REQUIRE(draws.size() == 14);
  CHECK(draws[0] == Call("Compared", {50, Xy(88, 64), 40, kStatSlot}));
  CHECK(draws[1] == TextCall("#HUMAN", Xy(64, 64), kGray, kStatSlot));
  CHECK(draws[11] == TextCall("#EVIL", Xy(64, 144), kGray, kStatSlot));
  CHECK(draws[12] == Call("Prompt", {24, 48, 135, 12}));
  CHECK(draws[13] == Call("Icon", {1, 16, 46, fw::detail_layer::kButtonIcon}));
  CHECK(d.host.refusals.empty());
}

TEST_CASE("Affinity stat pages compare and colour a weapon's totals",
          "[menu][menu-rows-details]") {
  Details d;
  d.state.subtype = fw::equipment_subtype::kWeapon;
  d.state.enabled_pages = fw::stat_page::kAllEnabled;
  d.state.page = fw::stat_page::kAffinity;
  d.state.stats[63] = 1;
  d.state.stats[16] = 10;
  d.state.stats[24] = 10;
  d.state.stats[56] = 4;
  d.state.stats[17] = 30;
  d.state.stats[25] = 30;
  d.state.stats[57] = 30;
  d.state.stats[18] = 20;
  d.state.stats[26] = 15;
  d.state.stats[58] = 25;
  fw::DrawEquipmentStatPage(d.ctx, 0);
  REQUIRE(d.host.draws.size() >= 11);
  const std::vector<std::string> first(d.host.draws.begin(),
                                       d.host.draws.begin() + 11);
  CHECK(first == std::vector<std::string>{
                     Call("Compared", {6, Xy(164, 64), 0, kStatSlot}),
                     TextCall("#+", Xy(173, 64), kGain, kStatSlot),
                     Call("Colored", {10, Xy(88, 64), kDim, kStatSlot}),
                     TextCall("#PHYSICAL", Xy(64, 64), kDim, kStatSlot),
                     Call("Compared", {0, Xy(164, 80), 0, kStatSlot}),
                     TextCall("#*", Xy(173, 80), kGray, kStatSlot),
                     Call("Colored", {30, Xy(88, 80), kGray, kStatSlot}),
                     TextCall("#AIR", Xy(64, 80), kGray, kStatSlot),
                     Call("Compared", {-5, Xy(164, 96), 0, kStatSlot}),
                     Call("Colored", {20, Xy(88, 96), kGain, kStatSlot}),
                     TextCall("#FIRE", Xy(64, 96), kDim, kStatSlot)});
  CHECK(d.host.lines.size() == 7 * kLinesPerStat);
}

TEST_CASE("Type stat pages highlight the weapon's damage type",
          "[menu][menu-rows-details]") {
  Details d;
  d.state.subtype = fw::equipment_subtype::kWeapon;
  d.state.enabled_pages = fw::stat_page::kAllEnabled;
  d.state.page = fw::stat_page::kType;
  d.state.stats[33] = 1;
  d.state.stats[34] = 2;
  d.state.stats[35] = 3;
  d.state.stats[36] = 2;
  fw::DrawEquipmentStatPage(d.ctx, 0);
  CHECK(d.host.draws ==
        std::vector<std::string>{
            Call("Colored", {1, Xy(88, 64), kDim, kStatSlot}),
            TextCall("#BLUNT", Xy(64, 64), kDim, kStatSlot),
            Call("Colored", {2, Xy(88, 80), kGray, kStatSlot}),
            TextCall("#EDGED", Xy(64, 80), kGray, kStatSlot),
            Call("Colored", {3, Xy(88, 96), kDim, kStatSlot}),
            TextCall("#PIERCING", Xy(64, 96), kDim, kStatSlot),
            Call("Prompt", {24, 48, 135, 12}),
            Call("Icon", {1, 16, 46, fw::detail_layer::kButtonIcon})});
  CHECK(d.host.lines.size() == 3 * kLinesPerStat);
}

TEST_CASE("Stat pages refuse a page past the type page",
          "[menu][menu-rows-details]") {
  Details d;
  d.state.page = fw::stat_page::kNone;
  fw::DrawEquipmentStatPage(d.ctx, 0);
  CHECK(d.host.refusals ==
        std::vector<std::string>{"stat page past the type page"});
  CHECK(d.host.calls.empty());
  CHECK(d.host.draws.empty());
}

TEST_CASE("Stat page tabs style the enabled and shown pages",
          "[menu][menu-rows-details]") {
  Details d;
  d.state.enabled_pages = 3;
  fw::DrawEquipmentStatPage(d.ctx, 0);
  CHECK(d.host.styles == std::vector<int>{5, 4, 4, 4, 7});
  REQUIRE(d.host.glyphs.size() == 19);
  CHECK(d.host.glyphs.front() == Call("Glyph", {12, 34, 48, -4}));
  CHECK(d.host.glyphs.back() == Call("Glyph", {14, 52, 48, -4}));
  Details shown;
  shown.state.enabled_pages = fw::stat_page::kAllEnabled;
  shown.state.page = fw::stat_page::kAffinity;
  fw::DrawEquipmentStatPage(shown.ctx, 0);
  CHECK(shown.host.styles == std::vector<int>{4, 4, 5, 4, 4});
}

TEST_CASE("Stat page panels start sliding in", "[menu][menu-rows-details]") {
  Details d;
  d.state.page = fw::stat_page::kType;
  fw::UpdateEquipmentStatPages(d.ctx, 3);
  CHECK(d.state.page == fw::stat_page::kClass);
  CHECK(d.state.enabled_pages == 3);
  CHECK(d.display.panel_direction == 3);
  CHECK(d.display.panel_slide == 10);
  CHECK(d.host.draws.empty());
  CHECK(d.host.refusals.empty());
}

TEST_CASE("Stat page panels slide in by a step", "[menu][menu-rows-details]") {
  Details d;
  fw::UpdateEquipmentStatPages(d.ctx, 3);
  fw::UpdateEquipmentStatPages(d.ctx, 0);
  CHECK(d.display.panel_slide == 9);
  REQUIRE_FALSE(d.host.draws.empty());
  CHECK(d.host.draws[0] == Call("Compared", {0, Xy(8, 64), 0, kStatSlot}));
}

TEST_CASE("Stat page panels slide out by a step", "[menu][menu-rows-details]") {
  Details d;
  fw::UpdateEquipmentStatPages(d.ctx, 3);
  fw::UpdateEquipmentStatPages(d.ctx, -1);
  CHECK(d.display.panel_direction == -1);
  CHECK(d.display.panel_slide == 10);
  fw::UpdateEquipmentStatPages(d.ctx, 0);
  CHECK(d.display.panel_slide == 9);
  REQUIRE_FALSE(d.host.draws.empty());
  CHECK(d.host.draws[0] == Call("Compared", {0, Xy(64, 64), 0, kStatSlot}));
}

TEST_CASE("Stat page panels draw nothing once slid out",
          "[menu][menu-rows-details]") {
  Details d;
  d.display.panel_direction = -1;
  d.display.panel_slide = 0;
  fw::UpdateEquipmentStatPages(d.ctx, 0);
  CHECK(d.host.draws.empty());
  CHECK(d.host.lines.empty());
  CHECK(d.host.refusals.empty());
}

TEST_CASE("Stat page panels turn to the next enabled page",
          "[menu][menu-rows-details]") {
  Details d;
  d.state.enabled_pages = 3;
  d.display.panel_direction = 3;
  d.host.input.pressed = 0x80;
  fw::UpdateEquipmentStatPages(d.ctx, 0);
  CHECK(d.state.page == fw::stat_page::kAffinity);
  CHECK(d.host.calls == std::vector<std::string>{"PageSound()"});
  CHECK(d.host.lines.size() == 6 * kLinesPerStat);
  REQUIRE(d.host.draws.size() > 1);
  CHECK(d.host.draws[1] == TextCall("#HUMAN", Xy(64, 64), kGray, kStatSlot));
  d.host.input.pressed = 0;
  d.host.lines.clear();
  fw::UpdateEquipmentStatPages(d.ctx, 0);
  CHECK(d.host.lines.size() == 7 * kLinesPerStat);
}

TEST_CASE("Turning a lone stat page keeps its six rows visible",
          "[menu][menu-rows-details]") {
  Details single;
  single.state.enabled_pages = fw::stat_page::kClassEnabled;
  single.display.panel_direction = 3;
  single.host.input.pressed = 0x80;
  fw::UpdateEquipmentStatPages(single.ctx, 0);
  CHECK(single.state.page == fw::stat_page::kClass);
  CHECK(single.host.calls == std::vector<std::string>{"Sound(3)"});
  CHECK(single.host.lines.size() == 6 * kLinesPerStat);
}

TEST_CASE("Stat page panels refuse turns and slides they cannot make",
          "[menu][menu-rows-details]") {
  Details d;
  d.display.panel_direction = 3;
  d.host.input.pressed = 0x80;
  fw::UpdateEquipmentStatPages(d.ctx, 0);
  CHECK(d.host.lines.size() == 6 * kLinesPerStat);
  d.host.steps = {0, 1};
  d.display.panel_slide = 5;
  fw::UpdateEquipmentStatPages(d.ctx, 0);
  CHECK(d.display.panel_slide == 5);
  CHECK(d.host.refusals ==
        std::vector<std::string>{"stat page turn with none enabled",
                                 "stat page slide past the animation steps"});
  CHECK(d.host.lines.size() == 6 * kLinesPerStat);
}

// ---------------------------------------------------------------- panels

fw::ActorComparisonStats ComparedActor() {
  fw::ActorComparisonStats actor;
  actor.accessory = {1, 2, 3};
  actor.base = {50, 60, 70};
  actor.totals = {10, 20, 30};
  return actor;
}

TEST_CASE("Comparison stats subtract a battle actor's equipment",
          "[menu][menu-rows-details]") {
  Details d;
  d.host.actors = {ComparedActor(), ComparedActor(), ComparedActor()};
  d.state.subtype = fw::equipment_subtype::kShield;
  fw::SetActorComparisonStats(d.ctx, 1);
  CHECK(d.state.comparison_deltas == Comparison{40, 40, 40, 1});
  CHECK(d.state.comparison_accessory == Comparison{1, 2, 3, 0});
  CHECK(d.state.comparison_totals == Comparison{});
  CHECK(d.state.primary == Primary{10, 20, 30, 0, 10, 20, 30, 0});
  CHECK(d.state.subtype == 0);
  CHECK(d.host.calls == std::vector<std::string>{"ActorStats(1)"});
  CHECK(d.host.refusals.empty());
}

TEST_CASE("Comparison stats know Ashley and keep other actors' totals",
          "[menu][menu-rows-details]") {
  Details d;
  d.host.actors = {ComparedActor(), ComparedActor(), ComparedActor()};
  fw::SetActorComparisonStats(d.ctx, 0);
  CHECK(d.state.primary[3] == 1);
  fw::SetActorComparisonStats(d.ctx, 18);
  CHECK(d.state.comparison_deltas == Comparison{50, 60, 70, 2});
  CHECK(d.state.comparison_totals == Comparison{10, 20, 30, 0});
  CHECK(d.host.calls ==
        std::vector<std::string>{"ActorStats(0)", "ActorStats(2)"});
}

TEST_CASE("Comparison stats refuse an absent actor",
          "[menu][menu-rows-details]") {
  Details d;
  d.host.actors = {ComparedActor(), ComparedActor(), ComparedActor()};
  d.state.comparison_deltas = {50, 60, 70, 2};
  fw::SetActorComparisonStats(d.ctx, 5);
  CHECK(d.state.comparison_deltas == Comparison{50, 60, 70, 2});
  CHECK(d.host.calls == std::vector<std::string>{"ActorStats(5)"});
  CHECK(d.host.refusals ==
        std::vector<std::string>{"comparison stats of an absent actor"});
}

TEST_CASE("Primary stat panels start their animations",
          "[menu][menu-rows-details]") {
  Details d;
  fw::UpdatePrimaryStatPanel(d.ctx, 1);
  CHECK(d.display.primary_animation == 1);
  CHECK(d.display.primary_slide == 11);
  d.display.primary_slide = 3;
  fw::UpdatePrimaryStatPanel(d.ctx, 1);
  CHECK(d.display.primary_slide == 3);
  fw::UpdatePrimaryStatPanel(d.ctx, 2);
  CHECK(d.display.primary_animation == 2);
  CHECK(d.display.primary_slide == 7);
  CHECK(d.host.draws.empty());
}

TEST_CASE("Primary stat panels move by a step of their animation",
          "[menu][menu-rows-details]") {
  Details d;
  fw::UpdatePrimaryStatPanel(d.ctx, 2);
  fw::UpdatePrimaryStatPanel(d.ctx, 0);
  CHECK(d.display.primary_slide == 6);
  REQUIRE_FALSE(d.host.draws.empty());
  CHECK(d.host.draws[0] ==
        TextCall("ORG/EQP", Xy(284, 146), kGray, kPanelSlot));
}

TEST_CASE("Primary stat panels draw nothing settled or past their steps",
          "[menu][menu-rows-details]") {
  Details d;
  d.display.primary_animation = 2;
  fw::UpdatePrimaryStatPanel(d.ctx, 0);
  CHECK(d.host.draws.empty());
  d.display.primary_animation = 1;
  d.display.primary_slide = 11;
  d.host.steps = {0, 1};
  fw::UpdatePrimaryStatPanel(d.ctx, 0);
  CHECK(d.host.draws.empty());
  CHECK(d.display.primary_slide == 11);
  CHECK(d.host.refusals == std::vector<std::string>{
                               "primary stat slide past the animation steps"});
}

TEST_CASE("Primary stat panels compare the stats with the equipment",
          "[menu][menu-rows-details]") {
  Details d;
  fw::SetPrimaryStats(d.state, {10, 20, 30, 1});
  d.state.comparison_totals = {1, 2, 3, 0};
  d.state.comparison_deltas = {4, 5, 6, 0};
  d.state.comparison_accessory = {7, 8, 9, 0};
  d.display.primary_animation = 1;
  d.display.primary_slide = 11;
  fw::UpdatePrimaryStatPanel(d.ctx, 0);
  CHECK(d.display.primary_slide == 10);
  std::vector<std::string> expected{
      TextCall("ORG/EQP", Xy(348, 146), kGray, kPanelSlot)};
  const std::array<const char*, 3> names{"#STRENGTH", "#INTELLIGENCE",
                                         "#AGILITY"};
  const std::array<std::array<int, 4>, 3> values{
      {{10, 10, 21, 18}, {20, 20, 33, 30}, {30, 30, 45, 42}}};
  for (std::size_t row = 0; row < names.size(); ++row) {
    const std::uint32_t at = Xy(344, 156 + (static_cast<int>(row) * 10));
    const auto& [stat, stat_threshold, equipped, total] = values[row];
    expected.push_back(TextCall(names[row], at, kGray, kPanelSlot));
    expected.push_back(
        Call("Compared", {stat, at + 28, stat_threshold, kPanelSlot}));
    expected.push_back(
        Call("Compared", {equipped, at + 60, total, kPanelSlot}));
  }
  CHECK(d.host.draws == expected);
  CHECK(d.host.calls.empty());
}

TEST_CASE("Wide primary panels render full recipe values in separate columns",
          "[menu][menu-rows-details][native-stat-display]") {
  Details d;
  fw::SetPrimaryStats(d.state, {41500, 8, 0, 1});
  d.state.comparison_deltas = {100, 0, 0, 0};
  d.display.primary_animation = 1;
  fw::UpdatePrimaryStatPanel(d.ctx, 0);
  CHECK(d.host.draws[0] == TextCall("#ORG", Xy(244, 146), kGray, kPanelSlot));
  CHECK(d.host.draws[1] == TextCall("#EQP", Xy(308, 146), kGray, kPanelSlot));
  CHECK(d.host.draws[2] == TextCall("#STR", Xy(180, 156), kGray, kPanelSlot));
  CHECK(SmallStatDigits(d.host.digits, 156, 180, 244) == "41500");
  CHECK(SmallStatDigits(d.host.digits, 156, 244, 308) == "41600");
  CHECK(SmallStatsFitColumns(d.host.digits));
  CHECK(d.host.digits.at(5).color == kGain);
}

TEST_CASE("Wide primary panels fit signed boundaries without hiding the sign",
          "[menu][menu-rows-details][native-stat-display]") {
  Details d;
  fw::SetPrimaryStats(d.state,
                      {std::numeric_limits<std::int32_t>::min(),
                       std::numeric_limits<std::int32_t>::max(), 0, 1});
  d.display.primary_animation = 1;
  fw::UpdatePrimaryStatPanel(d.ctx, 0);
  CHECK(SmallStatDigits(d.host.digits, 156, 180, 244) == "2147483648");
  CHECK(SmallStatDigits(d.host.digits, 156, 244, 308) == "2147483648");
  CHECK(SmallStatDigits(d.host.digits, 166, 180, 244) == "2147483647");
  CHECK(SmallStatsFitColumns(d.host.digits));
  CHECK(std::ranges::find(d.host.draws,
                          TextCall("#-", Xy(191, 156), kGray, kPanelSlot)) !=
        d.host.draws.end());
  CHECK(std::ranges::find(d.host.draws,
                          TextCall("#-", Xy(255, 156), kGray, kPanelSlot)) !=
        d.host.draws.end());
  CHECK(d.host.refusals.empty());
}

TEST_CASE("Primary panels restore stock layout and keep unknown values hidden",
          "[menu][menu-rows-details][native-stat-display]") {
  Details d;
  fw::SetPrimaryStats(d.state, {41500, 8, 0, 1});
  d.display.primary_animation = 1;
  fw::UpdatePrimaryStatPanel(d.ctx, 0);
  REQUIRE_FALSE(d.host.digits.empty());
  d.host.draws.clear();
  d.host.digits.clear();
  SECTION("stock values after re-entry") {
    fw::SetPrimaryStats(d.state, {10, 20, 30, 1});
  }
  SECTION("unknown native values") { d.state.primary[3] = 0; }
  fw::UpdatePrimaryStatPanel(d.ctx, 0);
  CHECK(d.host.digits.empty());
  CHECK(d.host.draws[0] ==
        TextCall("ORG/EQP", Xy(252, 146), kGray, kPanelSlot));
  CHECK(d.host.draws[1] ==
        TextCall("#STRENGTH", Xy(248, 156), kGray, kPanelSlot));
  if (d.state.primary[3] == 0) {
    CHECK(d.host.draws[2] == TextCall("#??", Xy(276, 156), kGray, kPanelSlot));
  }
}

// A weapon's range and risk on the panel, compared with actor 2's range.
void ShowRangeAndRisk(Details& d) {
  d.state.subtype = fw::equipment_subtype::kWeapon;
  d.state.primary[3] = 1;
  d.state.range_risk = {5, 9, 0, 1, 0, 0, 0, 0};
  d.state.comparison_deltas[3] = 2;
  d.display.primary_animation = 1;
  fw::ActorComparisonStats actor;
  actor.current_range = 7;
  actor.weapon_range = 4;
  d.host.actors = {{}, {}, actor};
}

TEST_CASE("Wide primary panels keep range and risk aligned with their columns",
          "[menu][menu-rows-details][native-stat-display]") {
  Details d;
  ShowRangeAndRisk(d);
  d.state.primary[0] = 41500;
  fw::UpdatePrimaryStatPanel(d.ctx, 0);
  CHECK(d.host.draws[0] == TextCall("#ORG", Xy(244, 126), kGray, kPanelSlot));
  CHECK(d.host.draws[2] == TextCall("#RNG", Xy(180, 136), kGray, kPanelSlot));
  CHECK(SmallStatDigits(d.host.digits, 136, 180, 244) == "5");
  CHECK(SmallStatDigits(d.host.digits, 136, 244, 308) == "8");
  CHECK(SmallStatDigits(d.host.digits, 146, 180, 244) == "9");
  CHECK(SmallStatsFitColumns(d.host.digits));
  CHECK(std::ranges::count(d.host.calls, "ActorStats(2)") == 1);
}

TEST_CASE("Primary stat panels compare the range with the actor's",
          "[menu][menu-rows-details]") {
  Details d;
  ShowRangeAndRisk(d);
  fw::UpdatePrimaryStatPanel(d.ctx, 0);
  REQUIRE(d.host.draws.size() >= 8);
  const std::vector<std::string> first(d.host.draws.begin(),
                                       d.host.draws.begin() + 8);
  CHECK(first == std::vector<std::string>{
                     TextCall("ORG/EQP", Xy(252, 126), kGray, kPanelSlot),
                     TextCall("#RANGE", Xy(248, 136), kGray, kPanelSlot),
                     Call("Neutral", {5, Xy(276, 136), kPanelSlot}),
                     Call("Neutral", {8, Xy(308, 136), kPanelSlot}),
                     TextCall("#RISK", Xy(248, 146), kGray, kPanelSlot),
                     Call("Neutral", {9, Xy(276, 146), kPanelSlot}),
                     Call("Neutral", {9, Xy(308, 146), kPanelSlot}),
                     TextCall("#ATTACK/STR", Xy(248, 156), kGray, kPanelSlot)});
  CHECK(d.host.calls == std::vector<std::string>{"ActorStats(2)"});
  CHECK(d.host.refusals.empty());
}

TEST_CASE("Primary stat panels refuse an absent actor and unknown names",
          "[menu][menu-rows-details]") {
  Details d;
  ShowRangeAndRisk(d);
  d.state.comparison_deltas[3] = 5;
  fw::UpdatePrimaryStatPanel(d.ctx, 0);
  REQUIRE(d.host.draws.size() >= 4);
  CHECK(d.host.draws[2] == Call("Neutral", {5, Xy(276, 136), kPanelSlot}));
  CHECK(d.host.draws[3] == TextCall("#RISK", Xy(248, 146), kGray, kPanelSlot));
  Details mixed;
  ShowRangeAndRisk(mixed);
  mixed.state.subtype =
      fw::equipment_subtype::kWeapon | fw::equipment_subtype::kShield;
  fw::UpdatePrimaryStatPanel(mixed.ctx, 0);
  CHECK(mixed.host.draws.size() == 7);
  CHECK(d.host.refusals ==
        std::vector<std::string>{"range comparison of an absent actor"});
  CHECK(mixed.host.refusals ==
        std::vector<std::string>{"primary stat names past the table"});
}

TEST_CASE("Primary stat panels hide unknown stats",
          "[menu][menu-rows-details]") {
  Details d;
  ShowRangeAndRisk(d);
  d.state.primary[3] = 0;
  fw::UpdatePrimaryStatPanel(d.ctx, 0);
  REQUIRE(d.host.draws.size() >= 4);
  CHECK(d.host.draws[2] == TextCall("#??", Xy(276, 136), kGray, kPanelSlot));
  CHECK(d.host.draws[3] == TextCall("#??", Xy(308, 136), kGray, kPanelSlot));
  CHECK(d.host.calls.empty());
}

TEST_CASE("DP/PP bars draw both bars once static",
          "[menu][menu-rows-details]") {
  Details d;
  fw::SetDpPp(d.display, {250, 1000, 7, 20});
  fw::UpdateDpPpBars(d.ctx, 11);
  CHECK(d.display.bars_state == 2);
  CHECK(d.display.bars_target == 3);
  CHECK(d.host.draws.empty());
  fw::UpdateDpPpBars(d.ctx, 0);
  CHECK(d.display.bars_animation == 5);
  const std::uint32_t y = Xy(0, 32);
  const std::uint32_t label = y + Xy(0, -1);
  const std::uint32_t dp_end = (y | 66U) - 6;
  const std::uint32_t pp_end = (y | 136U) - 6;
  CHECK(d.host.draws ==
        std::vector<std::string>{
            TextCall("DP", label | 10U, kGray, kStatSlot),
            Call("Right", {0, y | 66U, 10, kStatSlot}),
            Call("Right", {2, dp_end, 0, kStatSlot}),
            Call("Right", {1, dp_end + Xy(-7, -2), 3, kStatSlot}),
            TextCall("PP", label | 80U, kGray, kStatSlot),
            Call("Right", {0, y | 136U, 20, kStatSlot}),
            Call("Right", {2, pp_end, 0, kStatSlot}),
            Call("Right", {1, pp_end + Xy(-7, -2), 7, kStatSlot}),
            Call("Gauge", {0, 20, Xy(10, 40), kStatSlot}),
            Call("Gauge", {1, 23, Xy(80, 40), kStatSlot})});
}

TEST_CASE("DP/PP bars slide in and out", "[menu][menu-rows-details]") {
  Details d;
  fw::UpdateDpPpBars(d.ctx, 1);
  CHECK(d.display.bars_state == 0);
  CHECK(d.display.bars_target == 1);
  fw::UpdateDpPpBars(d.ctx, 0);
  CHECK(d.display.bars_animation == 1);
  REQUIRE(d.host.draws.size() == 5);
  CHECK(d.host.draws.back() == Call("Gauge", {0, 0, Xy(10, 8), kStatSlot}));
  d.host.draws.clear();
  fw::UpdateDpPpBars(d.ctx, 6);
  CHECK(d.display.bars_state == 1);
  CHECK(d.display.bars_target == 1);
  fw::UpdateDpPpBars(d.ctx, 0);
  CHECK(d.display.bars_animation == 0);
  CHECK(d.host.draws.empty());
}

// ---------------------------------------------------------------- live

TEST_CASE("Live range, risk and primary stats reach the shared variables",
          "[menu][menu-rows-details]") {
  auto& details = fw::SessionEquipmentDetails();
  const fw::EquipmentDetailsState saved = details;
  details.range_risk.fill(0);
  fw::SetLiveRangeAndRisk(300, 5, 9, 1);
  CHECK(details.range_risk == RangeRisk{44, 5, 9, 1, 0, 0, 0, 0});
  fw::SetLivePrimaryStats(11, 12, 13, 1);
  CHECK(details.primary == Primary{11, 12, 13, 1, 11, 12, 13, 1});
  CHECK(details.range_risk == RangeRisk{});
  details = saved;
}

TEST_CASE("Live stat pages and the detail cursor reach the shared variables",
          "[menu][menu-rows-details]") {
  auto& details = fw::SessionEquipmentDetails();
  const fw::EquipmentDetailsState saved = details;
  VS::test_support::ChannelWarnings warnings{"menu.framework"};
  details.page = 2;
  fw::SetLiveEnabledStatPages(3);
  CHECK(details.enabled_pages == 3);
  CHECK(details.page == 0);
  fw::SetLiveEnabledStatPages(0);
  fw::ResetLiveItemDetailCursor();
  CHECK(details.selected == 9);
  CHECK(warnings.messages ==
        std::vector<std::string>{
            "equipment details: stat pages with none enabled"});
  details = saved;
}

TEST_CASE("Live equipment detail statics reset the DP/PP bars",
          "[menu][menu-rows-details]") {
  VS::test_support::ChannelWarnings warnings{"menu.framework"};
  fw::UpdateLiveDpPpBars(11);
  fw::EndProgramState(fw::MenuProgram::kMainMenu);
  fw::UpdateLiveDpPpBars(0);
  fw::EndProgramState(fw::MenuProgram::kMainMenu);
  CHECK(warnings.messages.empty());
}

// #372: the original copied an accessory's classes into type slots 36-47. Its
// type page draws the same three rows and bars whatever those slots hold.
TEST_CASE("Accessory type pages draw only the three type rows",
          "[menu][menu-rows-details]") {
  struct Drawn {
    std::vector<std::string> draws;
    std::vector<VS::Render::DrawPolygon> lines;
  };
  const auto draw = [](std::int16_t past_types) {
    Details d;
    d.state.subtype = fw::equipment_subtype::kAccessory;
    d.state.enabled_pages = fw::stat_page::kAllEnabled;
    d.state.page = fw::stat_page::kType;
    d.state.stats[33] = 1;
    d.state.stats[34] = 2;
    d.state.stats[35] = 3;
    std::fill_n(std::next(d.state.stats.begin(), 36), 12, past_types);
    fw::DrawEquipmentStatPage(d.ctx, 0);
    return Drawn{d.host.draws, d.host.lines};
  };
  const Drawn zeroed = draw(0);
  const Drawn spilled = draw(17);
  CHECK(zeroed.draws == spilled.draws);
  CHECK(zeroed.lines == spilled.lines);
  CHECK(zeroed.draws ==
        std::vector<std::string>{
            Call("Compared", {1, Xy(88, 64), 1, kStatSlot}),
            TextCall("#BLUNT", Xy(64, 64), kGray, kStatSlot),
            Call("Compared", {2, Xy(88, 80), 2, kStatSlot}),
            TextCall("#EDGED", Xy(64, 80), kGray, kStatSlot),
            Call("Compared", {3, Xy(88, 96), 3, kStatSlot}),
            TextCall("#PIERCING", Xy(64, 96), kGray, kStatSlot),
            Call("Prompt", {24, 48, 135, 12}),
            Call("Icon", {1, 16, 46, fw::detail_layer::kButtonIcon})});
}

}  // namespace
