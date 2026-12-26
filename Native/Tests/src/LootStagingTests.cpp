#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Field/LoadedRoom.hpp"
#include "Items/ChestLoot.hpp"
#include "Items/EquipmentStats.hpp"
#include "Items/Loot.hpp"
#include "Menu/Loot/LootScreen.hpp"
#include "Menu/Loot/LootStaging.hpp"
#include "Menu/Loot/LootStagingLive.hpp"
#include "Menu/LootTestItems.hpp"
#include "TestSupport/RoomInstances.hpp"

namespace {
namespace items = VS::Items;
namespace loot = VS::Menu::Loot;
namespace support = VS::tests::loot_support;
using support::Ok;
using support::Take;
using Table = items::InventoryTable;

struct LiveStageFixture {
  items::InventoryModel staged = support::Model();
  items::InventoryModel* previous = loot::stagedInventory;

  LiveStageFixture() { loot::stagedInventory = &staged; }
  ~LiveStageFixture() { loot::stagedInventory = previous; }
  LiveStageFixture(const LiveStageFixture&) = delete;
  LiveStageFixture& operator=(const LiveStageFixture&) = delete;
};

class Draw final : public items::ItemRandom {
 public:
  int value = 0;
  std::size_t count = 0;
  std::int32_t NextBounded(std::int32_t) override {
    ++count;
    return value;
  }
  std::int32_t NextAveraged(std::int32_t bound) override {
    return NextBounded(bound);
  }
};

items::WeaponLoadout EnemyWeapon() {
  const auto native = support::Weapon();
  items::WeaponLoadout weapon;
  Ok(items::ReadInventoryBladeStats(weapon.blade, native.blade,
                                    *support::Catalog()));
  Ok(items::ReadInventoryGripStats(weapon.grip, native.grip,
                                   *support::Catalog()));
  for (std::size_t i = 0; i < native.gems.size(); ++i) {
    if (native.gems[i]) {
      Ok(items::ReadInventoryGemStats(weapon.gems[i], *native.gems[i],
                                      *support::Catalog()));
    }
  }
  weapon.name = native.name;
  weapon.drop_rate = 255;
  return weapon;
}

void CheckLootGemAttributes(const std::optional<items::GemItem>& gem,
                            const items::Attributes& expected) {
  if (gem) {
    CHECK(gem->attributes == expected);
  } else {
    FAIL("expected loot gem missing");
  }
}

void CheckAttachedLootGem(const items::InventoryModel& model,
                          items::ItemHandle parent,
                          const std::optional<std::uint16_t>& socket,
                          const items::GemItem& expected) {
  REQUIRE(socket);
  if (!socket) return;
  const auto handle = model.HandleAt(Table::kGem, *socket);
  if (!handle) {
    FAIL("sparse gem missing");
    return;
  }
  const auto* gem = model.Gem(*handle);
  if (gem == nullptr) {
    FAIL("sparse gem missing");
    return;
  }
  CHECK(*gem == expected);
  CHECK(Take(model.Parent(*handle)) == parent);
  CHECK_FALSE(loot::CanClaimStagedItem(support::Model(), *handle, model));
}

void CheckDeliveredParts(const items::InventoryModel& model,
                         const items::WeaponItem& weapon,
                         const items::LootedWeapon& expected) {
  const auto blade_handle = model.HandleAt(Table::kBlade, weapon.blade);
  const auto grip_handle = model.HandleAt(Table::kGrip, weapon.grip);
  const auto* blade = blade_handle ? model.Blade(*blade_handle) : nullptr;
  const auto* grip = grip_handle ? model.Grip(*grip_handle) : nullptr;
  if (!blade || !grip) {
    FAIL("delivered weapon part missing");
    return;
  }
  CHECK(*blade == expected.blade);
  CHECK(*grip == expected.grip);
}

void Fill(items::InventoryModel& model, Table table) {
  for (std::size_t i = 0; i < model.Policy().Capacity(table); ++i) {
    switch (table) {
      case Table::kWeapon: {
        auto weapon = support::Weapon();
        weapon.gems.clear();
        Take(loot::StageWeapon(weapon, model));
        break;
      }
      case Table::kBlade:
        Take(model.Add(support::Blade()));
        break;
      case Table::kGrip:
        Take(model.Add(support::Grip()));
        break;
      case Table::kGem:
        Take(model.Add(support::Gem()));
        break;
      case Table::kShield: {
        auto shield = support::Shield();
        shield.gems.clear();
        Take(loot::StageShield(shield, model));
        break;
      }
      default:
        FAIL("unsupported full-table fixture");
    }
  }
}

items::InventoryModel::Catalog NativeDropCatalog() {
  const auto source = support::Catalog()->Definitions();
  std::vector<VS::Content::ItemDefinition> definitions(source.begin(),
                                                       source.end());
  definitions.push_back(
      {.id = "blade.practice", .kind = VS::Content::ItemKind::kBlade});
  definitions.push_back(
      {.id = "consumable.tonic", .kind = VS::Content::ItemKind::kConsumable});
  return std::make_shared<const VS::Content::ItemCatalog>(
      Take(VS::Content::ItemCatalog::Create(std::move(definitions))));
}

VS::Content::RoomLoot AuthoredLoot() {
  namespace content = VS::Content;
  content::RoomLootBlade blade{.item = 1,
                               .weapon_model = 2,
                               .category = 1,
                               .max_dp = 50,
                               .max_pp = 100,
                               .dp = 40,
                               .pp = 10,
                               .strength = 513,
                               .intelligence = -300,
                               .agility = 256,
                               .cost = 4,
                               .damage_type = 1,
                               .recovery_delay = 300,
                               .range = 2,
                               .attack_shape = 3,
                               .attack_angle = 20,
                               .material = 3};
  content::RoomLootGrip grip{.item = 96,
                             .category = 1,
                             .gem_slots = 3,
                             .strength = 400,
                             .intelligence = -500};
  content::RoomLootGem gem{.item = 261,
                           .gem_effects = 1,
                           .strength = -301,
                           .intelligence = 700,
                           .agility = 257};
  content::RoomLootArmor armor{.item = 143,
                               .weapon_model = 1,
                               .category = 2,
                               .max_dp = 40,
                               .dp = 30,
                               .strength = 500,
                               .agility = -600,
                               .material = 4};
  content::RoomLoot loot;
  loot.weapon =
      content::RoomLootWeapon{.difficulty_flags = 3,
                              .blade = blade,
                              .grip = grip,
                              .gems = {std::nullopt, std::nullopt, gem},
                              .name = {'W', 0xE7}};
  loot.blade = content::RoomLootPart<content::RoomLootBlade>{3, blade};
  loot.grip = content::RoomLootPart<content::RoomLootGrip>{3, grip};
  loot.armor = {std::nullopt,
                content::RoomLootPart<content::RoomLootArmor>{2, armor}};
  armor.item = 207;
  loot.accessory = content::RoomLootPart<content::RoomLootArmor>{3, armor};
  armor.item = 127;
  armor.category = 1;
  armor.gem_slots = 3;
  loot.shield = content::RoomLootShield{
      .difficulty_flags = 3, .shield = armor, .gems = {gem, std::nullopt, gem}};
  loot.gem = content::RoomLootPart<content::RoomLootGem>{3, gem};
  loot.items = {
      std::nullopt,
      content::RoomLootItem{.item = 323, .difficulty_flags = 3, .count = 5}};
  return loot;
}
}  // namespace

TEST_CASE("Loot staging retains wide native part values",
          "[loot-native][loot-staging][F02846][F02847][F02848][F02850]") {
  auto model = support::Model();
  auto blade_source = support::Blade(14);
  blade_source.material = "material.damascus";
  blade_source.durability = {0x1234, 0x2345, 120, 240};
  auto grip_source = support::Grip();
  grip_source.definition = "grip.item-97";
  grip_source.gem_capacity = 2;
  const auto gem_source = support::Gem(262);
  auto armor_source = support::Armor(144);
  armor_source.material = "material.silver";
  armor_source.durability = {300, 400, 50, 90};
  armor_source.worn_limb = 2;
  const auto blade = Take(loot::StageBlade(blade_source, model));
  const auto grip = Take(loot::StageGrip(grip_source, model));
  const auto gem = Take(loot::StageGem(gem_source, model));
  const auto armor = Take(loot::StageArmor(armor_source, model));
  const auto* blade_value = model.Blade(blade);
  const auto* grip_value = model.Grip(grip);
  const auto* gem_value = model.Gem(gem);
  const auto* armor_item = model.Armor(armor);
  if (!blade_value || !grip_value || !gem_value || !armor_item) {
    FAIL("staged part missing");
    return;
  }
  CHECK(*blade_value == blade_source);
  CHECK(*grip_value == grip_source);
  CHECK(*gem_value == gem_source);
  armor_source.worn_limb = items::kNotWorn;
  CHECK(*armor_item == armor_source);
}

TEST_CASE("Loot weapon delivery preserves sparse sockets and checked parents",
          "[loot-native][loot-staging][F02849]") {
  auto model = support::Model();
  const auto source = support::Weapon();
  const auto handle = Take(loot::StageWeapon(source, model));
  const auto* weapon = model.Weapon(handle);
  if (weapon == nullptr) {
    FAIL("weapon delivery missing");
    return;
  }
  CHECK(weapon->name == source.name);
  CheckDeliveredParts(model, *weapon, source);
  REQUIRE(weapon->gems[0]);
  CHECK_FALSE(weapon->gems[1]);
  CheckAttachedLootGem(model, handle, weapon->gems[2], support::Gem(262));
}

TEST_CASE("Loot delivery rolls every table back when a weapon cannot fit",
          "[loot-native][loot-staging][F02849]") {
  const auto full_table =
      GENERATE(Table::kWeapon, Table::kBlade, Table::kGrip, Table::kGem);
  auto model = support::Model();
  Fill(model, full_table);
  const auto sentinel = Take(model.Add(support::Misc()));
  const auto before = model.State();
  CHECK_FALSE(loot::StageWeapon(support::Weapon(), model));
  CHECK(model.State() == before);
  CHECK(model.Check(sentinel));
}

TEST_CASE("Loot shield staging keeps sparse sockets without slot-byte flags",
          "[loot-native][loot-staging][F02851]") {
  auto model = support::Model();
  auto source = support::Shield();
  source.shield.worn_limb = 7;
  const auto handle = Take(loot::StageShield(source, model));
  const auto* shield = model.Shield(handle);
  if (shield == nullptr) {
    FAIL("shield delivery missing");
    return;
  }
  CHECK_FALSE(shield->gems[1]);
  const auto& socket = shield->gems[2];
  REQUIRE(socket);
  if (!socket) return;
  const auto gem = model.HandleAt(Table::kGem, *socket);
  if (!gem) {
    FAIL("shield gem missing");
    return;
  }
  CHECK(Take(model.Parent(*gem)) == handle);
  source.shield.worn_limb = items::kNotWorn;
  CHECK(shield->base == source.shield);
}

TEST_CASE("Loot shield delivery rolls back a full parent or gem table",
          "[loot-native][loot-staging][F02851]") {
  const auto full_table = GENERATE(Table::kShield, Table::kGem);
  auto model = support::Model();
  Fill(model, full_table);
  const auto before = model.State();
  CHECK_FALSE(loot::StageShield(support::Shield(), model));
  CHECK(model.State() == before);
}

TEST_CASE("Loot refuses excess sockets without allocating partial equipment",
          "[loot-native][loot-staging]") {
  auto model = support::Model();
  auto weapon = support::Weapon();
  weapon.gems.push_back(std::nullopt);
  auto shield = support::Shield();
  shield.gems.push_back(support::Gem());
  const auto before = model.State();
  CHECK_FALSE(loot::StageWeapon(weapon, model));
  CHECK_FALSE(loot::StageShield(shield, model));
  CHECK(model.State() == before);
}

TEST_CASE("Loot delivery rolls back when only the first sparse gem fits",
          "[loot-native][loot-staging]") {
  auto policy = items::kCarriedPolicy;
  policy.capacities[static_cast<std::size_t>(Table::kGem)] = 1;
  auto model = support::Model(policy);
  const auto held = Take(model.Add(support::Misc()));
  const auto before = model.State();
  CHECK_FALSE(loot::StageWeapon(support::Weapon(), model));
  CHECK(model.State() == before);
  CHECK_FALSE(loot::StageShield(support::Shield(), model));
  CHECK(model.State() == before);
  CHECK(model.Check(held));
}

TEST_CASE("Loot handles address slots beyond a byte and reject reused slots",
          "[loot-native][loot-staging]") {
  auto policy = items::kCarriedPolicy;
  policy.capacities[static_cast<std::size_t>(Table::kGem)] = 300;
  auto model = support::Model(policy);
  std::optional<items::ItemHandle> last;
  for (std::size_t i = 0; i < 300; ++i) {
    last = Take(loot::StageGem(support::Gem(), model));
  }
  if (!last) FAIL("missing wide gem slot");
  CHECK(last->slot > 255);
  CHECK(model.Gem(*last) != nullptr);
  Ok(model.Remove(*last));
  const auto replacement = Take(loot::StageGem(support::Gem(262), model));
  CHECK(replacement.slot == last->slot);
  CHECK_FALSE(model.Check(*last));
  CHECK(model.Check(replacement));
}

TEST_CASE("Loot staging keeps separate stacks while claiming merges natively",
          "[loot-native][loot-staging][F02852]") {
  auto staged = support::Model();
  const auto first = Take(loot::StageMiscItem({3, support::Misc(3)}, staged));
  const auto second = Take(loot::StageMiscItem({3, support::Misc(4)}, staged));
  CHECK(first != second);
  auto target = support::Model();
  const auto held = Take(target.Add(support::Misc(90)));
  CHECK(Take(loot::ClaimStagedItem(target, first, staged)) == held);
  CHECK(Take(loot::ClaimStagedItem(target, second, staged)) == held);
  const auto* stack = target.Misc(held);
  if (stack == nullptr) FAIL("receiving stack missing");
  CHECK(stack->count == 97);
  CHECK(staged.State().misc.empty());
  CHECK_FALSE(staged.Check(first));
}

TEST_CASE("Refused loot claims roll back stack merges and source removal",
          "[loot-native][loot-staging]") {
  auto policy = items::kCarriedPolicy;
  policy.capacities[static_cast<std::size_t>(Table::kMisc)] = 2;
  auto target = support::Model(policy);
  const auto held = Take(target.Add(support::Misc(90)));
  Take(target.Add(support::Misc(1, 324)));
  auto staged = support::Model();
  const auto incoming = Take(staged.Add(support::Misc(25)));
  const auto before = target.State();
  const auto original = staged.State();
  CHECK_FALSE(loot::CanClaimStagedItem(target, incoming, staged));
  CHECK_FALSE(loot::ClaimStagedItem(target, incoming, staged));
  CHECK(target.State() == before);
  CHECK(staged.State() == original);
  CHECK(target.Check(held));
  CHECK(staged.Check(incoming));
}

TEST_CASE("Loot claims reject stale and foreign handles without owner changes",
          "[loot-native][loot-staging]") {
  auto source = support::Model();
  const auto item = Take(source.Add(support::Blade()));
  auto other = source;
  auto target = support::Model();
  const auto held = Take(target.Add(support::Misc()));
  const auto before = target.State();
  CHECK_FALSE(loot::ClaimStagedItem(target, item, other));
  Ok(source.Remove(item));
  const auto replacement = Take(source.Add(support::Blade(2)));
  CHECK_FALSE(loot::ClaimStagedItem(target, item, source));
  CHECK(source.Check(replacement));
  CHECK(target.State() == before);
  CHECK(target.Check(held));
}

TEST_CASE("Loot claim preserves sparse assemblies and invalidates their source",
          "[loot-native][loot-staging]") {
  auto source = support::Model();
  const auto item = Take(loot::StageWeapon(support::Weapon(), source));
  auto target = support::Model();
  const auto delivered = Take(loot::ClaimStagedItem(target, item, source));
  const auto* weapon = target.Weapon(delivered);
  if (weapon == nullptr) FAIL("claimed weapon missing");
  CHECK_FALSE(weapon->gems[1]);
  REQUIRE(weapon->gems[2]);
  CHECK(source.State().weapons.empty());
  CHECK(source.State().blades.empty());
  CHECK(source.State().gems.empty());
  CHECK_FALSE(source.Check(item));
}

TEST_CASE(
    "Live loot staging returns native handles without replacing its owner",
    "[loot-native][loot-staging][live]") {
  LiveStageFixture fixture;
  const auto held = Take(fixture.staged.Add(support::Misc()));
  const auto source = support::Weapon();
  const auto staged = loot::Live::StageWeapon(&source);
  if (!staged) FAIL("live weapon staging failed");
  CHECK(fixture.staged.Weapon(*staged) != nullptr);
  CHECK(fixture.staged.Check(held));
  const auto before = fixture.staged.State();
  CHECK_FALSE(loot::Live::StageWeapon(nullptr));
  CHECK(fixture.staged.State() == before);
}

TEST_CASE("Enemy drops retain wide native attributes and sparse sockets",
          "[loot-native][loot-drops]") {
  const auto source = EnemyWeapon();
  items::LootedWeapon dropped;
  Draw random;
  REQUIRE(
      items::RollEnemyWeaponDrop(dropped, source, random, *support::Catalog()));
  CHECK(dropped.blade.attributes == support::Blade().attributes);
  CHECK(dropped.grip.attributes == support::Grip().attributes);
  CHECK_FALSE(dropped.gems[1]);
  REQUIRE(dropped.gems[2]);
  CheckLootGemAttributes(dropped.gems[2], support::Gem(262).attributes);
  auto staged = support::Model();
  CHECK(loot::StageWeapon(dropped, staged));
  CHECK(random.count == 1);
}

TEST_CASE(
    "Enemy drop conversion fails atomically and clears old sockets on reuse",
    "[loot-native][loot-drops]") {
  auto source = EnemyWeapon();
  auto dropped = support::Weapon();
  const auto before = dropped;
  Draw random;
  source.gems[2].id = 600;
  CHECK_FALSE(
      items::RollEnemyWeaponDrop(dropped, source, random, *support::Catalog()));
  CHECK(dropped == before);
  source.gems[2] = {};
  REQUIRE(
      items::RollEnemyWeaponDrop(dropped, source, random, *support::Catalog()));
  CHECK_FALSE(dropped.gems[2]);
  source.drop_rate = 0;
  const auto successful = dropped;
  CHECK_FALSE(
      items::RollEnemyWeaponDrop(dropped, source, random, *support::Catalog()));
  CHECK(dropped == successful);
}

TEST_CASE("Enemy shield drops preserve native base values and socket positions",
          "[loot-native][loot-drops]") {
  const auto native = support::Shield();
  items::ShieldLoadout source;
  source.drop_rate = 255;
  Ok(items::ReadInventoryArmorStats(source.base, native.shield,
                                    *support::Catalog()));
  Ok(items::ReadInventoryGemStats(source.gems[2], support::Gem(262),
                                  *support::Catalog()));
  Draw random;
  items::LootedShield dropped;
  REQUIRE(
      items::RollEnemyShieldDrop(dropped, source, random, *support::Catalog()));
  CHECK(dropped.shield.attributes == native.shield.attributes);
  CHECK_FALSE(dropped.gems[0]);
  CHECK_FALSE(dropped.gems[1]);
  REQUIRE(dropped.gems[2]);
  CheckLootGemAttributes(dropped.gems[2], support::Gem(262).attributes);
  auto staged = support::Model();
  CHECK(loot::StageShield(dropped, staged));
}

TEST_CASE("Script item drops resolve stable native definitions before staging",
          "[loot-native][loot-drops]") {
  items::BattleLoot dropped;
  const std::array<items::MiscItemStack, 2> stacks{{{323, 4}, {458, 1}}};
  REQUIRE(items::CopyGuaranteedEnemyItemDrops(dropped, stacks,
                                              *support::Catalog()));
  CHECK(dropped.misc[0].item == support::Misc(4));
  CHECK(dropped.misc[1].item == support::Misc(1, 458));
  auto staged = support::Model();
  CHECK(loot::StageMiscItem(dropped.misc[0], staged));
  CHECK(loot::StageMiscItem(dropped.misc[1], staged));
}

TEST_CASE(
    "Chest conversion retains native attributes and sparse authored sockets",
    "[loot-native][loot-chest]") {
  const auto native =
      Take(items::ChestLoot(AuthoredLoot(), support::Catalog()));
  CHECK(native.weapon.blade.attributes == support::Blade().attributes);
  CHECK(native.weapon.blade.recovery_delay == 300);
  CHECK(native.weapon.grip.attributes == support::Grip().attributes);
  CHECK(native.weapon.blade.material == "material.bronze");
  CHECK_FALSE(native.weapon.gems[0]);
  CHECK_FALSE(native.weapon.gems[1]);
  CheckLootGemAttributes(native.weapon.gems[2], support::Gem().attributes);
  CHECK(static_cast<std::uint8_t>(native.weapon.name[1]) == 0xE7);
}

TEST_CASE("Chest conversion preserves part identity and empty authored rows",
          "[loot-native][loot-chest]") {
  const auto native =
      Take(items::ChestLoot(AuthoredLoot(), support::Catalog()));
  CHECK(native.blade.blade.definition == "blade.item-1");
  CHECK(native.grip.grip.definition == "grip.item-96");
  CHECK(native.armor[0].armor.definition.empty());
  CHECK(native.armor[1].armor.definition == "helm.item-143");
  CHECK(native.accessory.armor.definition == "accessory.item-207");
  CHECK(native.shield.shield.definition == "shield.item-127");
  CHECK(native.gem.gem.definition == "gem.item-261");
  CHECK(native.misc[0].item.definition.empty());
  CHECK(native.misc[1].item == support::Misc(5));
}

TEST_CASE("Native-only chest parts and stacks survive staging and claiming",
          "[loot-native][loot-chest][native-item-drops]") {
  const auto catalog = NativeDropCatalog();
  auto chest = AuthoredLoot();
  if (!chest.weapon) FAIL("missing weapon fixture");
  chest.weapon->blade.item = 0;
  chest.weapon->blade.definition = "blade.practice";
  chest.items = {VS::Content::RoomLootItem{
      .difficulty_flags = 3, .count = 4, .definition = "consumable.tonic"}};
  const auto native = Take(items::ChestLoot(chest, catalog));
  auto staged =
      Take(items::InventoryModel::Create(catalog, items::kCarriedPolicy));
  auto target =
      Take(items::InventoryModel::Create(catalog, items::kCarriedPolicy));
  const auto weapon = Take(loot::StageWeapon(native.weapon, staged));
  const auto stack = Take(loot::StageMiscItem(native.misc[0], staged));
  Take(loot::ClaimStagedItem(target, weapon, staged));
  Take(loot::ClaimStagedItem(target, stack, staged));
  CHECK(target.State().blades.at(0).item.definition == "blade.practice");
  CHECK(target.State().misc.at(0).item ==
        items::MiscItem{"consumable.tonic", 4});
  CHECK_FALSE(staged.Check(weapon));
  CHECK_FALSE(staged.Check(stack));
  CHECK_FALSE(target.ToInventoryRecords());
}

TEST_CASE(
    "Added guaranteed items leave the random result and draw count intact",
    "[loot-native][drop-rules][native-item-drops]") {
  const auto catalog = NativeDropCatalog();
  items::BattleLoot result;
  Draw random;
  const items::MiscItemDrop candidate{.drop_rate = 255,
                                      .definition = "consumable.tonic"};
  const std::vector<items::MiscItemStack> stacks{
      {323, 2}, {}, {.count = 4, .definition = "consumable.tonic"}};
  REQUIRE(items::CopyGuaranteedEnemyItemDrops(result, stacks, *catalog));
  REQUIRE(items::RollEnemyItemDrop(result, candidate, random, *catalog));
  CHECK(random.count == 1);
  REQUIRE(result.misc.size() == 4);
  CHECK(result.misc[1] == items::LootedItem{});
  CHECK(result.misc[2].item == items::MiscItem{"consumable.tonic", 4});
  CHECK(result.misc[3].item == items::MiscItem{"consumable.tonic", 1});
  CHECK_FALSE(items::CopyGuaranteedEnemyItemDrops(result, {}, *catalog));
  REQUIRE(result.misc.size() == 3);
  CHECK(result.misc[2].item == items::MiscItem{"consumable.tonic", 1});
}

TEST_CASE("Authored chest equipment stages and claims without legacy records",
          "[loot-native][loot-chest]") {
  const auto native =
      Take(items::ChestLoot(AuthoredLoot(), support::Catalog()));
  auto staged = support::Model();
  auto target = support::Model();
  const auto item = Take(loot::StageWeapon(native.weapon, staged));
  const auto claimed = Take(loot::ClaimStagedItem(target, item, staged));
  const auto* weapon = target.Weapon(claimed);
  if (weapon == nullptr) FAIL("claimed chest weapon missing");
  const auto blade = target.HandleAt(Table::kBlade, weapon->blade);
  if (!blade || target.Blade(*blade) == nullptr) {
    FAIL("claimed chest blade missing");
    return;
  }
  CHECK(target.Blade(*blade)->attributes == native.weapon.blade.attributes);
  CHECK_FALSE(weapon->gems[0]);
  CHECK_FALSE(weapon->gems[1]);
  CHECK(weapon->gems[2]);
  CHECK_FALSE(staged.Check(item));
}

TEST_CASE(
    "Chest conversion refuses unknown definitions and unrepresentable fields",
    "[loot-native][loot-chest]") {
  const auto defect = GENERATE(0, 1, 2, 3, 4, 5);
  auto authored = AuthoredLoot();
  if (!authored.weapon) FAIL("fixture weapon missing");
  switch (defect) {
    case 0:
      authored.weapon->blade.item = 600;
      break;
    case 1:
      authored.weapon->grip.item = 1;
      break;
    case 2:
      authored.weapon->blade.material = 8;
      break;
    case 3:
      authored.weapon->blade.weapon_model = 256;
      break;
    case 4:
      authored.weapon->blade.classes[0] = 128;
      break;
    case 5:
      authored.weapon->name.resize(items::kNameBytes + 1);
      break;
    default:
      FAIL("unknown chest fixture defect");
      return;
  }
  const auto result = items::ChestLoot(authored, support::Catalog());
  REQUIRE_FALSE(result);
  if (!result) CHECK_FALSE(result.error().empty());
}

TEST_CASE("Chest conversion refuses socket overflow and recovers on re-entry",
          "[loot-native][loot-chest]") {
  auto authored = AuthoredLoot();
  if (!authored.weapon) FAIL("fixture weapon missing");
  authored.weapon->grip.gem_slots = 1;
  CHECK_FALSE(items::ChestLoot(authored, support::Catalog()));
  authored.weapon->grip.gem_slots = 3;
  CHECK(items::ChestLoot(authored, support::Catalog()));
  authored.weapon->gems.push_back(std::nullopt);
  CHECK_FALSE(items::ChestLoot(authored, support::Catalog()));
  CHECK_FALSE(items::ChestLoot(AuthoredLoot(), {}));
}

TEST_CASE("A refused chest conversion leaves the current room intact",
          "[loot-native][loot-chest]") {
  VS::test_support::ScopedRoomInstance current(
      VS::test_support::ContainerRoom(1));
  auto* const previous = VS::Field::CurrentRoomInstance();
  auto room = VS::test_support::ContainerRoom(1);
  room.gameplay.loot = AuthoredLoot();
  if (!room.gameplay.loot->weapon) FAIL("fixture weapon missing");
  room.gameplay.loot->weapon->grip.gem_slots = 1;
  CHECK_THROWS_AS(VS::Field::InstallCurrentRoom(room, support::Catalog()),
                  std::invalid_argument);
  CHECK(VS::Field::CurrentRoomInstance() == previous);
  CHECK(current.Chests().front().loot.weapon.blade.definition.empty());
  room.gameplay.loot->weapon->grip.gem_slots = 3;
  auto& loaded = VS::Field::InstallCurrentRoom(room, support::Catalog());
  REQUIRE(loaded.chests.size() == 1);
  CHECK(loaded.chests.front().loot.weapon.blade.attributes ==
        support::Blade().attributes);
}
