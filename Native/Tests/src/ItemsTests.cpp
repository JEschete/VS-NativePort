#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/ModuleData.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomGameplay.hpp"
#include "Core/Log.hpp"
#include "Event/ScriptVmLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Items/ChestLoot.hpp"
#include "Items/EquipmentAffinity.hpp"
#include "Items/EquipmentLive.hpp"
#include "Items/EquipmentStats.hpp"
#include "Items/EquipmentWear.hpp"
#include "Items/Inventory.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/ItemRecords.hpp"
#include "Items/ItemRecordsLive.hpp"
#include "Items/Loot.hpp"
#include "Items/LootLive.hpp"
#include "Items/LootLiveState.hpp"
#include "Items/Recovery.hpp"
#include "Legacy/Psx.hpp"
#include "State/ScriptFlagsLive.hpp"
#include "TestSupport/BattleCatalogRoot.hpp"
#include "TestSupport/Inventory.hpp"
#include "TestSupport/RoomInstances.hpp"

namespace {
namespace items = VS::Items;
namespace inv = VS::Items::Inventory;
namespace live = VS::Items::Live;
using items::ItemCategory;
using items::ItemsStatus;
using VS::test_support::InventoryCatalog;
using VS::test_support::InventoryHandle;
using VS::test_support::InventoryOk;
using VS::test_support::InventoryValue;

// ---------------------------------------------------------------------------
// Scripted hosts.

struct Notice {
  std::int32_t label{};
  std::int32_t stat{};
  items::StatChange change{};
  friend bool operator==(const Notice&, const Notice&) = default;
};

// A bounded draw past the scripted ones fails every chance.
constexpr std::int32_t kNoDraw = 255;
constexpr std::int32_t kGrowthBound = 256;

class ScriptedHost final : public items::EquipmentGrowthHost {
 public:
  ScriptedHost() = default;
  explicit ScriptedHost(std::vector<std::int32_t> draws)
      : draws_(std::move(draws)) {}

  std::int32_t NextBounded(std::int32_t bound) override {
    bounds.push_back(bound);
    return Next(kNoDraw);
  }
  std::int32_t NextAveraged(std::int32_t bound) override {
    averaged_bounds.push_back(bound);
    return Next(0);
  }
  void QueueStatChange(std::int32_t label, std::int32_t stat,
                       items::StatChange change) override {
    notices.push_back({label, stat, change});
  }

  std::vector<std::int32_t> bounds;
  std::vector<std::int32_t> averaged_bounds;
  std::vector<Notice> notices;

 private:
  std::int32_t Next(std::int32_t exhausted) {
    return next_ < draws_.size() ? draws_[next_++] : exhausted;
  }

  std::vector<std::int32_t> draws_;
  std::size_t next_ = 0;
};

class FakeStatusHost final : public items::EquipStatusHost {
 public:
  explicit FakeStatusHost(std::int32_t initial) : statuses(initial) {}

  std::int32_t AshleyStatuses() override {
    ++reads;
    return statuses;
  }
  void QueueStatusLabels(std::int32_t ended) override {
    labels.push_back(ended);
    statuses |= added_on_label;
  }
  void RemoveStatuses(std::int32_t ended) override {
    removed.push_back(ended);
    statuses &= ~ended;
  }

  std::int32_t statuses{};
  // Statuses a label callback adds before the removal reads them again.
  std::int32_t added_on_label{};
  std::int32_t reads{};
  std::vector<std::int32_t> labels;
  std::vector<std::int32_t> removed;
};

class FakeLootFlow final : public items::LootList, public items::LootFlowHost {
 public:
  bool ReserveEntry() override {
    calls.emplace_back("reserve");
    return can_reserve;
  }
  void PushReservedEntry(std::int32_t dropper,
                         const items::BattleLoot& loot) override {
    calls.emplace_back("push");
    droppers.push_back(dropper);
    pushed.push_back(loot);
  }
  void ReleaseReservedEntry() override { calls.emplace_back("release"); }
  bool HasEntryFrom(std::int32_t dropper) const override {
    return std::find(listed.begin(), listed.end(), dropper) != listed.end();
  }
  bool IsEmpty() const override { return empty && pushed.empty(); }
  void Clear() override { calls.emplace_back("clear"); }

  std::int32_t RewardStage() override { return reward_stage; }
  void OpenEnemyLootList() override { calls.emplace_back("open-enemy"); }
  void BeginPendingAbilityReward() override {
    calls.emplace_back("ability-reward");
  }
  void WaitForPostActionMovement() override { calls.emplace_back("wait"); }
  void OpenScriptedLootList() override { calls.emplace_back("open-scripted"); }
  void ResumeAfterRewards() override { calls.emplace_back("resume"); }
  void ResetLootPaging() override { calls.emplace_back("reset-paging"); }

  bool can_reserve = true;
  bool empty = true;
  std::int32_t reward_stage{};
  std::vector<std::int32_t> listed;
  std::vector<std::string> calls;
  std::vector<std::int32_t> droppers;
  std::vector<items::BattleLoot> pushed;
};

class FakeChestHost final : public items::ChestStateHost {
 public:
  bool ScriptFlag(std::int16_t flag) override {
    queried.push_back(flag);
    return std::find(set_flags.begin(), set_flags.end(), flag) !=
           set_flags.end();
  }
  void FinishLidRotation(std::int16_t lid_rotation_id) override {
    lids.push_back(lid_rotation_id);
  }
  void SetTilePassability(const items::TreasureChest& chest,
                          std::uint8_t passability) override {
    passabilities.emplace_back(chest.tile_x, passability);
  }

  std::vector<std::int16_t> set_flags;
  std::vector<std::int16_t> queried;
  std::vector<std::int16_t> lids;
  std::vector<std::pair<std::int16_t, std::uint8_t>> passabilities;
};

// Collects the "items" channel warnings while it lives.
struct ItemsWarnings {
  std::vector<std::string> messages;
  VS::Core::LogObserver saved =
      VS::Core::SetLogObserver([this](const VS::Core::LogRecord& record) {
        if (record.channel == "items") {
          CHECK(record.level == VS::Core::LogLevel::Warn);
          messages.emplace_back(record.message);
        }
      });

  ItemsWarnings() = default;
  ItemsWarnings(const ItemsWarnings&) = delete;
  ItemsWarnings& operator=(const ItemsWarnings&) = delete;
  ItemsWarnings(ItemsWarnings&&) = delete;
  ItemsWarnings& operator=(ItemsWarnings&&) = delete;
  ~ItemsWarnings() { VS::Core::SetLogObserver(std::move(saved)); }
};

// Ashley's native inventory and battle actor for one test.
struct LiveItemsState {
  VS::test_support::LiveInventoryScope inventory_scope;
  VS::Battle::Actor* saved_character = VS::Battle::characterState;
  VS::Battle::Actor actor{};
  VS::Battle::ActorStats stats{};

  LiveItemsState() {
    actor.stats = &stats;
    VS::Battle::characterState = &actor;
  }
  LiveItemsState(const LiveItemsState&) = delete;
  LiveItemsState& operator=(const LiveItemsState&) = delete;
  LiveItemsState(LiveItemsState&&) = delete;
  LiveItemsState& operator=(LiveItemsState&&) = delete;
  ~LiveItemsState() { VS::Battle::characterState = saved_character; }
};

// ---------------------------------------------------------------------------
// Record fixtures.

// A part whose ratings step from `rating`: classes rating + i, affinities
// rating - i, strength rating, intelligence 2 * rating, agility -rating.
items::EquipmentPart MakePart(std::uint16_t id, std::int8_t rating) {
  items::EquipmentPart part{};
  part.id = id;
  part.import_model = 249;
  part.category = 3;
  part.strength = static_cast<std::int16_t>(rating);
  part.intelligence = static_cast<std::int16_t>(2 * rating);
  part.agility = static_cast<std::int16_t>(-rating);
  part.current_dp = 300;
  part.max_dp = 400;
  part.current_pp = 50;
  part.max_pp = 90;
  part.damage_type = 1;
  part.cost_type = 2;
  part.cost = 12;
  part.material = 4;
  part.recovery_delay = 9;
  part.gem_slots = 2;
  part.range = {10, 20, 30, 0x2D};
  part.types = {1, -2, 3, -4};
  for (std::size_t i = 0; i < items::kPartClassSlots; ++i) {
    const auto step = static_cast<int>(i);
    part.classes[i] = static_cast<std::int8_t>(rating + step);
    part.affinities[i] = static_cast<std::int8_t>(rating - step);
  }
  return part;
}

items::ItemName Name(char letter) {
  items::ItemName name{};
  std::fill(name.begin(), name.end() - 1, letter);
  return name;
}

// Totals that step by `step` from `start`.
struct Ramp {
  std::int16_t start{};
  std::int16_t step{};
  [[nodiscard]] std::int16_t At(std::size_t i) const {
    return static_cast<std::int16_t>(start + step * static_cast<int>(i));
  }
};

items::ClassAffinityCurrent RampCurrent(Ramp classes, Ramp affinities) {
  items::ClassAffinityCurrent current{};
  for (auto row : {items::kEffectiveRow, items::kEquipmentRow}) {
    for (std::size_t i = 0; i < items::kClassCount; ++i) {
      current.classes[row][i] = classes.At(i);
    }
    for (std::size_t i = 0; i < items::kAffinityCount; ++i) {
      current.affinities[row][i] = affinities.At(i);
    }
  }
  return current;
}

items::ClassAffinityBaseline RampBaseline(Ramp classes, Ramp affinities) {
  items::ClassAffinityBaseline baseline{};
  for (std::size_t i = 0; i < items::kClassCount; ++i) {
    baseline.classes[i] = classes.At(i);
  }
  for (std::size_t i = 0; i < items::kAffinityCount; ++i) {
    baseline.affinities[i] = static_cast<std::uint16_t>(affinities.At(i));
  }
  return baseline;
}

items::WeaponSpawnLoadout MakeWeaponSpawn() {
  items::WeaponSpawnLoadout spawn{};
  spawn.blade = MakePart(11, 3);
  spawn.grip = MakePart(22, -1);
  spawn.grip.types = {5, 6, 7, 8};
  spawn.gems = {MakePart(31, 0), MakePart(32, 1), MakePart(33, 2)};
  spawn.material = 6;
  spawn.drop_rate = 77;
  spawn.inventory_item =
      items::ItemHandle{items::InventoryTable::kWeapon, 257, 1, 1};
  spawn.name = Name('W');
  return spawn;
}

items::ShieldSpawnLoadout MakeShieldSpawn() {
  items::ShieldSpawnLoadout spawn{};
  spawn.base = MakePart(41, 4);
  spawn.base.types = {-1, 2, -3, 4};
  spawn.gems = {MakePart(51, 1), items::EquipmentPart{}, MakePart(53, -2)};
  spawn.material = 3;
  spawn.drop_rate = 12;
  spawn.inventory_item =
      items::ItemHandle{items::InventoryTable::kShield, 299, 1, 1};
  return spawn;
}

items::BladeItem MakeInventoryBlade(std::uint8_t id) {
  items::BladeItem blade{};
  blade.definition = VS::test_support::ItemDefinition(id);
  blade.model = 0xF9;
  blade.category = 2;
  blade.durability = {310, 410, 51, 91};
  blade.attributes = {3, -6, 1};
  blade.cost = 13;
  blade.damage_type = 2;
  blade.cost_type = 1;
  blade.source_flags = 7;
  blade.recovery_delay = 0x1234;
  blade.range = {1, 2, 3, 0x2C};
  blade.classes = {1, 2, 3, 4, 5, 6, 0, 0};
  blade.affinities = {-1, -2, -3, -4, -5, -6, -7, 0};
  blade.material = "material.damascus";
  return blade;
}

items::ArmorItem MakeInventoryArmor(std::uint8_t id) {
  auto armor = VS::test_support::InventoryArmor(id);
  armor.model = 0x83;
  armor.durability = {450, 500, 20, 60};
  armor.gem_capacity = 1;
  armor.attributes = {4, -4, 2};
  armor.types = {2, -2, 1, -1};
  armor.classes = {3, -3, 2, -2, 1, -1, 0, 0};
  armor.affinities = {4, -4, 3, -3, 2, -2, 1, 0};
  armor.material = "material.hagane";
  return armor;
}

items::GemItem MakeInventoryGem(std::uint16_t id, std::uint8_t effects) {
  items::GemItem gem{};
  gem.definition = VS::test_support::ItemDefinition(id);
  gem.effects = effects;
  gem.attributes = {1, 2, 3};
  gem.classes = {1, 2, 3, 4, 5, 6, 0, 0};
  gem.affinities = {-1, -2, -3, -4, -5, -6, -7, 0};
  return gem;
}

// One weapon (blade 1, grip 2, gems 3 and 5), one shield (gems 3 and 5 under
// the shield flag), an armour piece and a misc stack.
items::InventoryModel MakeInventory() {
  items::InventoryState state;
  auto blade = MakeInventoryBlade(17);
  blade.category = 5;
  blade.range = {254, 20, 30, 0x2D};
  auto grip = VS::test_support::InventoryGrip();
  grip.attributes = {-2, 5, -9};
  grip.types = {9, -9, 8, -8};
  state.blades = {{0, blade}};
  state.grips = {{1, grip}};
  state.gems = {{2, MakeInventoryGem(261, items::kPpGemEffect)},
                {4, MakeInventoryGem(262, 0)},
                {6, MakeInventoryGem(261, items::kPpGemEffect)},
                {7, MakeInventoryGem(262, 0)}};
  state.armor = {{0, MakeInventoryArmor(143)}, {1, MakeInventoryArmor(207)}};
  state.weapons = {{0,
                    {.blade = 0,
                     .grip = 1,
                     .gems = {2, std::nullopt, 4},
                     .name = Name('W'),
                     .equipped = true}}};
  auto shield = MakeInventoryArmor(127);
  shield.gem_capacity = 3;
  state.shields = {
      {0, {.base = shield, .gems = {6, std::nullopt, 7}, .equipped = true}}};
  state.misc = {{0, {VS::test_support::ItemDefinition(0x150), 7}}};
  return InventoryValue(items::InventoryModel::FromState(
      InventoryCatalog(), items::kCarriedPolicy, std::move(state)));
}

// The equipment of a defender: a shield and six armoured limbs.
items::DefenderEquipment MakeDefender() {
  items::DefenderEquipment defender{};
  defender.shield.base.id = 7;
  for (std::size_t i = 0; i < items::kLimbCount; ++i) {
    auto& limb = defender.limbs[i];
    limb.max_hp = 10;
    limb.notice_label = static_cast<std::int32_t>(0x10 + i);
    limb.armor.armor.id = static_cast<std::uint16_t>(20 + i);
  }
  defender.weapon_drawn = true;
  defender.shows_notices = true;
  return defender;
}

items::WeaponLoadout WeaponWithPpGem() {
  items::WeaponLoadout weapon{};
  weapon.gems[1].gem_effects = items::kPpGemEffect;
  return weapon;
}

items::WeaponLoadout ExpectedWeapon(const items::WeaponSpawnLoadout& spawn) {
  items::WeaponLoadout weapon{};
  weapon.name = spawn.name;
  weapon.blade = spawn.blade;
  weapon.blade.material = 6;
  weapon.grip = spawn.grip;
  weapon.gems = spawn.gems;
  weapon.damage_type_value = 6;
  weapon.risk = 12;
  weapon.recovery_delay = 9;
  weapon.drop_rate = 77;
  weapon.inventory_item = spawn.inventory_item;
  weapon.damage_type = 1;
  weapon.action_type = 2;
  weapon.current_pp = 50;
  weapon.max_pp = 90;
  weapon.current_dp = 300;
  weapon.max_dp = 400;
  weapon.attributes = {5, 5, 10, 10, -5, -5};
  weapon.range = {10, 20, 30, 0x2D};
  weapon.class_affinity = RampCurrent({6, 4}, {6, -4});
  weapon.baseline = RampBaseline({6, 4}, {6, -4});
  return weapon;
}

struct DamageTypeCase {
  std::uint8_t damage_type{};
  std::uint8_t value{};
  ItemsStatus status{};
};

void CheckDamageTypeValues(std::span<const DamageTypeCase> cases) {
  for (const auto& expected : cases) {
    auto spawn = MakeWeaponSpawn();
    spawn.blade.damage_type = expected.damage_type;
    items::WeaponLoadout weapon{};
    weapon.damage_type_value = 0x5A;
    INFO("damage type " << int{expected.damage_type});
    CHECK(items::BuildWeaponStatsFromParts(weapon, spawn) == expected.status);
    CHECK(weapon.damage_type_value == expected.value);
  }
}

// The record ReadInventoryArmorStats makes of MakeInventoryArmor(id).
items::EquipmentPart ReadArmorPart(std::uint8_t id) {
  items::EquipmentPart part{};
  part.id = id;
  part.definition = VS::test_support::ItemDefinition(id);
  part.kind = VS::Content::LegacyItemKind(id);
  part.import_model = 131;
  part.category = VS::test_support::InventoryArmor(id).category;
  part.max_dp = 500;
  part.max_pp = 60;
  part.current_dp = 450;
  part.current_pp = 20;
  part.gem_slots = 1;
  part.strength = 4;
  part.intelligence = -4;
  part.agility = 2;
  part.types = {2, -2, 1, -1};
  part.classes = {3, -3, 2, -2, 1, -1, 0, 0};
  part.affinities = {4, -4, 3, -3, 2, -2, 1, 0};
  part.material = 5;
  part.material_id = "material.hagane";
  return part;
}

// The weapon MakeInventory's weapon 1 assembles.
items::WeaponLoadout ExpectedInventoryWeapon(
    const items::InventoryModel& inventory) {
  items::WeaponLoadout weapon{};
  InventoryOk(items::LoadInventoryWeaponStats(
      weapon, InventoryHandle(inventory, items::InventoryTable::kWeapon),
      inventory));
  return weapon;
}

items::ShieldLoadout ExpectedInventoryShield(
    const items::InventoryModel& inventory) {
  items::ShieldLoadout shield{};
  InventoryOk(items::LoadInventoryShieldStats(
      shield, InventoryHandle(inventory, items::InventoryTable::kShield),
      inventory));
  return shield;
}

items::ArmorLoadout ExpectedInventoryArmor(std::uint8_t id) {
  items::ArmorLoadout armor{};
  items::BuildArmorStatsFromPart(
      armor, {.equipment = ReadArmorPart(id), .material = 5});
  return armor;
}

items::AccessorySpawnLoadout ExpectedInventoryAccessory(std::uint8_t id) {
  items::AccessorySpawnLoadout accessory{};
  items::BuildAccessoryStatsFromPart(accessory,
                                     {.equipment = ReadArmorPart(id)});
  return accessory;
}

template <typename Loadout>
Loadout BuiltFromNothing() {
  Loadout loadout{};
  if constexpr (std::is_same_v<Loadout, items::WeaponLoadout>) {
    CHECK(items::BuildWeaponStatsFromParts(loadout, {}) == ItemsStatus::kOk);
  } else {
    items::BuildShieldStatsFromParts(loadout, {});
  }
  return loadout;
}

items::InventoryModel::Catalog NativeEquipmentCatalog() {
  using VS::Content::ItemKind;
  const auto original = InventoryCatalog()->Definitions();
  std::vector<VS::Content::ItemDefinition> definitions(original.begin(),
                                                       original.end());
  for (const auto& [id, kind] : {std::pair{"blade.native", ItemKind::kBlade},
                                 {"grip.native", ItemKind::kGrip},
                                 {"shield.native", ItemKind::kShield},
                                 {"helm.native", ItemKind::kHelm},
                                 {"accessory.native", ItemKind::kAccessory},
                                 {"gem.native", ItemKind::kGem},
                                 {"gem.other", ItemKind::kGem}}) {
    definitions.push_back({.id = id, .kind = kind});
    if (kind == ItemKind::kBlade || kind == ItemKind::kShield) {
      definitions.back().model = kind == ItemKind::kBlade
                                     ? "model.weapon.practice"
                                     : "model.weapon.training-shield";
    }
  }
  auto materials = VS::Content::OriginalMaterialDefinitions();
  materials.push_back({.id = "material.mithril",
                       .legacy_id = std::nullopt,
                       .name = "Mithril",
                       .appearance = "material.silver"});
  return std::make_shared<const VS::Content::ItemCatalog>(
      InventoryValue(VS::Content::ItemCatalog::Create(std::move(definitions),
                                                      std::move(materials))));
}

items::WeaponDelivery NativeWeapon() {
  auto weapon = VS::test_support::InventoryWeapon();
  weapon.blade.definition = "blade.native";
  weapon.blade.material = "material.mithril";
  weapon.blade.model = 0xA3;
  weapon.blade.category = 6;
  weapon.blade.attributes.strength = 70000;
  weapon.grip.definition = "grip.native";
  weapon.grip.attributes.strength = 4;
  weapon.gems = {
      items::GemItem{.definition = "gem.native", .attributes = {.strength = 9}},
      std::nullopt, items::GemItem{.definition = "gem.other"}};
  return weapon;
}

items::ArmorItem NativeArmor(std::string definition, std::uint32_t original) {
  auto armor = VS::test_support::InventoryArmor(original);
  armor.definition = std::move(definition);
  armor.material = "material.mithril";
  armor.model = 0x82;
  armor.attributes = {20, 30, -4};
  return armor;
}
}  // namespace

// ---------------------------------------------------------------------------
// Building loadouts from parts.

TEST_CASE("A weapon loadout totals its blade and gems",
          "[items-slice][items]") {
  const auto spawn = MakeWeaponSpawn();
  items::WeaponLoadout weapon{};
  weapon.affinity_modifiers.fill(77);
  CHECK(items::BuildWeaponStatsFromParts(weapon, spawn) == ItemsStatus::kOk);
  auto expected = ExpectedWeapon(spawn);
  expected.affinity_modifiers[7] = 77;
  CHECK(weapon == expected);
  CHECK(weapon.attributes.current_strength == 5);
  CHECK(weapon.class_affinity.classes[items::kEffectiveRow][5] == 26);
}

TEST_CASE("A weapon's damage type indexes the grip's type tables in order",
          "[items-slice][items]") {
  constexpr std::array<DamageTypeCase, 7> kCases{{
      {3, 8, ItemsStatus::kOk},
      {4, 255, ItemsStatus::kOk},
      {11, 6, ItemsStatus::kOk},
      {12, 255, ItemsStatus::kOk},
      {19, 248, ItemsStatus::kOk},
      {20, 0, ItemsStatus::kDamageTypeOutOfRange},
      {255, 0, ItemsStatus::kDamageTypeOutOfRange},
  }};
  CheckDamageTypeValues(kCases);
}

TEST_CASE("A shield loadout totals its base and gems", "[items-slice][items]") {
  const auto spawn = MakeShieldSpawn();
  items::ShieldLoadout shield{};
  shield.reserved0.fill(-9);
  items::BuildShieldStatsFromParts(shield, spawn);
  items::ShieldLoadout expected{};
  expected.reserved0.fill(-9);
  expected.base = spawn.base;
  expected.base.material = 3;
  expected.gems = spawn.gems;
  expected.drop_rate = 12;
  expected.inventory_item = spawn.inventory_item;
  expected.current_pp = 50;
  expected.max_pp = 90;
  expected.current_dp = 300;
  expected.max_dp = 400;
  expected.attributes = {3, 3, 6, 6, -3, -3};
  expected.types = {255, 2, 253, 4};
  expected.class_affinity = RampCurrent({3, 3}, {3, -3});
  expected.baseline = RampBaseline({3, 3}, {3, -3});
  CHECK(shield == expected);
}

TEST_CASE("An accessory loadout widens its part's ratings",
          "[items-slice][items]") {
  const auto part = MakePart(61, 2);
  items::AccessorySpawnLoadout accessory{};
  accessory.classes.fill(0x7777);
  accessory.affinities.fill(0x7777);
  const items::ItemHandle item{items::InventoryTable::kArmor, 259, 1, 1};
  items::BuildAccessoryStatsFromPart(
      accessory, {.equipment = part, .drop_rate = 33, .inventory_item = item});
  items::AccessorySpawnLoadout expected{};
  expected.accessory = part;
  expected.current_strength = 2;
  expected.current_intelligence = 4;
  expected.current_agility = -2;
  expected.drop_rate = 33;
  expected.inventory_item = item;
  expected.types = {1, 0xFFFE, 3, 0xFFFC};
  expected.classes = {2, 3, 4, 5, 6, 7, 0x7777, 0x7777};
  expected.affinities = {2, 1, 0, 0xFFFF, 0xFFFE, 0xFFFD, 0xFFFC, 0x7777};
  CHECK(accessory == expected);
}

TEST_CASE("An armour loadout copies its part's ratings",
          "[items-slice][items]") {
  const auto part = MakePart(62, 2);
  items::ArmorLoadout armor{};
  armor.affinity_modifiers.fill(5);
  armor.reserved9b = 0x9B;
  const items::ItemHandle item{items::InventoryTable::kArmor, 264, 1, 1};
  items::BuildArmorStatsFromPart(armor, {.equipment = part,
                                         .material = 7,
                                         .drop_rate = 40,
                                         .opaque32 = 0x33,
                                         .inventory_item = item});
  items::ArmorLoadout expected{};
  expected.armor = part;
  expected.armor.material = 7;
  expected.current_dp = 300;
  expected.max_dp = 400;
  expected.attributes = {2, 2, 4, 4, -2, -2};
  expected.types = {1, 0xFFFE, 3, 0xFFFC};
  expected.class_affinity = RampCurrent({2, 1}, {2, -1});
  expected.affinity_modifiers[7] = 5;
  expected.drop_rate = 40;
  expected.opaque99 = 0x33;
  expected.inventory_item = item;
  expected.reserved9b = 0x9B;
  expected.baseline = RampBaseline({2, 1}, {2, -1});
  CHECK(armor == expected);
}

// ---------------------------------------------------------------------------
// Reading and writing inventory records.

TEST_CASE("Alias-free weapon parts equip with their own model and statistics",
          "[items-slice][items][native-equipment-identity]") {
  auto inventory = InventoryValue(items::InventoryModel::Create(
      NativeEquipmentCatalog(), items::kCarriedPolicy));
  const auto weapon = InventoryValue(inventory.Deliver(NativeWeapon()));
  items::AshleyWeaponState ashley;
  FakeStatusHost host(0);
  InventoryOk(items::EquipAshleyWeapon(ashley, weapon, inventory, host));
  const auto& loadout = ashley.weapon;
  const std::array definitions{
      loadout.blade.definition, loadout.grip.definition,
      loadout.gems[0].definition, loadout.gems[2].definition};
  const std::array<std::string, 4> expected{"blade.native", "grip.native",
                                            "gem.native", "gem.other"};
  CHECK(definitions == expected);
  CHECK((items::HasEquipment(loadout.blade) &&
         items::HasEquipment(loadout.grip) &&
         items::HasEquipment(loadout.gems[0])));
  CHECK_FALSE(items::HasEquipment(loadout.gems[1]));
  CHECK((loadout.blade.id == 0 && loadout.grip.id == 0 &&
         loadout.gems[0].id == 0));
  CHECK((loadout.blade.import_model == 0xA3 &&
         ashley.equipped_weapon_category == 6 && loadout.blade.material == 6));
  CHECK(loadout.blade.appearance ==
        VS::Content::EquipmentAppearance{"model.weapon.practice",
                                         "material.silver"});
  CHECK(loadout.blade.material_id == "material.mithril");
  CHECK(loadout.attributes.current_strength == 70013);
  CHECK(items::EquipmentKind(loadout.blade) == VS::Content::ItemKind::kBlade);
}

TEST_CASE(
    "Alias-free equipment write-back preserves identities and sparse gems",
    "[items-slice][items][native-equipment-identity]") {
  auto inventory = InventoryValue(items::InventoryModel::Create(
      NativeEquipmentCatalog(), items::kCarriedPolicy));
  const auto weapon = InventoryValue(inventory.Deliver(NativeWeapon()));
  items::WeaponLoadout loadout;
  InventoryOk(items::LoadInventoryWeaponStats(loadout, weapon, inventory));
  loadout.current_dp = 17;
  loadout.gems[2].strength = 1234;
  InventoryOk(items::StoreInventoryWeaponStats(weapon, loadout, inventory));
  CHECK((inventory.State().blades.front().item.definition == "blade.native" &&
         inventory.State().grips.front().item.definition == "grip.native" &&
         inventory.State().gems.back().item.definition == "gem.other"));
  CHECK(inventory.State().gems.back().item.attributes.strength == 1234);
  CHECK(inventory.State().blades.front().item.durability.dp == 17);
  CHECK(loadout.blade.current_dp == 17);
  CHECK(inventory.State().blades.front().item.material == "material.mithril");
  const auto exported = inventory.ToInventoryRecords();
  if (exported) FAIL("Native-only equipment was exported as an original item");
  CHECK(exported.error().contains(
      "item 'blade.native' has no legacy save representation"));
}

TEST_CASE("Alias-free shield loadouts retain native values and socket identity",
          "[items-slice][items][native-equipment-identity]") {
  auto inventory = InventoryValue(items::InventoryModel::Create(
      NativeEquipmentCatalog(), items::kCarriedPolicy));
  const auto shield = InventoryValue(inventory.Deliver(items::ShieldDelivery{
      .base = NativeArmor("shield.native", 127),
      .gems = {items::GemItem{.definition = "gem.native"}}}));
  items::ShieldLoadout loadout;
  InventoryOk(items::LoadInventoryShieldStats(loadout, shield, inventory));
  CHECK(items::HasEquipment(loadout.base));
  CHECK((loadout.base.import_model == 0x82 && loadout.base.material == 6));
  CHECK(loadout.base.appearance ==
        VS::Content::EquipmentAppearance{"model.weapon.training-shield",
                                         "material.silver"});
  CHECK(loadout.attributes.current_intelligence == 30);
  loadout.current_dp = 23;
  loadout.gems[0].agility = -7;
  InventoryOk(items::StoreInventoryShieldStats(shield, loadout, inventory));
  CHECK(inventory.State().shields.front().item.base.definition ==
        "shield.native");
  CHECK(inventory.State().gems.front().item.definition == "gem.native");
  CHECK(inventory.State().gems.front().item.attributes.agility == -7);
  CHECK(inventory.State().shields.front().item.base.durability.dp == 23);
}

TEST_CASE("Alias-free limb armor retains its identity model and statistics",
          "[items-slice][items][native-equipment-identity]") {
  auto inventory = InventoryValue(items::InventoryModel::Create(
      NativeEquipmentCatalog(), items::kCarriedPolicy));
  const auto armor =
      InventoryValue(inventory.Add(NativeArmor("helm.native", 143)));
  items::ArmorLoadout loadout;
  InventoryOk(items::LoadInventoryArmorStats(loadout, armor, inventory));
  CHECK(items::HasEquipment(loadout.armor));
  CHECK(items::EquipmentKind(loadout.armor) == VS::Content::ItemKind::kHelm);
  CHECK(loadout.attributes.current_strength == 20);
  loadout.current_dp = 19;
  InventoryOk(items::StoreInventoryArmorStats(armor, loadout, inventory));
  CHECK(inventory.State().armor.front().item.definition == "helm.native");
  CHECK(inventory.State().armor.front().item.durability.dp == 19);
  CHECK(inventory.State().armor.front().item.model == 0x82);
}

TEST_CASE("Alias-free accessories retain native identity and attributes",
          "[items-slice][items][native-equipment-identity]") {
  auto inventory = InventoryValue(items::InventoryModel::Create(
      NativeEquipmentCatalog(), items::kCarriedPolicy));
  const auto accessory =
      InventoryValue(inventory.Add(NativeArmor("accessory.native", 207)));
  items::AccessorySpawnLoadout loadout;
  InventoryOk(
      items::LoadInventoryAccessoryStats(loadout, accessory, inventory));
  CHECK(items::HasEquipment(loadout.accessory));
  CHECK(items::EquipmentKind(loadout.accessory) ==
        VS::Content::ItemKind::kAccessory);
  CHECK(loadout.current_agility == -4);
  loadout.accessory.strength = 70001;
  InventoryOk(
      items::StoreInventoryAccessoryStats(accessory, loadout, inventory));
  CHECK(inventory.State().armor.front().item.definition == "accessory.native");
  CHECK(inventory.State().armor.front().item.attributes.strength == 70001);
}

TEST_CASE(
    "Native equipment identity inconsistencies refuse write-back atomically",
    "[items-slice][items][native-equipment-identity]") {
  auto inventory = InventoryValue(items::InventoryModel::Create(
      NativeEquipmentCatalog(), items::kCarriedPolicy));
  const auto weapon = InventoryValue(inventory.Deliver(NativeWeapon()));
  items::WeaponLoadout loadout;
  InventoryOk(items::LoadInventoryWeaponStats(loadout, weapon, inventory));
  loadout.current_dp = 1;
  SECTION("unknown definition") { loadout.blade.definition = "blade.missing"; }
  SECTION("wrong definition kind") { loadout.blade.definition = "grip.native"; }
  SECTION("missing owned definition") { loadout.blade.definition.clear(); }
  SECTION("missing owned kind") { loadout.blade.kind.reset(); }
  SECTION("mismatched kind") {
    loadout.blade.kind = VS::Content::ItemKind::kGem;
  }
  SECTION("invented import alias") { loadout.blade.id = 1; }
  SECTION("missing native material") { loadout.blade.material_id.clear(); }
  SECTION("another valid gem definition") {
    loadout.gems[0].definition = "gem.other";
  }
  const auto before = inventory.State();
  const auto before_loadout = loadout;
  CHECK_FALSE(items::StoreInventoryWeaponStats(weapon, loadout, inventory));
  CHECK(inventory.State() == before);
  CHECK(loadout == before_loadout);
}

TEST_CASE("Native item binding rejects unknown definitions and wrong kinds",
          "[items-slice][items][native-equipment-identity]") {
  const auto catalog = NativeEquipmentCatalog();
  auto part = MakePart(1, 7);
  const auto before = part;
  auto blade = NativeWeapon().blade;
  SECTION("missing definition") { blade.definition = "blade.missing"; }
  SECTION("non-blade definition") { blade.definition = "gem.native"; }
  CHECK_FALSE(items::ReadInventoryBladeStats(part, blade, *catalog));
  CHECK(part == before);
}

TEST_CASE("Native equipment changes clear aliases and unequip owned identity",
          "[items-slice][items][native-equipment-identity]") {
  auto inventory = InventoryValue(items::InventoryModel::Create(
      NativeEquipmentCatalog(), items::kCarriedPolicy));
  const auto imported =
      InventoryValue(inventory.Deliver(VS::test_support::InventoryWeapon()));
  const auto native = InventoryValue(inventory.Deliver(NativeWeapon()));
  items::AshleyWeaponState ashley;
  FakeStatusHost host(0);
  InventoryOk(items::EquipAshleyWeapon(ashley, imported, inventory, host));
  CHECK(ashley.weapon.blade.id == 1);
  InventoryOk(items::EquipAshleyWeapon(ashley, native, inventory, host));
  CHECK(ashley.weapon.blade.id == 0);
  CHECK(ashley.weapon.blade.definition == "blade.native");
  InventoryOk(inv::UnequipWeapon(ashley, inventory, host));
  CHECK(ashley.weapon.blade == items::EquipmentPart{});
  CHECK(ashley.weapon.grip == items::EquipmentPart{});
  CHECK(ashley.weapon.gems ==
        std::array<items::EquipmentPart, items::kWeaponGemCount>{});
  CHECK(ashley.equipped_weapon_category == items::kUnarmedWeaponCategory);
  CHECK(std::ranges::none_of(inventory.State().weapons, [](const auto& item) {
    return item.item.equipped;
  }));
}

TEST_CASE("Unowned alias-free equipment cannot silently disappear on store",
          "[items-slice][items][native-equipment-identity]") {
  auto inventory = InventoryValue(items::InventoryModel::Create(
      NativeEquipmentCatalog(), items::kCarriedPolicy));
  const auto weapon = InventoryValue(inventory.Deliver(NativeWeapon()));
  inv::EquippedLoadouts ashley;
  InventoryOk(
      items::LoadInventoryWeaponStats(ashley.weapon, weapon, inventory));
  ashley.weapon.inventory_item.reset();
  const auto before = inventory.State();
  CHECK_FALSE(inv::StoreEquippedStats(ashley, inventory));
  CHECK(inventory.State() == before);
}

TEST_CASE(
    "Native kind checks refuse wrong equipment placements before mutation",
    "[items-slice][items][native-equipment-identity]") {
  auto inventory = InventoryValue(items::InventoryModel::Create(
      NativeEquipmentCatalog(), items::kCarriedPolicy));
  const auto helm =
      InventoryValue(inventory.Add(NativeArmor("helm.native", 143)));
  const auto accessory =
      InventoryValue(inventory.Add(NativeArmor("accessory.native", 207)));
  std::array<items::ArmorLoadout, items::kLimbCount> armor{};
  items::AccessorySpawnLoadout equipped;
  FakeStatusHost host(items::kEquipmentBoostStatus);
  const auto before = inventory.State();
  CHECK_FALSE(items::EquipAshleyArmor(armor, 2, accessory, inventory, host));
  CHECK_FALSE(items::EquipAshleyAccessory(equipped, helm, inventory, host));
  CHECK(inventory.State() == before);
  CHECK(armor[2] == items::ArmorLoadout{});
  CHECK(equipped == items::AccessorySpawnLoadout{});
  CHECK(host.labels.empty());
  CHECK(host.reads == 0);
}

TEST_CASE("Native equipment retains a material identity beyond the import map",
          "[items-slice][items][native-materials]") {
  const auto catalog = VS::test_support::InventoryCatalogWithMaterial(
      {.id = "material.mithril",
       .legacy_id = std::nullopt,
       .name = "Mithril",
       .appearance = "material.silver"});
  auto inventory = InventoryValue(
      items::InventoryModel::Create(catalog, items::kCarriedPolicy));
  auto delivery = VS::test_support::InventoryWeapon();
  delivery.blade.material = "material.mithril";
  const auto weapon = InventoryValue(inventory.Deliver(delivery));
  items::AshleyWeaponState ashley;
  FakeStatusHost host(0);
  InventoryOk(items::EquipAshleyWeapon(ashley, weapon, inventory, host));
  CHECK(ashley.weapon.blade.material_id == "material.mithril");
  CHECK(ashley.weapon.blade.material == 6);
  ashley.weapon.blade.strength = 70;
  InventoryOk(
      items::StoreInventoryWeaponStats(weapon, ashley.weapon, inventory));
  CHECK(inventory.State().blades.front().item.material == "material.mithril");
  CHECK(inventory.State().blades.front().item.attributes.strength == 70);
  const auto exported = inventory.ToInventoryRecords();
  REQUIRE_FALSE(exported);
  CHECK(exported.error().contains("material"));
}

TEST_CASE("Native material mismatches refuse equipment writes atomically",
          "[items-slice][items][native-materials]") {
  const auto catalog = VS::test_support::InventoryCatalogWithMaterial(
      {.id = "material.mithril",
       .legacy_id = std::nullopt,
       .name = "Mithril",
       .appearance = "material.silver"});
  auto inventory = InventoryValue(
      items::InventoryModel::Create(catalog, items::kCarriedPolicy));
  auto delivery = VS::test_support::InventoryWeapon();
  delivery.blade.material = "material.mithril";
  const auto weapon = InventoryValue(inventory.Deliver(delivery));
  items::WeaponLoadout loadout;
  InventoryOk(items::LoadInventoryWeaponStats(loadout, weapon, inventory));
  const auto before = inventory.State();
  loadout.blade.material = 3;
  loadout.blade.strength = 90;
  CHECK_FALSE(items::StoreInventoryWeaponStats(weapon, loadout, inventory));
  CHECK(inventory.State() == before);
  auto unknown = VS::test_support::EmptyInventory();
  CHECK_FALSE(unknown.CopyFrom(inventory, weapon));
  CHECK(unknown.State() == items::InventoryState{});
  CHECK(inventory.State() == before);
}

TEST_CASE("Inventory blades and grips read into part records",
          "[items-slice][items]") {
  items::EquipmentPart blade{};
  blade.types = {9, 9, 9, 9};
  blade.gem_slots = 7;
  blade.classes[7] = 44;
  InventoryOk(items::ReadInventoryBladeStats(blade, MakeInventoryBlade(0x42),
                                             *InventoryCatalog()));
  items::EquipmentPart expected{};
  expected.id = 0x42;
  expected.import_model = 249;
  expected.category = 2;
  expected.max_dp = 410;
  expected.max_pp = 91;
  expected.current_dp = 310;
  expected.current_pp = 51;
  expected.strength = 3;
  expected.intelligence = -6;
  expected.agility = 1;
  expected.cost = 13;
  expected.damage_type = 2;
  expected.cost_type = 1;
  expected.recovery_delay = 0x1234;
  expected.range = {1, 2, 3, 0x2C};
  expected.classes = {1, 2, 3, 4, 5, 6, 0, 44};
  expected.affinities = {-1, -2, -3, -4, -5, -6, -7, 0};
  expected.material = 7;
  expected.material_id = "material.damascus";
  expected.definition = VS::test_support::ItemDefinition(0x42);
  expected.kind = VS::Content::ItemKind::kBlade;
  expected.types = {9, 9, 9, 9};
  expected.gem_slots = 7;
  CHECK(blade == expected);

  items::EquipmentPart grip{};
  InventoryOk(items::ReadInventoryGripStats(
      grip,
      {.definition = VS::test_support::ItemDefinition(96),
       .category = 1,
       .gem_capacity = 3,
       .attributes = {-2, 5, -9},
       .types = {9, -9, 8, -8}},
      *InventoryCatalog()));
  items::EquipmentPart expected_grip{};
  expected_grip.id = 96;
  expected_grip.definition = VS::test_support::ItemDefinition(96);
  expected_grip.kind = VS::Content::ItemKind::kGrip;
  expected_grip.category = 1;
  expected_grip.gem_slots = 3;
  expected_grip.strength = -2;
  expected_grip.intelligence = 5;
  expected_grip.agility = -9;
  expected_grip.types = {9, -9, 8, -8};
  CHECK(grip == expected_grip);
}

TEST_CASE("Inventory armour and gems read into part records",
          "[items-slice][items]") {
  items::EquipmentPart armor{};
  InventoryOk(items::ReadInventoryArmorStats(armor, MakeInventoryArmor(143),
                                             *InventoryCatalog()));
  CHECK(armor == ReadArmorPart(143));

  items::EquipmentPart gem{};
  gem.material = 8;
  InventoryOk(items::ReadInventoryGemStats(gem, MakeInventoryGem(307, 9),
                                           *InventoryCatalog()));
  items::EquipmentPart expected{};
  expected.id = 307;
  expected.definition = VS::test_support::ItemDefinition(307);
  expected.kind = VS::Content::ItemKind::kGem;
  expected.gem_effects = 9;
  expected.strength = 1;
  expected.intelligence = 2;
  expected.agility = 3;
  expected.classes = {1, 2, 3, 4, 5, 6, 0, 0};
  expected.affinities = {-1, -2, -3, -4, -5, -6, -7, 0};
  expected.material = 8;
  CHECK(gem == expected);
}

TEST_CASE("Part records write back into inventory blades and grips",
          "[items-slice][items]") {
  items::BladeItem blade{};
  blade.source_flags = 7;
  auto part = MakePart(66, 5);
  part.strength = 35000;
  InventoryOk(
      items::WriteInventoryBladeStats(blade, part, *InventoryCatalog()));
  const items::BladeItem expected{
      .definition = VS::test_support::ItemDefinition(66),
      .model = 0xF9,
      .category = 3,
      .durability = {300, 400, 50, 90},
      .attributes = {35000, 10, -5},
      .cost = 12,
      .damage_type = 1,
      .cost_type = 2,
      .source_flags = 7,
      .recovery_delay = 9,
      .range = {10, 20, 30, 0x2D},
      .classes = {5, 6, 7, 8, 9, 10, 0, 0},
      .affinities = {5, 4, 3, 2, 1, 0, -1, 0},
      .material = "material.iron"};
  CHECK(blade == expected);

  items::GripItem grip{};
  InventoryOk(items::WriteInventoryGripStats(grip, MakePart(96, 1),
                                             *InventoryCatalog()));
  CHECK(grip ==
        items::GripItem{.definition = VS::test_support::ItemDefinition(96),
                        .category = 3,
                        .gem_capacity = 2,
                        .attributes = {1, 2, -1},
                        .types = {1, -2, 3, -4}});
  const auto before = blade;
  CHECK_FALSE(items::WriteInventoryBladeStats(blade, MakePart(0x1234, 1),
                                              *InventoryCatalog()));
  CHECK(blade == before);
}

TEST_CASE("Part records write back into inventory gems and armour",
          "[items-slice][items]") {
  items::GemItem gem{};
  auto gem_part = MakePart(261, 3);
  gem_part.gem_effects = 9;
  InventoryOk(
      items::WriteInventoryGemStats(gem, gem_part, *InventoryCatalog()));
  CHECK(gem ==
        items::GemItem{.definition = VS::test_support::ItemDefinition(261),
                       .effects = 9,
                       .attributes = {3, 6, -3},
                       .classes = {3, 4, 5, 6, 7, 8, 0, 0},
                       .affinities = {3, 2, 1, 0, -1, -2, -3, 0}});
  items::ArmorItem armor{};
  armor.worn_limb = 3;
  InventoryOk(items::WriteInventoryArmorStats(armor, MakePart(159, -1),
                                              *InventoryCatalog()));
  CHECK(armor ==
        items::ArmorItem{.definition = VS::test_support::ItemDefinition(159),
                         .model = 0xF9,
                         .category = 3,
                         .durability = {300, 400, 50, 90},
                         .gem_capacity = 2,
                         .attributes = {-1, -2, 1},
                         .types = {1, -2, 3, -4},
                         .classes = {-1, 0, 1, 2, 3, 4, 0, 0},
                         .affinities = {-1, -2, -3, -4, -5, -6, -7, 0},
                         .material = "material.iron",
                         .worn_limb = 3});
}

// ---------------------------------------------------------------------------
// Loading inventory equipment.

TEST_CASE("An inventory weapon loads its referenced parts",
          "[items-slice][items]") {
  const auto inventory = MakeInventory();
  items::WeaponLoadout weapon{};
  const auto item = InventoryHandle(inventory, items::InventoryTable::kWeapon);
  InventoryOk(items::LoadInventoryWeaponStats(weapon, item, inventory));
  CHECK(weapon.inventory_item == item);
  CHECK(weapon.blade.id == 17);
  CHECK(weapon.grip.id == 96);
  CHECK(weapon.gems[0].id == 261);
  CHECK(weapon.gems[1].id == 0);
  CHECK(weapon.gems[2].id == 262);
  CHECK(weapon.blade.material == 7);
  CHECK(weapon.damage_type_value == 8);

  items::WeaponLoadout unarmed{};
  unarmed.risk = 9;
  InventoryOk(
      items::LoadInventoryWeaponStats(unarmed, std::nullopt, inventory));
  CHECK(unarmed == BuiltFromNothing<items::WeaponLoadout>());
}

TEST_CASE("An inventory weapon refuses stale foreign and wrong-kind handles",
          "[items-slice][items]") {
  auto inventory = MakeInventory();
  const auto other = inventory;
  const auto stale = InventoryHandle(inventory, items::InventoryTable::kWeapon);
  InventoryOk(inventory.Remove(stale));
  items::WeaponLoadout weapon{};
  weapon.current_dp = 23;
  const auto before = weapon;
  for (const auto item :
       {stale, InventoryHandle(other, items::InventoryTable::kWeapon),
        InventoryHandle(inventory, items::InventoryTable::kArmor)}) {
    CHECK_FALSE(items::LoadInventoryWeaponStats(weapon, item, inventory));
    CHECK(weapon == before);
  }
}

TEST_CASE("An inventory shield loads sparse native gem handles",
          "[items-slice][items]") {
  const auto inventory = MakeInventory();
  items::ShieldLoadout shield{};
  const auto item = InventoryHandle(inventory, items::InventoryTable::kShield);
  InventoryOk(items::LoadInventoryShieldStats(shield, item, inventory));
  CHECK(shield.inventory_item == item);
  CHECK(shield.gems[0].inventory_item ==
        InventoryHandle(inventory, items::InventoryTable::kGem, 6));
  CHECK(shield.gems[1].id == 0);
  CHECK(shield.gems[2].inventory_item ==
        InventoryHandle(inventory, items::InventoryTable::kGem, 7));
  items::ShieldLoadout none{};
  InventoryOk(items::LoadInventoryShieldStats(none, std::nullopt, inventory));
  CHECK(none == BuiltFromNothing<items::ShieldLoadout>());
}

TEST_CASE("Inventory armour and accessories load their records",
          "[items-slice][items]") {
  const auto inventory = MakeInventory();
  const auto item = InventoryHandle(inventory, items::InventoryTable::kArmor);
  items::ArmorLoadout armor{};
  InventoryOk(items::LoadInventoryArmorStats(armor, item, inventory));
  auto expected = ExpectedInventoryArmor(143);
  expected.inventory_item = item;
  expected.armor.inventory_item = item;
  CHECK(armor == expected);
  CHECK(armor.armor.material == 5);
  items::ArmorLoadout no_armor{};
  no_armor.armor.id = 9;
  InventoryOk(
      items::LoadInventoryArmorStats(no_armor, std::nullopt, inventory));
  CHECK(no_armor == items::ArmorLoadout{});

  items::AccessorySpawnLoadout accessory{};
  const auto ring =
      InventoryHandle(inventory, items::InventoryTable::kArmor, 1);
  InventoryOk(items::LoadInventoryAccessoryStats(accessory, ring, inventory));
  auto expected_ring = ExpectedInventoryAccessory(207);
  expected_ring.inventory_item = ring;
  expected_ring.accessory.inventory_item = ring;
  CHECK(accessory == expected_ring);
  items::AccessorySpawnLoadout no_accessory{};
  no_accessory.inventory_item = ring;
  InventoryOk(items::LoadInventoryAccessoryStats(no_accessory, std::nullopt,
                                                 inventory));
  CHECK(no_accessory == items::AccessorySpawnLoadout{});
}

// ---------------------------------------------------------------------------
// Equipping Ashley.

namespace {
std::array<int, 5> ReachOf(const items::AshleyWeaponState& ashley) {
  return {ashley.current_range, ashley.current_range_y, ashley.current_range_z,
          ashley.current_attack_shape, ashley.current_attack_shape_angle};
}
}  // namespace

TEST_CASE("Equipping Ashley's weapon sets her reach and attack shape",
          "[items-slice][items]") {
  auto inventory = MakeInventory();
  items::AshleyWeaponState ashley{};
  ashley.reach = 3;
  ashley.equipped_weapon_category = 7;
  FakeStatusHost host(0);
  const auto before = inventory.State();
  CHECK_FALSE(items::EquipAshleyWeapon(
      ashley, InventoryHandle(inventory, items::InventoryTable::kWeapon),
      inventory, host));
  CHECK(inventory.State() == before);
  CHECK(ashley.equipped_weapon_category == 7);
  CHECK(host.reads == 0);
  ashley.reach = 1;
  InventoryOk(items::EquipAshleyWeapon(
      ashley, InventoryHandle(inventory, items::InventoryTable::kWeapon),
      inventory, host));
  CHECK(ashley.weapon == ExpectedInventoryWeapon(inventory));
  CHECK(ashley.equipped_weapon_category == 5);
  CHECK(ReachOf(ashley) == std::array{255, 21, 31, 1, 5});
  CHECK(host.reads == 2);
  CHECK(host.labels.empty());
}

TEST_CASE("Unequipping Ashley's weapon leaves her unarmed",
          "[items-slice][items]") {
  auto inventory = MakeInventory();
  items::AshleyWeaponState ashley{};
  ashley.equipped_weapon_category = 7;
  FakeStatusHost host(0);
  InventoryOk(items::EquipAshleyWeapon(ashley, std::nullopt, inventory, host));
  CHECK(ashley.equipped_weapon_category == items::kUnarmedWeaponCategory);
  CHECK(ashley.weapon == BuiltFromNothing<items::WeaponLoadout>());

  const auto other = inventory;
  const auto foreign = InventoryHandle(other, items::InventoryTable::kWeapon);
  ashley.equipped_weapon_category = 7;
  const auto before = inventory.State();
  const auto reads = host.reads;
  CHECK_FALSE(items::EquipAshleyWeapon(ashley, foreign, inventory, host));
  CHECK(ashley.equipped_weapon_category == 7);
  CHECK_FALSE(ashley.weapon.inventory_item);
  CHECK(inventory.State() == before);
  CHECK(host.reads == reads);
}

TEST_CASE("Equipping ends boosts and enchantments in the original's order",
          "[items-slice][items]") {
  auto inventory = MakeInventory();
  items::AshleyWeaponState ashley{};
  FakeStatusHost weapon_host(0x200000);
  weapon_host.added_on_label = 0x400000;
  InventoryOk(items::EquipAshleyWeapon(
      ashley, InventoryHandle(inventory, items::InventoryTable::kWeapon),
      inventory, weapon_host));
  CHECK(weapon_host.labels == std::vector<std::int32_t>{0x200000});
  CHECK(weapon_host.removed == std::vector<std::int32_t>{0x600000});
  CHECK(weapon_host.reads == 3);

  items::ShieldLoadout shield{};
  FakeStatusHost shield_host(0x02300000);
  InventoryOk(items::EquipAshleyShield(
      shield, InventoryHandle(inventory, items::InventoryTable::kShield),
      inventory, shield_host));
  CHECK(shield == ExpectedInventoryShield(inventory));
  CHECK(shield_host.labels == std::vector<std::int32_t>{0x100000, 0x02000000});
  CHECK(shield_host.removed == std::vector<std::int32_t>{0x100000, 0x02000000});
  CHECK(shield_host.statuses == 0x200000);
}

TEST_CASE("Equipping armour refuses a body part outside the limbs",
          "[items-slice][items]") {
  auto inventory = MakeInventory();
  const auto item = InventoryHandle(inventory, items::InventoryTable::kArmor);
  std::array<items::ArmorLoadout, items::kLimbCount> limbs{};
  for (const auto body_part : {-1, 6}) {
    FakeStatusHost host(0);
    CHECK_FALSE(
        items::EquipAshleyArmor(limbs, body_part, item, inventory, host));
    CHECK(host.reads == 0);
  }
}

TEST_CASE("Equipping native armor stores its selected identity",
          "[items-slice][items]") {
  auto inventory = MakeInventory();
  const auto item = InventoryHandle(inventory, items::InventoryTable::kArmor);
  std::array<items::ArmorLoadout, items::kLimbCount> limbs{};
  FakeStatusHost host(0);
  InventoryOk(items::EquipAshleyArmor(limbs, 2, item, inventory, host));
  CHECK(limbs[2].inventory_item == item);
  CHECK(limbs[2].armor.id == 143);
  CHECK(limbs[1] == items::ArmorLoadout{});
  CHECK(host.reads == 2);
}

TEST_CASE("Equipping a native accessory stores its selected identity",
          "[items-slice][items]") {
  auto inventory = MakeInventory();
  items::AccessorySpawnLoadout accessory{};
  FakeStatusHost accessory_host(0);
  const auto ring =
      InventoryHandle(inventory, items::InventoryTable::kArmor, 1);
  InventoryOk(
      items::EquipAshleyAccessory(accessory, ring, inventory, accessory_host));
  CHECK(accessory.inventory_item == ring);
  CHECK(accessory.accessory.id == 207);
  CHECK(accessory_host.reads == 2);
}

// ---------------------------------------------------------------------------
// Storing loadouts back into the inventory.

namespace {
items::WeaponLoadout MakeStoredWeapon(const items::InventoryModel& inventory) {
  auto weapon = ExpectedInventoryWeapon(inventory);
  weapon.current_dp = 123;
  weapon.current_pp = 45;
  weapon.blade.strength = 35000;
  weapon.grip.agility = -260;
  weapon.gems[0].intelligence = 512;
  weapon.name = Name('S');
  return weapon;
}

items::ShieldLoadout MakeStoredShield(const items::InventoryModel& inventory) {
  auto shield = ExpectedInventoryShield(inventory);
  shield.current_dp = 77;
  shield.current_pp = 8;
  return shield;
}

}  // namespace

TEST_CASE("A weapon loadout stores its parts and name into the inventory",
          "[items-slice][items]") {
  auto inventory = MakeInventory();
  const auto target =
      InventoryHandle(inventory, items::InventoryTable::kWeapon);
  auto weapon = MakeStoredWeapon(inventory);
  InventoryOk(items::StoreInventoryWeaponStats(target, weapon, inventory));
  CHECK(weapon.blade.current_dp == 123);
  CHECK(weapon.blade.current_pp == 45);
  CHECK(inventory.State().blades.front().item.attributes.strength == 35000);
  CHECK(inventory.State().grips.front().item.attributes.agility == -260);
  CHECK(inventory.State().gems.front().item.attributes.intelligence == 512);
  CHECK(inventory.State().weapons.front().item.name == Name('S'));
  CHECK(inventory.Check(target));
}

TEST_CASE("A weapon loadout refuses mismatched gems without partial writes",
          "[items-slice][items]") {
  auto inventory = MakeInventory();
  const auto other = inventory;
  const auto target =
      InventoryHandle(inventory, items::InventoryTable::kWeapon);
  auto weapon = MakeStoredWeapon(inventory);
  weapon.gems[0].inventory_item =
      InventoryHandle(other, items::InventoryTable::kGem, 2);
  const auto before = inventory.State();
  const auto loadout = weapon;
  CHECK_FALSE(items::StoreInventoryWeaponStats(target, weapon, inventory));
  CHECK(inventory.State() == before);
  CHECK(weapon == loadout);
  weapon = MakeStoredWeapon(inventory);
  weapon.blade.id = 0;
  CHECK_FALSE(items::StoreInventoryWeaponStats(target, weapon, inventory));
  CHECK(inventory.State() == before);
}

TEST_CASE("A shield loadout stores its gems through native identities",
          "[items-slice][items]") {
  auto inventory = MakeInventory();
  const auto target =
      InventoryHandle(inventory, items::InventoryTable::kShield);
  auto shield = MakeStoredShield(inventory);
  shield.gems[0].agility = -999;
  InventoryOk(items::StoreInventoryShieldStats(target, shield, inventory));
  CHECK(inventory.State().shields.front().item.base.durability.dp == 77);
  const auto gem = InventoryHandle(inventory, items::InventoryTable::kGem, 6);
  const auto* stored_gem = inventory.Gem(gem);
  REQUIRE(stored_gem != nullptr);
  if (stored_gem == nullptr) return;
  CHECK(stored_gem->attributes.agility == -999);
  const auto stored = inventory.State();
  shield.base.id = 0;
  shield.current_dp = 1;
  CHECK_FALSE(items::StoreInventoryShieldStats(target, shield, inventory));
  CHECK(inventory.State() == stored);
}

TEST_CASE("Armour and accessory loadouts store into their inventory records",
          "[items-slice][items]") {
  auto inventory = MakeInventory();
  const auto target = InventoryHandle(inventory, items::InventoryTable::kArmor);
  InventoryOk(inventory.Wear(target, 3));
  items::ArmorLoadout armor{};
  InventoryOk(items::LoadInventoryArmorStats(armor, target, inventory));
  armor.current_dp = 77;
  InventoryOk(items::StoreInventoryArmorStats(target, armor, inventory));
  CHECK(armor.armor.current_dp == 77);
  CHECK(inventory.State().armor.front().item.durability.dp == 77);
  CHECK(inventory.State().armor.front().item.worn_limb == 3);
  armor.armor.id = 0;
  const auto before = inventory.State();
  CHECK_FALSE(items::StoreInventoryArmorStats(target, armor, inventory));
  CHECK(inventory.State() == before);

  items::AccessorySpawnLoadout accessory{};
  const auto ring =
      InventoryHandle(inventory, items::InventoryTable::kArmor, 1);
  InventoryOk(items::LoadInventoryAccessoryStats(accessory, ring, inventory));
  accessory.accessory.strength = 80000;
  InventoryOk(items::StoreInventoryAccessoryStats(ring, accessory, inventory));
  CHECK(inventory.State().armor.back().item.attributes.strength == 80000);
  accessory.accessory.id = 0;
  CHECK_FALSE(items::StoreInventoryAccessoryStats(ring, accessory, inventory));
}

// ---------------------------------------------------------------------------
// Class and affinity growth.

namespace {
struct ThresholdCase {
  std::int8_t rating{};
  std::int32_t threshold{};
};

// A rating grows on a draw up to its threshold and not above it.
void CheckGrowthThresholds(std::span<const ThresholdCase> cases) {
  for (const auto& [rating, threshold] : cases) {
    for (const auto draw : {threshold, threshold + 1}) {
      INFO("rating " << int{rating} << " draw " << draw);
      items::EquipmentPart part{};
      part.classes[0] = rating;
      ScriptedHost host({draw});
      CHECK(items::GrowEquipmentClass(part, 0, {}, host) == ItemsStatus::kOk);
      CHECK(part.classes[0] == (draw == threshold ? rating + 1 : rating));
      CHECK(host.bounds.front() == kGrowthBound);
    }
  }
}

// After class 0 grows, class 1 decays on a draw up to its threshold.
void CheckDecayThresholds(std::span<const ThresholdCase> cases) {
  for (const auto& [rating, threshold] : cases) {
    for (const auto draw : {threshold, threshold + 1}) {
      INFO("rating " << int{rating} << " draw " << draw);
      items::EquipmentPart part{};
      part.classes[1] = rating;
      ScriptedHost host({0, draw, kNoDraw});
      CHECK(items::GrowEquipmentClass(part, 0, {}, host) == ItemsStatus::kOk);
      CHECK(part.classes[0] == 1);
      CHECK(part.classes[1] == (draw == threshold ? rating - 1 : rating));
    }
  }
}

struct AffinityPair {
  std::size_t grown{};
  std::size_t counterpart{};
};

// Affinities after `pair.grown` grows from zero and every decay succeeds.
items::PartAffinities ExpectedAffinityGrowth(AffinityPair pair) {
  items::PartAffinities expected{};
  expected[pair.grown] = 1;
  if (pair.grown == 0) {
    for (std::size_t i = 1; i < items::kAffinityCount; ++i) expected[i] = -1;
  } else {
    expected[0] = -1;
    expected[pair.counterpart] = -1;
  }
  return expected;
}

using GrowAffinityFn = ItemsStatus (*)(const items::ItemAction&,
                                       items::EquipmentPart&, std::int32_t,
                                       items::GrowthNotices,
                                       items::EquipmentGrowthHost&);

void CheckAffinityPairs(GrowAffinityFn grow,
                        std::span<const AffinityPair> pairs) {
  for (std::size_t affinity = 0; affinity < pairs.size(); ++affinity) {
    INFO("affinity " << affinity);
    items::EquipmentPart part{};
    ScriptedHost host(std::vector<std::int32_t>(7, 0));
    CHECK(grow({}, part, static_cast<std::int32_t>(affinity), {0x40, true},
               host) == ItemsStatus::kOk);
    CHECK(part.affinities == ExpectedAffinityGrowth(pairs[affinity]));
    REQUIRE_FALSE(host.notices.empty());
    const auto stat = static_cast<std::int32_t>(6 + pairs[affinity].grown);
    CHECK(host.notices.front() ==
          Notice{0x40, stat, items::StatChange::kIncrease});
  }
}
}  // namespace

TEST_CASE("A rating grows below 70 - (rating + 100) / 4",
          "[items-slice][items]") {
  constexpr std::array<ThresholdCase, 4> kCases{
      {{0, 45}, {99, 21}, {-100, 70}, {-128, 77}}};
  CheckGrowthThresholds(kCases);
}

TEST_CASE("A rating decays below (rating + 100) / 4 + 20",
          "[items-slice][items]") {
  constexpr std::array<ThresholdCase, 4> kCases{
      {{0, 45}, {-99, 20}, {99, 69}, {127, 76}}};
  CheckDecayThresholds(kCases);
}

TEST_CASE("Ratings at the limits draw nothing", "[items-slice][items]") {
  for (const std::int8_t rating : {std::int8_t{100}, std::int8_t{127}}) {
    items::EquipmentPart part{};
    part.classes[0] = rating;
    ScriptedHost host({0});
    CHECK(items::GrowEquipmentClass(part, 0, {}, host) == ItemsStatus::kOk);
    CHECK(part.classes[0] == rating);
    CHECK(host.bounds.empty());
  }
  items::EquipmentPart part{};
  part.classes[1] = -100;
  part.classes[2] = -128;
  ScriptedHost host({0});
  CHECK(items::GrowEquipmentClass(part, 0, {}, host) == ItemsStatus::kOk);
  CHECK(part.classes == items::PartClasses{1, -100, -128, 0, 0, 0, 0, 0});
  CHECK(host.bounds == std::vector<std::int32_t>{kGrowthBound});
}

TEST_CASE("A class growth decays the next two classes, wrapping at evil",
          "[items-slice][items]") {
  items::EquipmentPart part{};
  ScriptedHost host({0, 0, 0});
  CHECK(items::GrowEquipmentClass(part, 5, {0x30, true}, host) ==
        ItemsStatus::kOk);
  CHECK(part.classes == items::PartClasses{-1, -1, 0, 0, 0, 1, 0, 0});
  CHECK(host.notices ==
        std::vector<Notice>{{0x30, 5, items::StatChange::kIncrease},
                            {0x30, 0, items::StatChange::kDecrease},
                            {0x30, 1, items::StatChange::kDecrease}});
  items::EquipmentPart hidden{};
  ScriptedHost hidden_host({0, 0, 0});
  CHECK(items::GrowEquipmentClass(hidden, 5, {0x30, false}, hidden_host) ==
        ItemsStatus::kOk);
  CHECK(hidden.classes == part.classes);
  CHECK(hidden_host.notices.empty());
  for (const auto class_index : {-1, 6}) {
    ScriptedHost refused({0});
    CHECK(items::GrowEquipmentClass(part, class_index, {}, refused) ==
          ItemsStatus::kClassOutOfRange);
    CHECK(refused.bounds.empty());
  }
}

TEST_CASE("Armour affinities grow against the attack's affinity",
          "[items-slice][items]") {
  constexpr std::array<AffinityPair, 7> kOpposing{
      {{0, 0}, {3, 1}, {4, 2}, {1, 3}, {2, 4}, {6, 5}, {5, 6}}};
  CheckAffinityPairs(&items::GrowOpposingEquipmentAffinity, kOpposing);
}

TEST_CASE("Weapon affinities grow with the matching affinity",
          "[items-slice][items]") {
  constexpr std::array<AffinityPair, 7> kMatching{
      {{0, 0}, {1, 3}, {2, 4}, {3, 1}, {4, 2}, {5, 6}, {6, 5}}};
  CheckAffinityPairs(&items::GrowMatchingEquipmentAffinity, kMatching);
}

TEST_CASE("An action's first-hit affinity overrides the given affinity",
          "[items-slice][items]") {
  items::ItemAction action{};
  action.first_hit_affinity = 3;
  items::EquipmentPart part{};
  ScriptedHost host(std::vector<std::int32_t>(3, 0));
  CHECK(items::GrowMatchingEquipmentAffinity(action, part, 6, {}, host) ==
        ItemsStatus::kOk);
  CHECK(part.affinities == ExpectedAffinityGrowth({2, 4}));

  action.first_hit_affinity = 8;
  ScriptedHost refused_host({0});
  CHECK(
      items::GrowMatchingEquipmentAffinity(action, part, 0, {}, refused_host) ==
      ItemsStatus::kAffinityOutOfRange);
  for (const auto affinity : {-1, 7}) {
    CHECK(items::GrowOpposingEquipmentAffinity({}, part, affinity, {},
                                               refused_host) ==
          ItemsStatus::kAffinityOutOfRange);
  }
  CHECK(refused_host.bounds.empty());

  items::EquipmentPart unchanged{};
  ScriptedHost failed({46});
  CHECK(items::GrowOpposingEquipmentAffinity({}, unchanged, 0, {}, failed) ==
        ItemsStatus::kOk);
  CHECK(unchanged == items::EquipmentPart{});
  CHECK(failed.bounds == std::vector<std::int32_t>{kGrowthBound});
}

// ---------------------------------------------------------------------------
// Growth of the struck and striking equipment.

namespace {
struct ReachCase {
  std::uint8_t category{};
  std::vector<std::int32_t> bounds;
};

// With the shield raised and every limb armoured, an action category's reach
// shows in the candidate count the selection draws over.
void CheckStrikeReach(const std::vector<ReachCase>& cases) {
  for (const auto& [category, bounds] : cases) {
    INFO("category " << int{category});
    auto defender = MakeDefender();
    items::ItemAction action{};
    action.category = static_cast<VS::Content::ActionCategoryPolicy>(category);
    ScriptedHost host;
    CHECK(items::GrowDefenderEquipmentRatings(action, defender, {}, 2, host) ==
          ItemsStatus::kOk);
    CHECK(host.bounds == bounds);
  }
}

items::ItemAction ActionOfCategory(std::uint8_t category) {
  items::ItemAction action{};
  action.category = static_cast<VS::Content::ActionCategoryPolicy>(category);
  return action;
}

// Equipment rows whose classes and affinities hold `class_affinity`.
items::ClassAffinityCurrent RowsWith(std::size_t class_index,
                                     std::int16_t class_total,
                                     std::size_t affinity_index,
                                     std::int16_t affinity_total,
                                     std::int16_t effective_affinity) {
  items::ClassAffinityCurrent rows{};
  for (const auto row : {items::kEffectiveRow, items::kEquipmentRow}) {
    rows.classes[row][class_index] = class_total;
    rows.affinities[row][affinity_index] = affinity_total;
  }
  rows.affinities[items::kEffectiveRow][affinity_index] = effective_affinity;
  return rows;
}
}  // namespace

TEST_CASE("An action category decides which equipment a hit can strike",
          "[items-slice][items]") {
  const std::vector<std::int32_t> none;
  const std::vector<std::int32_t> shield_or_any_limb{7};
  const std::vector<std::int32_t> shield_or_hit_limb{2};
  const std::vector<std::int32_t> hit_limb{1};
  CheckStrikeReach({
      {0, none},
      {1, shield_or_any_limb},
      {2, shield_or_any_limb},
      {3, shield_or_any_limb},
      {4, shield_or_any_limb},
      {5, shield_or_hit_limb},
      {6, hit_limb},
      {7, shield_or_hit_limb},
      {8, hit_limb},
      {9, none},
      {10, none},
      {11, hit_limb},
      {12, hit_limb},
      {13, none},
      {14, shield_or_hit_limb},
      {15, none},
      {16, none},
      {255, none},
  });
}

TEST_CASE("A defender's growth refuses unknown actors and limbs",
          "[items-slice][items]") {
  auto defender = MakeDefender();
  defender.weapon_drawn.reset();
  ScriptedHost refused;
  CHECK(items::GrowDefenderEquipmentRatings(ActionOfCategory(1), defender,
                                            {1, 1}, 2, refused) ==
        ItemsStatus::kActorOutOfRange);
  CHECK(refused.bounds.empty());

  // An action that strikes only the hit limb needs no weapon-drawn state.
  ScriptedHost limb_only;
  CHECK(items::GrowDefenderEquipmentRatings(ActionOfCategory(6), defender,
                                            {1, 1}, 2,
                                            limb_only) == ItemsStatus::kOk);
  CHECK(limb_only.bounds ==
        std::vector<std::int32_t>{1, kGrowthBound, kGrowthBound});

  auto drawn = MakeDefender();
  for (const auto hit_limb : {-1, 6}) {
    ScriptedHost outside;
    CHECK(items::GrowDefenderEquipmentRatings(ActionOfCategory(5), drawn,
                                              {1, 1}, hit_limb, outside) ==
          ItemsStatus::kHitLimbOutOfRange);
    CHECK(outside.bounds.empty());
  }
}

TEST_CASE("A defender's struck limb is drawn from its armoured limbs",
          "[items-slice][items]") {
  auto defender = MakeDefender();
  defender.weapon_drawn = false;
  defender.limbs[1].max_hp = 0;
  defender.limbs[3].armor.armor.id = 0;
  // Candidates are limbs 0, 2, 4 and 5; draw 6 wraps to limb 4.
  ScriptedHost host({6, 0});
  CHECK(items::GrowDefenderEquipmentRatings(ActionOfCategory(1), defender,
                                            {2, 0}, 0,
                                            host) == ItemsStatus::kOk);
  const auto& armor = defender.limbs[4].armor;
  CHECK(armor.armor.classes[1] == 1);
  CHECK(armor.class_affinity == RowsWith(1, 1, 0, 0, 0));
  CHECK(host.notices ==
        std::vector<Notice>{{0x14, 1, items::StatChange::kIncrease}});
  CHECK(host.bounds.front() == 4);

  auto unarmoured = MakeDefender();
  unarmoured.limbs[1].max_hp = 0;
  ScriptedHost none;
  CHECK(items::GrowDefenderEquipmentRatings(ActionOfCategory(6), unarmoured,
                                            {1, 1}, 1,
                                            none) == ItemsStatus::kOk);
  CHECK(none.bounds.empty());
}

TEST_CASE("Growth keeps the full armour label and suppresses enemy notices",
          "[items-slice][items][native-item-identity]") {
  for (const bool shown : {true, false}) {
    auto defender = MakeDefender();
    defender.shows_notices = shown;
    defender.weapon_drawn = false;
    defender.limbs[0].notice_label = 257;
    ScriptedHost host({0, 0});
    CHECK(items::GrowDefenderEquipmentRatings(ActionOfCategory(1), defender,
                                              {2, 0}, 0,
                                              host) == ItemsStatus::kOk);
    CHECK(defender.limbs[0].armor.armor.classes[1] == 1);
    const auto expected =
        shown ? std::vector<Notice>{{257, 1, items::StatChange::kIncrease}}
              : std::vector<Notice>{};
    CHECK(host.notices == expected);
  }
}

TEST_CASE("A defender's raised shield grows with the attacker's affinity",
          "[items-slice][items]") {
  for (const bool shown : {true, false}) {
    auto defender = MakeDefender();
    defender.shows_notices = shown;
    defender.shield.gems[0].affinities[3] = 4;
    defender.shield.affinity_modifiers[3] = 10;
    ScriptedHost host({0, 0});
    CHECK(items::GrowDefenderEquipmentRatings(ActionOfCategory(5), defender,
                                              {0, 4}, 0,
                                              host) == ItemsStatus::kOk);
    CHECK(defender.shield.base.affinities[3] == 1);
    CHECK(defender.shield.class_affinity == RowsWith(0, 0, 3, 5, 15));
    const auto expected =
        shown ? std::vector<Notice>{{0xF1, 9, items::StatChange::kIncrease}}
              : std::vector<Notice>{};
    CHECK(host.notices == expected);
  }
}

TEST_CASE("An attacker's blade grows against the defender's ratings",
          "[items-slice][items]") {
  items::WeaponLoadout weapon{};
  weapon.blade.id = 1;
  weapon.gems[0].classes[2] = 5;
  ScriptedHost host({0, kNoDraw, kNoDraw, 0, kNoDraw, kNoDraw});
  CHECK(items::GrowAttackerWeaponRatings({}, weapon, true, {3, 2}, host) ==
        ItemsStatus::kOk);
  CHECK(weapon.blade.classes[2] == 1);
  CHECK(weapon.blade.affinities[3] == 1);
  CHECK(host.notices ==
        std::vector<Notice>{{0xF0, 2, items::StatChange::kIncrease},
                            {0xF0, 9, items::StatChange::kIncrease}});
  CHECK(weapon.class_affinity == RowsWith(2, 6, 3, 1, 1));
  CHECK(host.bounds.size() == 6);
}

TEST_CASE("An attacker's spell grows nothing and a bare weapon only rebuilds",
          "[items-slice][items]") {
  items::WeaponLoadout spell_weapon{};
  spell_weapon.blade.id = 1;
  spell_weapon.class_affinity.classes[0][0] = 99;
  items::ItemAction spell{};
  spell.type = items::kSpellActionType;
  ScriptedHost spell_host;
  CHECK(items::GrowAttackerWeaponRatings(spell, spell_weapon, true, {1, 1},
                                         spell_host) == ItemsStatus::kOk);
  CHECK(spell_weapon.class_affinity.classes[0][0] == 99);
  CHECK(spell_host.bounds.empty());

  items::WeaponLoadout bare{};
  bare.gems[0].classes[0] = 3;
  ScriptedHost bare_host;
  CHECK(items::GrowAttackerWeaponRatings({}, bare, true, {1, 1}, bare_host) ==
        ItemsStatus::kOk);
  CHECK(bare.class_affinity == RowsWith(0, 3, 0, 0, 0));
  CHECK(bare_host.bounds.empty());

  items::WeaponLoadout weapon{};
  weapon.blade.id = 1;
  ScriptedHost refused;
  CHECK(items::GrowAttackerWeaponRatings({}, weapon, true, {7, 0}, refused) ==
        ItemsStatus::kClassOutOfRange);
  CHECK(refused.bounds.empty());
}

TEST_CASE("Loadout rows rebuild from part and gem ratings",
          "[items-slice][items]") {
  items::ArmorLoadout armor{};
  armor.armor = MakePart(1, 2);
  armor.affinity_modifiers.fill(1);
  items::RebuildArmorClassAffinity(armor);
  auto expected_armor = RampCurrent({2, 1}, {2, -1});
  for (std::size_t i = 0; i < items::kAffinityCount; ++i) {
    expected_armor.affinities[items::kEffectiveRow][i] =
        static_cast<std::int16_t>(3 - static_cast<int>(i));
  }
  CHECK(armor.class_affinity == expected_armor);

  items::WeaponLoadout weapon{};
  weapon.blade = MakePart(1, 2);
  weapon.grip = MakePart(2, 50);
  weapon.gems = {MakePart(3, 1), MakePart(4, 1), items::EquipmentPart{}};
  items::RebuildWeaponClassAffinity(weapon);
  CHECK(weapon.class_affinity == RampCurrent({4, 3}, {4, -3}));

  items::ShieldLoadout shield{};
  shield.base = weapon.blade;
  shield.gems = weapon.gems;
  items::RebuildShieldClassAffinity(shield);
  CHECK(shield.class_affinity == weapon.class_affinity);
}

// ---------------------------------------------------------------------------
// Wear and recovery.

TEST_CASE("A PP gem raises a weapon's PP by 5%, truncating",
          "[items-slice][items]") {
  struct Case {
    std::int16_t base{};
    bool has_gem{};
    std::int16_t expected{};
  };
  const auto gemmed = WeaponWithPpGem();
  const items::WeaponLoadout plain{};
  for (const auto& [base, has_gem, expected] :
       {Case{32767, true, -31131}, Case{-100, true, -105}, Case{19, true, 19},
        Case{20, true, 21}, Case{20, false, 20}, Case{32767, false, 32767}}) {
    INFO("base " << base << " gem " << has_gem);
    CHECK(items::ApplyPpGemMultiplier(base, has_gem ? gemmed : plain) ==
          expected);
  }
}

namespace {
constexpr std::array<std::int32_t, items::kLimbCount> kLimbDpLoss{
    0, 5, -3, 301, 0, 0,
};

items::DefenderEquipment WornDefender() {
  auto defender = MakeDefender();
  defender.shield.current_dp = 100;
  for (auto& limb : defender.limbs) limb.armor.current_dp = 300;
  return defender;
}

std::array<std::uint16_t, items::kLimbCount> LimbDp(
    const items::DefenderEquipment& defender) {
  std::array<std::uint16_t, items::kLimbCount> dp{};
  for (std::size_t i = 0; i < items::kLimbCount; ++i) {
    dp[i] = defender.limbs[i].armor.current_dp;
  }
  return dp;
}
}  // namespace

TEST_CASE("A hit takes DP off the weapon, raised shield and struck armour",
          "[items-slice][items]") {
  items::WeaponLoadout weapon{};
  weapon.current_dp = 10;
  auto defender = WornDefender();
  CHECK(items::ConsumeHitEquipmentDp({}, weapon, defender, kLimbDpLoss, 15) ==
        ItemsStatus::kOk);
  CHECK(weapon.current_dp == 0);
  CHECK(defender.shield.current_dp == 85);
  CHECK(LimbDp(defender) == std::array<std::uint16_t, items::kLimbCount>{
                                300, 295, 303, 0, 300, 300});
}

TEST_CASE("Durable equipment consumes the whole native damage share",
          "[items-slice][equipment-deltas]") {
  items::WeaponLoadout weapon{};
  auto defender = WornDefender();
  weapon.current_dp = defender.shield.current_dp = 65535;
  defender.limbs[1].armor.current_dp = 65535;
  auto losses = kLimbDpLoss;
  losses[1] = 50000;
  REQUIRE(items::ConsumeHitEquipmentDp({}, weapon, defender, losses, 40000) ==
          ItemsStatus::kOk);
  CHECK(weapon.current_dp == 25535);
  CHECK(defender.shield.current_dp == 25535);
  CHECK(defender.limbs[1].armor.current_dp == 15535);
}

TEST_CASE("A spell spares the weapon and a lowered shield keeps its DP",
          "[items-slice][items]") {
  items::WeaponLoadout weapon{};
  items::ItemAction spell{};
  spell.type = items::kSpellActionType;
  weapon.current_dp = 10;
  auto lowered = WornDefender();
  lowered.weapon_drawn = false;
  CHECK(items::ConsumeHitEquipmentDp(spell, weapon, lowered, kLimbDpLoss, 15) ==
        ItemsStatus::kOk);
  CHECK(weapon.current_dp == 10);
  CHECK(lowered.shield.current_dp == 100);

  auto unknown = WornDefender();
  unknown.weapon_drawn.reset();
  CHECK(items::ConsumeHitEquipmentDp({}, weapon, unknown, kLimbDpLoss, 15) ==
        ItemsStatus::kActorOutOfRange);
  CHECK(LimbDp(unknown)[1] == 300);
}

namespace {
struct PpOutcome {
  std::uint16_t weapon{};
  std::uint16_t shield{};
  friend bool operator==(const PpOutcome&, const PpOutcome&) = default;
};

PpOutcome PpAfterHit(bool gems, std::int32_t dp_amount) {
  auto weapon = gems ? WeaponWithPpGem() : items::WeaponLoadout{};
  weapon.current_pp = 50;
  weapon.max_pp = 90;
  auto defender = MakeDefender();
  defender.shield.current_pp = 40;
  defender.shield.max_pp = 90;
  if (gems) defender.shield.gems[0].gem_effects = items::kPpGemEffect;
  CHECK(items::AccumulateHitEquipmentPp({}, weapon, defender, dp_amount) ==
        ItemsStatus::kOk);
  return {weapon.current_pp, defender.shield.current_pp};
}
}  // namespace

TEST_CASE("A hit adds a tenth of its DP as PP, up to the maximum",
          "[items-slice][items]") {
  CHECK(PpAfterHit(true, 100) == PpOutcome{60, 49});
  CHECK(PpAfterHit(true, 400) == PpOutcome{90, 78});
  CHECK(PpAfterHit(false, 100) == PpOutcome{60, 50});
}

TEST_CASE("A negative PP gain wraps and a spell or lowered shield adds none",
          "[items-slice][items]") {
  // A negative gain wraps below zero, as the original's unsigned store did.
  auto weapon = WeaponWithPpGem();
  weapon.current_pp = 5;
  weapon.max_pp = 90;
  auto lowered = MakeDefender();
  lowered.weapon_drawn = false;
  lowered.shield.current_pp = 40;
  CHECK(items::AccumulateHitEquipmentPp({}, weapon, lowered, -200) ==
        ItemsStatus::kOk);
  CHECK(weapon.current_pp == 65520);
  CHECK(lowered.shield.current_pp == 40);

  items::ItemAction spell{};
  spell.type = items::kSpellActionType;
  CHECK(items::AccumulateHitEquipmentPp(spell, weapon, lowered, 100) ==
        ItemsStatus::kOk);
  CHECK(weapon.current_pp == 65520);
  lowered.weapon_drawn.reset();
  CHECK(items::AccumulateHitEquipmentPp({}, weapon, lowered, 100) ==
        ItemsStatus::kActorOutOfRange);
}

TEST_CASE("An item's recovery is five points per stat factor",
          "[items-slice][items]") {
  VS::Content::ActionRule action;
  VS::test_support::AuthorHit(action, 0).stat_factor = 3;
  VS::test_support::AuthorHit(action, 1).stat_factor = 31;
  ScriptedHost fixed;
  CHECK(items::CalculateItemRecovery(action, 0, false, fixed) ==
        std::int16_t{15});
  CHECK(items::CalculateItemRecovery(action, 1, false, fixed) ==
        std::int16_t{155});
  CHECK(fixed.averaged_bounds.empty());

  ScriptedHost varied({0, 10});
  CHECK(items::CalculateItemRecovery(action, 0, true, varied) ==
        std::int16_t{10});
  CHECK(items::CalculateItemRecovery(action, 0, true, varied) ==
        std::int16_t{20});
  CHECK(varied.averaged_bounds == std::vector<std::int32_t>{11, 11});

  ScriptedHost low({0});
  CHECK(items::CalculateItemRecovery({}, 0, true, low) == std::int16_t{0});
  for (const auto hit : {-1, 2}) {
    ScriptedHost outside({0});
    CHECK_FALSE(
        items::CalculateItemRecovery(action, hit, true, outside).has_value());
    CHECK(outside.averaged_bounds.empty());
  }
}

// ---------------------------------------------------------------------------
// Inventory queries.

TEST_CASE("An item id counts what the inventory holds of it",
          "[items-slice][items]") {
  auto inventory = MakeInventory();
  InventoryValue(inventory.Add(
      items::MiscItem{VS::test_support::ItemDefinition(0x150), 4}));
  using Case = std::pair<std::int32_t, std::int32_t>;
  for (const auto& [id, expected] :
       {Case{0, 1}, Case{17, 1}, Case{18, 0}, Case{96, 1}, Case{97, 0},
        Case{143, 1}, Case{127, 0}, Case{261, 1}, Case{263, 0}, Case{0x150, 7},
        Case{0x151, 0}, Case{512, 0}, Case{-1, 0}}) {
    INFO("id " << id);
    CHECK(items::InventoryItemCount(id, inventory) == expected);
  }
}

namespace {
items::InventoryModel MiscStacks() {
  items::InventoryState state;
  state.misc = {{1, {VS::test_support::ItemDefinition(308), 5}},
                {2, {VS::test_support::ItemDefinition(0x150), 2}},
                {5, {VS::test_support::ItemDefinition(0x150), 1}}};
  return InventoryValue(items::InventoryModel::FromState(
      InventoryCatalog(), items::kCarriedPolicy, std::move(state)));
}
}  // namespace

TEST_CASE("Consuming a misc item takes one from the next stack holding it",
          "[items-slice][items]") {
  auto inventory = MiscStacks();
  std::uint16_t invoked = 3;
  const auto exhausted =
      InventoryHandle(inventory, items::InventoryTable::kMisc, 5);
  CHECK(InventoryValue(items::ConsumeMiscItem(0x150, invoked, inventory)));
  CHECK_FALSE(inventory.Check(exhausted));
  CHECK(inventory.State().misc.back().item.count == 2);
  CHECK(invoked == 3);
  // The scan wraps past the last slot.
  CHECK(InventoryValue(items::ConsumeMiscItem(0x150, invoked, inventory)));
  CHECK(inventory.State().misc.back().item.count == 1);
}

TEST_CASE("Consuming a misc item restarts below the invoked items and wraps",
          "[items-slice][items]") {
  auto inventory = MiscStacks();
  // An id below the invoked items scans from the first slot.
  std::uint16_t invoked = 7;
  CHECK(InventoryValue(items::ConsumeMiscItem(308, invoked, inventory)));
  CHECK(invoked == 0);
  CHECK(inventory.State().misc.front().item.count == 4);

  // Empty stacks are refused at the ownership boundary.
  invoked = 0;
  CHECK_FALSE(inventory.Add(
      items::MiscItem{VS::test_support::ItemDefinition(0x160), 0}));
  const auto before = inventory.State();
  CHECK_FALSE(
      InventoryValue(items::ConsumeMiscItem(0x160, invoked, inventory)));
  CHECK(inventory.State() == before);

  invoked = 9;
  CHECK_FALSE(
      InventoryValue(items::ConsumeMiscItem(0x170, invoked, inventory)));
  CHECK(invoked == 9);
}

TEST_CASE("Clearing a weapon slot empties the weapon and its parts",
          "[items-slice][items]") {
  auto inventory = MakeInventory();
  const auto weapon =
      InventoryHandle(inventory, items::InventoryTable::kWeapon);
  const auto blade = InventoryHandle(inventory, items::InventoryTable::kBlade);
  InventoryOk(inv::ClearItemSlot(weapon, inventory));
  CHECK_FALSE(inventory.Check(weapon));
  CHECK_FALSE(inventory.Check(blade));
  CHECK(inventory.State().grips.empty());
  CHECK(inventory.State().gems.size() == 2);
  const auto before = inventory.State();
  CHECK_FALSE(inv::ClearItemSlot(weapon, inventory));
  CHECK(inventory.State() == before);
}

TEST_CASE("Clearing a shield slot empties the shield and its gems",
          "[items-slice][items]") {
  auto inventory = MakeInventory();
  const auto shield =
      InventoryHandle(inventory, items::InventoryTable::kShield);
  const auto gem = InventoryHandle(inventory, items::InventoryTable::kGem, 6);
  const auto weapon_gem =
      InventoryHandle(inventory, items::InventoryTable::kGem, 2);
  InventoryOk(inv::ClearItemSlot(shield, inventory));
  CHECK_FALSE(inventory.Check(shield));
  CHECK_FALSE(inventory.Check(gem));
  CHECK(inventory.Check(weapon_gem));
  CHECK(inventory.State().shields.empty());
}

TEST_CASE("Clearing native parts and stacks refuses attached and foreign items",
          "[items-slice][items]") {
  auto inventory = MakeInventory();
  const auto other = inventory;
  InventoryOk(inv::ClearItemSlot(
      InventoryHandle(inventory, items::InventoryTable::kMisc), inventory));
  InventoryOk(inv::ClearItemSlot(
      InventoryHandle(inventory, items::InventoryTable::kArmor), inventory));
  const auto before = inventory.State();
  CHECK_FALSE(inv::ClearItemSlot(
      InventoryHandle(inventory, items::InventoryTable::kGrip, 1), inventory));
  CHECK_FALSE(inv::ClearItemSlot(
      InventoryHandle(other, items::InventoryTable::kArmor), inventory));
  CHECK(inventory.State() == before);
  CHECK(inventory.State().misc.empty());
}

TEST_CASE("A slot's occupancy returns its native identity",
          "[items-slice][items]") {
  const auto inventory = MakeInventory();
  using Case = std::tuple<ItemCategory, std::size_t, bool>;
  for (const auto& [category, index, expected] :
       {Case{ItemCategory::kWeapon, 0, true},
        Case{ItemCategory::kBlade, 0, true}, Case{ItemCategory::kGrip, 1, true},
        Case{ItemCategory::kGrip, 0, false},
        Case{ItemCategory::kShield, 0, true},
        Case{ItemCategory::kArmor, 0, true}, Case{ItemCategory::kGem, 4, true},
        Case{ItemCategory::kMisc, 0, true},
        Case{ItemCategory::kManage, 0, false}}) {
    INFO("category " << static_cast<int>(category) << " index " << index);
    const auto id = inv::ItemOccupancyId(category, index, inventory);
    CHECK(id.has_value() == expected);
    if (id) CHECK(inventory.Check(*id));
  }
  CHECK_THROWS_AS(inv::ItemOccupancyId(ItemCategory::kWeapon, 8, inventory),
                  std::out_of_range);
}

TEST_CASE("Each category projects its native ordering at policy capacity",
          "[items-slice][items]") {
  auto inventory = MakeInventory();
  for (const auto category :
       {ItemCategory::kWeapon, ItemCategory::kBlade, ItemCategory::kGrip,
        ItemCategory::kShield, ItemCategory::kArmor, ItemCategory::kGem,
        ItemCategory::kMisc}) {
    InventoryOk(inv::RebuildDisplayIndices(category, inventory));
    const auto table = inv::TableForCategory(category);
    REQUIRE(table.has_value());
    if (!table) continue;
    const auto order = inv::DisplayOrder(inventory, category);
    CHECK(order.size() == inventory.Policy().Capacity(*table));
    CHECK(order.front() == inventory.State().order.Rows(*table).front() + 1U);
  }
  CHECK(inv::DisplayOrder(inventory, ItemCategory::kManage).empty());
}

TEST_CASE("A display position is found and appended by 1-based slot",
          "[items-slice][items]") {
  std::array<std::uint16_t, 4> order{3, 1, 6, 0};
  CHECK(inv::FindDisplayPosition(order, 0) == 2);
  CHECK(inv::FindDisplayPosition(order, 5) == 3);
  CHECK(inv::FindDisplayPosition(order, 7) == 0);
  CHECK(inv::FindDisplayPosition(order, 255) == 0);

  auto inventory = MakeInventory();
  const auto item = InventoryHandle(inventory, items::InventoryTable::kGrip, 1);
  InventoryOk(inv::AppendDisplayIndex(inventory, item));
  InventoryOk(inv::AppendDisplayIndex(inventory, item));
  CHECK(inventory.State().order.grips == std::vector<std::uint16_t>{1});
}

TEST_CASE("Rebuilding a display order drops stale rows and lists new items",
          "[items-slice][items]") {
  auto inventory = VS::test_support::EmptyInventory();
  const auto first = InventoryValue(inventory.Add(MakeInventoryBlade(1)));
  const auto second = InventoryValue(inventory.Add(MakeInventoryBlade(3)));
  InventoryValue(inventory.Add(MakeInventoryBlade(6)));
  InventoryOk(
      inventory.SetOrder(items::InventoryTable::kBlade, std::array{second}));
  InventoryOk(inventory.Remove(first));
  InventoryOk(inv::RebuildDisplayIndices(ItemCategory::kBlade, inventory));
  CHECK(inventory.State().order.blades == std::vector<std::uint16_t>{1, 2});
  const auto expected = inventory.State();
  InventoryOk(inv::RebuildDisplayIndices(ItemCategory::kBlade, inventory));
  CHECK(inventory.State() == expected);
  CHECK_FALSE(inv::RebuildDisplayIndices(ItemCategory::kManage, inventory));
  CHECK(inventory.State() == expected);
}

TEST_CASE("Item counts and first empty slots follow the category tables",
          "[items-slice][items]") {
  const auto inventory = MakeInventory();
  using Case = std::tuple<ItemCategory, std::int32_t, std::size_t>;
  for (const auto& [category, count, empty] :
       {Case{ItemCategory::kWeapon, 1, 1}, Case{ItemCategory::kBlade, 1, 1},
        Case{ItemCategory::kGrip, 1, 0}, Case{ItemCategory::kShield, 1, 1},
        Case{ItemCategory::kArmor, 2, 2}, Case{ItemCategory::kGem, 4, 0},
        Case{ItemCategory::kMisc, 1, 1}, Case{ItemCategory::kManage, 0, 0}}) {
    INFO("category " << static_cast<int>(category));
    CHECK(inv::CountItems(category, inventory) == count);
    CHECK(inv::FirstEmptySlot(category, inventory) == empty);
  }

  auto full = VS::test_support::EmptyInventory();
  for (std::size_t i = 0;
       i < full.Policy().Capacity(items::InventoryTable::kMisc); ++i) {
    InventoryValue(
        full.Add(items::MiscItem{VS::test_support::ItemDefinition(323), 1}));
  }
  CHECK(inv::CountItems(ItemCategory::kMisc, full) == 64);
  CHECK(inv::FirstEmptySlot(ItemCategory::kMisc, full) == 64);
}

// ---------------------------------------------------------------------------
// Copying items between inventories.

namespace {
struct CopyBench {
  items::InventoryModel source = MakeInventory();
  items::InventoryModel target = VS::test_support::EmptyInventory();

  std::expected<items::ItemHandle, std::string> Copy(ItemCategory category,
                                                     std::size_t slot) {
    const auto table = inv::TableForCategory(category);
    if (!table) return std::unexpected("category has no item table");
    const auto item = source.HandleAt(*table, slot);
    if (!item) return std::unexpected("source instance is missing");
    return inv::CopyItem(target, *item, source);
  }
};
}  // namespace

TEST_CASE("Copied native parts take free slots with independent identities",
          "[items-slice][items]") {
  CopyBench bench;
  for (const auto& [category, slot] :
       {std::pair{ItemCategory::kBlade, 0U}, std::pair{ItemCategory::kGrip, 1U},
        std::pair{ItemCategory::kGem, 2U},
        std::pair{ItemCategory::kArmor, 0U}}) {
    const auto copied = InventoryValue(bench.Copy(category, slot));
    CHECK(copied.slot == 0);
    CHECK(bench.target.Check(copied));
    CHECK_FALSE(bench.source.Check(copied));
    CHECK_FALSE(InventoryValue(bench.target.Parent(copied)));
  }
}

TEST_CASE("A native part copy probe refuses invalid handles and full tables",
          "[items-slice][items]") {
  CopyBench bench;
  const auto source =
      InventoryHandle(bench.source, items::InventoryTable::kBlade);
  const auto before = bench.target.State();
  InventoryOk(inv::CanCopyItem(bench.target, source, bench.source));
  CHECK(bench.target.State() == before);
  CHECK_FALSE(inv::CopyItem(bench.target, items::ItemHandle{}, bench.source));
  for (std::size_t i = 0;
       i < bench.target.Policy().Capacity(items::InventoryTable::kBlade); ++i) {
    InventoryValue(bench.target.Add(MakeInventoryBlade(9)));
  }
  const auto full = bench.target.State();
  CHECK_FALSE(inv::CanCopyItem(bench.target, source, bench.source));
  CHECK_FALSE(bench.Copy(ItemCategory::kBlade, 0));
  CHECK(bench.target.State() == full);
}

TEST_CASE("A copied weapon copies its parts and points at their new slots",
          "[items-slice][items]") {
  CopyBench bench;
  InventoryValue(bench.target.Add(MakeInventoryBlade(9)));
  InventoryValue(bench.target.Add(MakeInventoryGem(263, 0)));
  const auto copied = InventoryValue(bench.Copy(ItemCategory::kWeapon, 0));
  const auto* weapon = bench.target.Weapon(copied);
  REQUIRE(weapon != nullptr);
  if (weapon == nullptr) return;
  CHECK(weapon->blade == 1);
  CHECK(weapon->grip == 0);
  CHECK(weapon->gems == items::GemSockets{1, std::nullopt, 2});
  CHECK_FALSE(weapon->equipped);
  CHECK(weapon->name == Name('W'));
}

TEST_CASE("A weapon copy probe or a bad weapon slot leaves the target alone",
          "[items-slice][items]") {
  CopyBench bench;
  InventoryValue(bench.Copy(ItemCategory::kWeapon, 0));
  const auto copied = bench.target.State();
  InventoryOk(inv::CanCopyItem(
      bench.target,
      InventoryHandle(bench.source, items::InventoryTable::kWeapon),
      bench.source));
  CHECK_FALSE(bench.Copy(ItemCategory::kWeapon, 8));
  CHECK(bench.target.State() == copied);
}

TEST_CASE("A weapon copy needs room for the weapon, its parts and its gems",
          "[items-slice][items]") {
  for (const auto table :
       {items::InventoryTable::kBlade, items::InventoryTable::kGrip,
        items::InventoryTable::kWeapon, items::InventoryTable::kGem}) {
    CopyBench bench;
    const auto capacity = bench.target.Policy().Capacity(table);
    const auto count =
        table == items::InventoryTable::kGem ? capacity - 1U : capacity;
    for (std::size_t i = 0; i < count; ++i) {
      if (table == items::InventoryTable::kBlade) {
        InventoryValue(bench.target.Add(MakeInventoryBlade(9)));
      } else if (table == items::InventoryTable::kGrip) {
        InventoryValue(bench.target.Add(VS::test_support::InventoryGrip()));
      } else if (table == items::InventoryTable::kGem) {
        InventoryValue(bench.target.Add(MakeInventoryGem(263, 0)));
      } else {
        InventoryValue(
            bench.target.Deliver(VS::test_support::InventoryWeapon()));
      }
    }
    const auto before = bench.target.State();
    CHECK_FALSE(bench.Copy(ItemCategory::kWeapon, 0));
    CHECK(bench.target.State() == before);
  }
}

TEST_CASE("A copied shield owns sparse gems without packed references",
          "[items-slice][items]") {
  CopyBench bench;
  InventoryValue(bench.target.Deliver(
      items::ShieldDelivery{.base = MakeInventoryArmor(127), .gems = {}}));
  const auto copied = InventoryValue(bench.Copy(ItemCategory::kShield, 0));
  const auto* shield = bench.target.Shield(copied);
  REQUIRE(shield != nullptr);
  if (shield == nullptr) return;
  CHECK(copied.slot == 1);
  CHECK(shield->gems == items::GemSockets{0, std::nullopt, 1});
  const auto gem = InventoryHandle(bench.target, items::InventoryTable::kGem);
  CHECK(InventoryValue(bench.target.Parent(gem)) == copied);
  CHECK_FALSE(bench.Copy(ItemCategory::kShield, 8));
}

TEST_CASE("A copied misc stack fills matching stacks before a new one",
          "[items-slice][items]") {
  CopyBench bench;
  InventoryValue(bench.target.Add(
      items::MiscItem{VS::test_support::ItemDefinition(0x150), 95}));
  InventoryValue(bench.target.Add(
      items::MiscItem{VS::test_support::ItemDefinition(0x151), 3}));
  InventoryOk(inv::CanCopyItem(
      bench.target, InventoryHandle(bench.source, items::InventoryTable::kMisc),
      bench.source));
  CHECK(bench.target.State().misc.front().item.count == 95);
  const auto copied = InventoryValue(bench.Copy(ItemCategory::kMisc, 0));
  CHECK(copied.slot == 2);
  CHECK(bench.target.State().misc.front().item.count == 100);
  CHECK(bench.target.State().misc.back().item.count == 2);
  CHECK(bench.target.State().order.misc == std::vector<std::uint16_t>{0, 1});
  InventoryOk(bench.target.RebuildOrder(items::InventoryTable::kMisc));
  CHECK(bench.target.State().order.misc == std::vector<std::uint16_t>{0, 1, 2});
}

TEST_CASE("A copied misc stack that fits merges without a new stack",
          "[items-slice][items]") {
  CopyBench fits;
  const auto original = InventoryValue(fits.target.Add(
      items::MiscItem{VS::test_support::ItemDefinition(0x150), 90}));
  CHECK(InventoryValue(fits.Copy(ItemCategory::kMisc, 0)) == original);
  CHECK(fits.target.State().misc.front().item.count == 97);
  CHECK(fits.target.State().misc.size() == 1);
  CHECK_FALSE(fits.Copy(ItemCategory::kMisc, 64));
}

TEST_CASE("A misc copy into a full table only merges", "[items-slice][items]") {
  CopyBench full;
  for (std::size_t i = 0;
       i < full.target.Policy().Capacity(items::InventoryTable::kMisc); ++i) {
    InventoryValue(full.target.Add(
        items::MiscItem{VS::test_support::ItemDefinition(0x151), 1}));
  }
  const auto before = full.target.State();
  CHECK_FALSE(full.Copy(ItemCategory::kMisc, 0));
  CHECK(full.target.State() == before);
  InventoryOk(full.target.Remove(
      InventoryHandle(full.target, items::InventoryTable::kMisc, 10)));
  const auto receiving = InventoryValue(full.target.Add(
      items::MiscItem{VS::test_support::ItemDefinition(0x150), 50}));
  CHECK(InventoryValue(full.Copy(ItemCategory::kMisc, 0)) == receiving);
  CHECK(full.target.State().misc[10].item.count == 57);
}

TEST_CASE("Ashley's equipped loadouts store back into their inventory slots",
          "[items-slice][items]") {
  inv::EquippedLoadouts ashley{};
  auto inventory = MakeInventory();
  ashley.weapon = ExpectedInventoryWeapon(inventory);
  ashley.weapon.current_dp = 77;
  const auto armor = InventoryHandle(inventory, items::InventoryTable::kArmor);
  InventoryOk(
      items::LoadInventoryArmorStats(ashley.limb_armor[2], armor, inventory));
  ashley.limb_armor[2].current_dp = 33;
  InventoryOk(inv::StoreEquippedStats(ashley, inventory));
  CHECK(inventory.State().blades.front().item.durability.dp == 77);
  CHECK(inventory.State().armor.front().item.durability.dp == 33);
  CHECK(ashley.weapon.blade.current_dp == 77);
  const auto stored = inventory.State();
  const auto foreign = inventory;
  ashley.shield = ExpectedInventoryShield(foreign);
  ashley.weapon.current_dp = 12;
  const auto source = ashley.weapon;
  CHECK_FALSE(inv::StoreEquippedStats(ashley, inventory));
  CHECK(inventory.State() == stored);
  CHECK(ashley.weapon == source);
}

TEST_CASE("Unequipping clears Ashley's loadout and every equipped mark",
          "[items-slice][items]") {
  auto inventory = MakeInventory();
  items::AshleyWeaponState ashley{};
  ashley.weapon.blade.id = 4;
  auto expected_ashley = ashley;
  FakeStatusHost expected_host(0);
  InventoryOk(items::EquipAshleyWeapon(expected_ashley, std::nullopt, inventory,
                                       expected_host));
  FakeStatusHost host(0);
  InventoryOk(inv::UnequipWeapon(ashley, inventory, host));
  CHECK(ashley.weapon == expected_ashley.weapon);
  for (const auto& weapon : inventory.State().weapons) {
    CHECK_FALSE(weapon.item.equipped);
  }
  CHECK(inventory.State().shields.front().item.equipped);
}

TEST_CASE("Unequipping a shield clears it and every equipped shield mark",
          "[items-slice][items]") {
  auto inventory = MakeInventory();
  FakeStatusHost expected_host(0);
  FakeStatusHost host(0);
  items::ShieldLoadout shield{};
  shield.base.id = 4;
  auto expected_shield = shield;
  InventoryOk(items::EquipAshleyShield(expected_shield, std::nullopt, inventory,
                                       expected_host));
  InventoryOk(inv::UnequipShield(shield, inventory, host));
  CHECK(shield == expected_shield);
  for (const auto& entry : inventory.State().shields) {
    CHECK_FALSE(entry.item.equipped);
  }
}

// ---------------------------------------------------------------------------
// Loot.

TEST_CASE("Alias-free loot keeps weapon parts and present limb armor",
          "[items-slice][items][native-equipment-identity]") {
  auto inventory = InventoryValue(items::InventoryModel::Create(
      NativeEquipmentCatalog(), items::kCarriedPolicy));
  const auto weapon = InventoryValue(inventory.Deliver(NativeWeapon()));
  const auto armor =
      InventoryValue(inventory.Add(NativeArmor("helm.native", 143)));
  items::EnemyDrops enemy;
  InventoryOk(items::LoadInventoryWeaponStats(enemy.weapon, weapon, inventory));
  InventoryOk(
      items::LoadInventoryArmorStats(enemy.limb_armor[2], armor, inventory));
  enemy.equipment_drop_chances.weapon = {1, 1};
  enemy.equipment_drop_chances.armor[2] = {1, 1};
  ScriptedHost random({0, 0, 0, 0});
  FakeLootFlow loot;
  items::QueueEnemyLoot(enemy, loot, random, inventory.Items());
  REQUIRE(loot.pushed.size() == 1);
  const auto& dropped = loot.pushed.front();
  CHECK(dropped.weapon.blade.definition == "blade.native");
  CHECK(dropped.weapon.grip.definition == "grip.native");
  const auto& gem = dropped.weapon.gems[2];
  if (!gem) FAIL("Native loot lost its third socket");
  CHECK(gem->definition == "gem.other");
  CHECK_FALSE(dropped.weapon.gems[1]);
  CHECK(dropped.armor[0].armor.definition == "helm.native");
  CHECK(dropped.armor[0].armor.material == "material.mithril");
}

namespace {
items::WeaponLoadout DroppingWeapon(std::uint8_t drop_rate) {
  items::WeaponLoadout weapon{};
  weapon.blade = MakePart(0x11, 2);
  weapon.grip = MakePart(96, 1);
  weapon.grip.category = 1;
  weapon.grip.gem_slots = 3;
  weapon.gems = {MakePart(261, 1), items::EquipmentPart{}, MakePart(263, 0)};
  weapon.name = Name('D');
  weapon.drop_rate = drop_rate;
  return weapon;
}

items::LootedWeapon ExpectedLootedWeapon(const items::WeaponLoadout& base) {
  items::LootedWeapon looted{};
  InventoryOk(items::WriteInventoryBladeStats(looted.blade, base.blade,
                                              *InventoryCatalog()));
  InventoryOk(items::WriteInventoryGripStats(looted.grip, base.grip,
                                             *InventoryCatalog()));
  looted.gems.resize(items::kWeaponGemCount);
  for (std::size_t socket = 0; socket < base.gems.size(); ++socket) {
    if (base.gems[socket].id == 0) continue;
    items::GemItem gem;
    InventoryOk(items::WriteInventoryGemStats(gem, base.gems[socket],
                                              *InventoryCatalog()));
    looted.gems[socket] = std::move(gem);
  }
  looted.name = base.name;
  looted.header.difficulty_flags = items::kLootDropped;
  return looted;
}
}  // namespace

TEST_CASE("An enemy's weapon drops when the draw is below its rate",
          "[items-slice][items]") {
  const auto weapon = DroppingWeapon(10);
  items::LootedWeapon looted{};
  ScriptedHost missed({10});
  CHECK_FALSE(
      items::RollEnemyWeaponDrop(looted, weapon, missed, *InventoryCatalog()));
  CHECK(looted == items::LootedWeapon{});
  CHECK(missed.bounds == std::vector<std::int32_t>{items::kDropRateDraw});

  ScriptedHost hit({9});
  CHECK(items::RollEnemyWeaponDrop(looted, weapon, hit, *InventoryCatalog()));
  CHECK(looted == ExpectedLootedWeapon(weapon));

  // A rate of 0 never drops; 255 always does, since draws are below 255.
  ScriptedHost never({0});
  CHECK_FALSE(items::RollEnemyWeaponDrop(looted, DroppingWeapon(0), never,
                                         *InventoryCatalog()));
  ScriptedHost always({254});
  CHECK(items::RollEnemyWeaponDrop(looted, DroppingWeapon(255), always,
                                   *InventoryCatalog()));
}

TEST_CASE("An enemy's shield and accessory drop as native inventory values",
          "[items-slice][items]") {
  items::ShieldLoadout shield{};
  shield.base = MakePart(127, 3);
  shield.base.category = 1;
  shield.gems = {items::EquipmentPart{}, MakePart(262, 1),
                 items::EquipmentPart{}};
  shield.drop_rate = 1;
  items::LootedShield looted_shield{};
  ScriptedHost host({0, 0, 1});
  CHECK(items::RollEnemyShieldDrop(looted_shield, shield, host,
                                   *InventoryCatalog()));
  items::LootedShield expected_shield{};
  InventoryOk(items::WriteInventoryArmorStats(
      expected_shield.shield, shield.base, *InventoryCatalog()));
  expected_shield.gems.resize(items::kWeaponGemCount);
  items::GemItem gem;
  InventoryOk(
      items::WriteInventoryGemStats(gem, shield.gems[1], *InventoryCatalog()));
  expected_shield.gems[1] = std::move(gem);
  expected_shield.header.difficulty_flags = items::kLootDropped;
  CHECK(looted_shield == expected_shield);

  items::AccessorySpawnLoadout accessory{};
  accessory.accessory = MakePart(207, -1);
  accessory.drop_rate = 1;
  items::LootedArmor looted_accessory{};
  CHECK(items::RollEnemyAccessoryDrop(looted_accessory, accessory, host,
                                      *InventoryCatalog()));
  items::LootedArmor expected_accessory{};
  InventoryOk(items::WriteInventoryArmorStats(
      expected_accessory.armor, accessory.accessory, *InventoryCatalog()));
  expected_accessory.header.difficulty_flags = items::kLootDropped;
  CHECK(looted_accessory == expected_accessory);

  items::LootedArmor missed{};
  CHECK_FALSE(items::RollEnemyAccessoryDrop(missed, accessory, host,
                                            *InventoryCatalog()));
  CHECK(missed == items::LootedArmor{});
}

TEST_CASE("Dropped armour fills the first free armour slot",
          "[items-slice][items]") {
  items::ArmorLoadout armor{};
  armor.armor = MakePart(143, 2);
  armor.drop_rate = 200;
  std::array<items::LootedArmor, items::kLootArmorSlots> looted{};
  ScriptedHost host({0, 0, 0});
  CHECK(items::RollEnemyArmorDrop(looted, armor, host, *InventoryCatalog()));
  items::LootedArmor expected{};
  InventoryOk(items::WriteInventoryArmorStats(expected.armor, armor.armor,
                                              *InventoryCatalog()));
  expected.header.difficulty_flags = items::kLootDropped;
  CHECK(looted[0] == expected);
  CHECK(looted[1] == items::LootedArmor{});
  CHECK(items::RollEnemyArmorDrop(looted, armor, host, *InventoryCatalog()));
  CHECK(looted[1] == expected);

  // With both slots full the draw is still taken and nothing drops.
  const auto full = looted;
  CHECK_FALSE(
      items::RollEnemyArmorDrop(looted, armor, host, *InventoryCatalog()));
  CHECK(looted == full);
  CHECK(host.bounds.size() == 3);
}

TEST_CASE("An enemy's guaranteed and random items fill the item rows",
          "[items-slice][items]") {
  items::BattleLoot loot{};
  loot.misc[0] = {3, {VS::test_support::ItemDefinition(323), 9}};
  const std::array<items::MiscItemStack, items::kGuaranteedDropCount> none{};
  CHECK_FALSE(
      items::CopyGuaranteedEnemyItemDrops(loot, none, *InventoryCatalog()));
  CHECK(loot.misc[0] == items::LootedItem{});

  const std::array<items::MiscItemStack, items::kGuaranteedDropCount> stacks{
      {{0, 4}, {0x150, 3}}};
  CHECK(items::CopyGuaranteedEnemyItemDrops(loot, stacks, *InventoryCatalog()));
  CHECK(loot.misc[0] == items::LootedItem{});
  CHECK(loot.misc[1] ==
        items::LootedItem{items::kLootDropped,
                          {VS::test_support::ItemDefinition(0x150), 3}});
}

TEST_CASE("An enemy's random item fills the third item row when drawn",
          "[items-slice][items]") {
  items::BattleLoot loot{};
  ScriptedHost host({5, 4});
  CHECK_FALSE(
      items::RollEnemyItemDrop(loot, {0, 255}, host, *InventoryCatalog()));
  CHECK(host.bounds.empty());
  CHECK_FALSE(
      items::RollEnemyItemDrop(loot, {0x160, 5}, host, *InventoryCatalog()));
  CHECK(loot.misc[2] == items::LootedItem{});
  CHECK(items::RollEnemyItemDrop(loot, {0x161, 5}, host, *InventoryCatalog()));
  CHECK(loot.misc[2] ==
        items::LootedItem{items::kLootDropped,
                          {VS::test_support::ItemDefinition(0x161), 1}});
}

namespace {
items::EnemyDrops ArmouredEnemy() {
  items::EnemyDrops enemy{};
  enemy.actor_id = 4;
  enemy.weapon = DroppingWeapon(1);
  enemy.equipment_drop_chances.weapon = {1,
                                         items::kLegacyDropChanceDenominator};
  enemy.shield.base = MakePart(127, 3);
  enemy.shield.drop_rate = 1;
  enemy.equipment_drop_chances.shield = {1,
                                         items::kLegacyDropChanceDenominator};
  enemy.accessory.accessory = MakePart(207, 1);
  enemy.accessory.drop_rate = 1;
  enemy.equipment_drop_chances.accessory = {
      1, items::kLegacyDropChanceDenominator};
  enemy.limb_armor[1].armor = MakePart(143, 2);
  enemy.limb_armor[1].drop_rate = 1;
  enemy.equipment_drop_chances.armor[1] = {1,
                                           items::kLegacyDropChanceDenominator};
  enemy.limb_armor[4].armor = MakePart(144, 2);
  enemy.limb_armor[4].drop_rate = 1;
  enemy.equipment_drop_chances.armor[4] = {1,
                                           items::kLegacyDropChanceDenominator};
  enemy.random_item = {0x170, 1};
  return enemy;
}
}  // namespace

TEST_CASE("Enemy loot uses exact equipment drop chance denominators",
          "[items-slice][items]") {
  items::EnemyDrops enemy{};
  enemy.actor_id = 3;
  enemy.weapon = DroppingWeapon(0);
  enemy.equipment_drop_chances.weapon = {513, 1024};

  FakeLootFlow dropped;
  ScriptedHost below_threshold({512, 0, 0});
  items::QueueEnemyLoot(enemy, dropped, below_threshold, *InventoryCatalog());
  CHECK(below_threshold.bounds ==
        std::vector<std::int32_t>{1024, items::kDropRateDraw,
                                  items::kDropRateDraw});
  REQUIRE(dropped.pushed.size() == 1);
  CHECK(dropped.pushed.front().weapon == ExpectedLootedWeapon(enemy.weapon));

  FakeLootFlow missed;
  ScriptedHost at_threshold({513, 0, 0});
  items::QueueEnemyLoot(enemy, missed, at_threshold, *InventoryCatalog());
  CHECK(at_threshold.bounds == below_threshold.bounds);
  CHECK(missed.calls == std::vector<std::string>{"reserve", "release"});
  CHECK(missed.pushed.empty());
}

TEST_CASE("An enemy's loot is rolled into a reserved list entry",
          "[items-slice][items]") {
  const auto enemy = ArmouredEnemy();
  FakeLootFlow list;
  ScriptedHost host({0, 9, 9, 0, 0, 0});
  items::QueueEnemyLoot(enemy, list, host, *InventoryCatalog());
  CHECK(host.bounds == std::vector<std::int32_t>(6, items::kDropRateDraw));
  CHECK(list.calls == std::vector<std::string>{"reserve", "push"});
  CHECK(list.droppers == std::vector<std::int32_t>{4});
  REQUIRE(list.pushed.size() == 1);
  CHECK(list.pushed.front().weapon == ExpectedLootedWeapon(enemy.weapon));
}

TEST_CASE("An enemy's rolled loot keeps only the equipment that dropped",
          "[items-slice][items]") {
  FakeLootFlow list;
  ScriptedHost host({0, 9, 9, 0, 0, 0});
  items::QueueEnemyLoot(ArmouredEnemy(), list, host, *InventoryCatalog());
  REQUIRE(list.pushed.size() == 1);
  const auto& loot = list.pushed.front();
  CHECK(loot.shield == items::LootedShield{});
  CHECK(loot.accessory == items::LootedArmor{});
  CHECK(loot.armor[0].armor.definition ==
        VS::test_support::ItemDefinition(143));
  CHECK(loot.armor[1].armor.definition ==
        VS::test_support::ItemDefinition(144));
  CHECK(loot.misc[2] ==
        items::LootedItem{items::kLootDropped,
                          {VS::test_support::ItemDefinition(0x170), 1}});
}

TEST_CASE("An enemy's loot entry is released when nothing new drops",
          "[items-slice][items]") {
  items::EnemyDrops bare{};
  bare.actor_id = 2;
  FakeLootFlow nothing;
  ScriptedHost nothing_host;
  items::QueueEnemyLoot(bare, nothing, nothing_host, *InventoryCatalog());
  CHECK(nothing_host.bounds ==
        std::vector<std::int32_t>(3, items::kDropRateDraw));
  CHECK(nothing.calls == std::vector<std::string>{"reserve", "release"});

  auto listed_enemy = ArmouredEnemy();
  listed_enemy.guaranteed_items = {{0x150, 1}};
  FakeLootFlow listed;
  listed.listed = {4};
  ScriptedHost listed_host;
  items::QueueEnemyLoot(listed_enemy, listed, listed_host, *InventoryCatalog());
  CHECK(listed.calls == std::vector<std::string>{"reserve", "release"});

  FakeLootFlow full;
  full.can_reserve = false;
  ScriptedHost full_host;
  items::QueueEnemyLoot(listed_enemy, full, full_host, *InventoryCatalog());
  CHECK(full.calls == std::vector<std::string>{"reserve"});
  CHECK(full_host.bounds.empty());
}

TEST_CASE("Pending enemy loot opens once the reward stage passes",
          "[items-slice][items]") {
  using Case = std::tuple<std::int32_t, bool, std::string>;
  for (const auto& [stage, empty, call] :
       {Case{2, false, "wait"}, Case{-1, false, "wait"},
        Case{3, true, "ability-reward"}, Case{3, false, "open-enemy"}}) {
    FakeLootFlow flow;
    flow.reward_stage = stage;
    flow.empty = empty;
    items::OpenPendingEnemyLoot(flow, flow);
    CHECK(flow.calls == std::vector<std::string>{call});
  }
}

TEST_CASE("Scripted loot is listed under the script's dropper",
          "[items-slice][items]") {
  const std::array<items::MiscItemStack, items::kGuaranteedDropCount> loot{
      {{0x150, 2}, {0, 0}}};
  FakeLootFlow flow;
  items::PresentScriptedLoot(loot, flow, flow, *InventoryCatalog());
  CHECK(flow.calls ==
        std::vector<std::string>{"reserve", "push", "open-scripted"});
  CHECK(flow.droppers ==
        std::vector<std::int32_t>{items::kScriptedLootDropper});

  const std::array<items::MiscItemStack, items::kGuaranteedDropCount> none{};
  FakeLootFlow empty;
  items::PresentScriptedLoot(none, empty, empty, *InventoryCatalog());
  CHECK(empty.calls ==
        std::vector<std::string>{"reserve", "release", "resume"});

  FakeLootFlow listed;
  listed.can_reserve = false;
  listed.empty = false;
  items::PresentScriptedLoot(loot, listed, listed, *InventoryCatalog());
  CHECK(listed.calls == std::vector<std::string>{"reserve", "open-scripted"});
}

TEST_CASE("Leaving a room resets the loot pages before clearing the list",
          "[items-slice][items]") {
  FakeLootFlow flow;
  items::ClearRoomLootList(flow, flow);
  CHECK(flow.calls == std::vector<std::string>{"reset-paging", "clear"});
}

namespace {
struct ChestSpot {
  std::int16_t x{};
  std::int16_t z{};
  std::int16_t layer{};
  std::int16_t opened_flag{};
};

items::TreasureChest Chest(const ChestSpot& spot) {
  items::TreasureChest chest{};
  chest.tile_x = spot.x;
  chest.tile_z = spot.z;
  chest.layer = spot.layer;
  chest.lid_rotation_id = static_cast<std::int16_t>(spot.x + 100);
  chest.is_open = 7;
  chest.opened_flag = spot.opened_flag;
  return chest;
}
}  // namespace

TEST_CASE("A room's chest is found by its tile and layer",
          "[items-slice][items]") {
  const std::array<items::TreasureChest, 3> chests{
      Chest({1, 2, 0, 0}), Chest({1, 2, 1, 0}), Chest({5, 6, 1, 0})};
  CHECK(items::TreasureChestAtTile(chests, 1, 2, 1) == std::size_t{1});
  CHECK(items::TreasureChestAtTile(chests, 5, 6, 1) == std::size_t{2});
  CHECK_FALSE(items::TreasureChestAtTile(chests, 5, 6, 0).has_value());
  CHECK_FALSE(items::TreasureChestAtTile(chests, 0x10001, 2, 0).has_value());
  CHECK_FALSE(items::TreasureChestAtTile({}, 1, 2, 0).has_value());
}

TEST_CASE("A room's chests open again when their script flag is set",
          "[items-slice][items]") {
  std::array<items::TreasureChest, 3> chests{
      Chest({1, 2, 0, 0x20}), Chest({3, 4, 0, 0x21}), Chest({5, 6, 0, 0x7C40})};
  FakeChestHost host;
  host.set_flags = {0x3E0, -32768};
  items::RestoreRoomChestStates(chests, host);
  CHECK(host.queried == std::vector<std::int16_t>{0x3E0, 0x3E1, -32768});
  CHECK(chests[0].is_open == 1);
  CHECK(chests[1].is_open == 0);
  CHECK(chests[2].is_open == 1);
  CHECK(host.lids == std::vector<std::int16_t>{101, 105});
  CHECK(host.passabilities ==
        std::vector<std::pair<std::int16_t, std::uint8_t>>{
            {1, items::kOpenChestPassability},
            {3, items::kClosedChestPassability},
            {5, items::kOpenChestPassability}});
}

TEST_CASE("A room's chest section holds whole chest records",
          "[items-slice][items]") {
  constexpr auto kChestBytes =
      static_cast<std::uint32_t>(items::layout::kTreasureChestBytes);
  CHECK(items::RoomTreasureChests(std::nullopt) == 0);
  CHECK(items::RoomTreasureChests(0U) == 0);
  CHECK(items::RoomTreasureChests(kChestBytes - 1) == 0);
  CHECK(items::RoomTreasureChests(kChestBytes * 3 + 5) == 3);

  std::array<items::TreasureChest, 2> chests{Chest({1, 2, 0, 0}),
                                             Chest({3, 4, 0, 0})};
  items::BattleLoot loot{};
  loot.misc[0] = {items::kLootDropped,
                  {VS::test_support::ItemDefinition(0x150), 2}};
  CHECK(items::LoadRoomChestLoot(chests, loot) == ItemsStatus::kOk);
  CHECK(chests[0].loot == loot);
  CHECK(chests[1].loot == items::BattleLoot{});
  CHECK(items::LoadRoomChestLoot({}, loot) == ItemsStatus::kNoChests);
}

// ---------------------------------------------------------------------------
// Live bindings.

namespace {
std::string Refused(std::string_view operation, std::string_view reason) {
  return std::string(operation) + " refused: " + std::string(reason);
}

constexpr int CategoryId(ItemCategory category) {
  return static_cast<int>(category);
}
}  // namespace

TEST_CASE("Ashley's live inventory counts item ids", "[items-slice][items]") {
  LiveItemsState state;
  InventoryValue(items::LiveInventory().Add(MakeInventoryBlade(7)));
  InventoryValue(items::LiveInventory().Add(
      items::MiscItem{VS::test_support::ItemDefinition(323), 9}));
  CHECK(items::CountLiveInventoryItem(7) == 1);
  CHECK(items::CountLiveInventoryItem(8) == 0);
  CHECK(items::CountLiveInventoryItem(323) == 9);
  CHECK(items::CountLiveInventoryItem(512) == 0);
  const auto saved = VS::State::LiveScriptFlag(1023);
  for (const auto [id, count] : {std::pair{7, 1}, std::pair{8, 0},
                                 std::pair{323, 9}, std::pair{512, 0}}) {
    const VS::Event::ScriptInstruction instruction{
        .command = {.opcode = 0x52, .arguments = {id, 1023}},
        .location = {},
        .thread = 0};
    CHECK(VS::Event::ScriptStoreInventoryItemPresence(instruction,
                                                      VS::Event::LiveScriptVm())
              .kind == VS::Event::ScriptFlowKind::kAdvance);
    CHECK(VS::State::LiveScriptFlag(1023) == count);
  }
  VS::State::SetLiveScriptFlag(1023, saved);
}

TEST_CASE("Ashley's live inventory consumes misc items from the invoked slot",
          "[items-slice][items]") {
  LiveItemsState state;
  items::ReplaceLiveInventory(MakeInventory());
  items::LiveInvokedMiscSlot() = 5;
  CHECK(items::ConsumeLiveMiscItem(0x150) == 1);
  CHECK(items::LiveInventory().State().misc.front().item.count == 6);
  CHECK(items::LiveInvokedMiscSlot() == 5);
  // An id below the invoked items rescans from the first slot.
  CHECK(items::ConsumeLiveMiscItem(0x100) == 0);
  CHECK(items::LiveInvokedMiscSlot() == 0);
  CHECK(items::LiveInventory().State().misc.front().item.count == 6);
}

TEST_CASE("Ashley's live inventory refuses categories outside its tables",
          "[items-slice][items]") {
  LiveItemsState state;
  items::ReplaceLiveInventory(MakeInventory());
  const auto before = items::LiveInventory().State();
  ItemsWarnings warnings;
  CHECK(inv::CountLiveItems(8, nullptr) == 0);
  CHECK(inv::FindLiveFirstEmptySlot(-1, nullptr) == 0);
  // The manage row has no display order.
  CHECK(inv::FindLiveDisplayPosition(CategoryId(ItemCategory::kManage), 0) ==
        0);
  inv::RebuildLiveDisplayIndices(CategoryId(ItemCategory::kManage));
  inv::RebuildLiveDisplayIndices(8);
  constexpr std::string_view kCategory =
      "item category outside the inventory tables";
  CHECK(warnings.messages == std::vector<std::string>{
                                 Refused("CountItems", kCategory),
                                 Refused("FirstEmptySlot", kCategory),
                                 Refused("FindDisplayPosition", kCategory),
                                 Refused("RebuildDisplayIndices", kCategory),
                                 Refused("RebuildDisplayIndices", kCategory),
                             });
  CHECK(items::LiveInventory().State() == before);
}

TEST_CASE("Ashley's live inventory counts and finds slots in any inventory",
          "[items-slice][items]") {
  LiveItemsState state;
  items::ReplaceLiveInventory(MakeInventory());
  ItemsWarnings warnings;

  CHECK(inv::CountLiveItems(CategoryId(ItemCategory::kGem), nullptr) == 4);
  CHECK(inv::FindLiveFirstEmptySlot(CategoryId(ItemCategory::kGrip), nullptr) ==
        0);
  auto full = VS::test_support::EmptyInventory();
  for (std::size_t i = 0;
       i < full.Policy().Capacity(items::InventoryTable::kMisc); ++i) {
    InventoryValue(
        full.Add(items::MiscItem{VS::test_support::ItemDefinition(323), 1}));
  }
  CHECK(inv::CountLiveItems(CategoryId(ItemCategory::kMisc), &full) == 64);
  CHECK(inv::FindLiveFirstEmptySlot(CategoryId(ItemCategory::kMisc), &full) ==
        64);
  CHECK(warnings.messages.empty());
}

TEST_CASE("Ashley's live inventory commits slot, display and copy changes",
          "[items-slice][items]") {
  LiveItemsState state;
  items::ReplaceLiveInventory(MakeInventory());
  auto& inventory = items::LiveInventory();
  ItemsWarnings warnings;

  const auto misc = InventoryHandle(inventory, items::InventoryTable::kMisc);
  inv::ClearLiveItemSlot(misc);
  CHECK_FALSE(inventory.Check(misc));

  inv::RebuildLiveDisplayIndices(CategoryId(ItemCategory::kGem));
  CHECK(inventory.State().order.gems == std::vector<std::uint16_t>{2, 4, 6, 7});
  CHECK(inv::FindLiveDisplayPosition(CategoryId(ItemCategory::kGem), 4) == 2);
  CHECK(inv::FindLiveDisplayPosition(CategoryId(ItemCategory::kGem), 3) == 0);

  auto other = VS::test_support::EmptyInventory();
  const auto copied = InventoryValue(inv::CopyLiveItem(
      other, InventoryHandle(inventory, items::InventoryTable::kBlade),
      inventory));
  CHECK(copied.slot == 0);
  CHECK(other.State().blades.front().item ==
        inventory.State().blades.front().item);
  CHECK(warnings.messages.empty());
}

TEST_CASE("A live misc copy changes only the destination inventory",
          "[items-slice][items]") {
  LiveItemsState state;
  items::ReplaceLiveInventory(MakeInventory());
  const auto before = items::LiveInventory().State();
  ItemsWarnings warnings;
  auto other = VS::test_support::EmptyInventory();
  InventoryValue(inv::CopyLiveItem(
      other,
      InventoryHandle(items::LiveInventory(), items::InventoryTable::kMisc),
      items::LiveInventory()));
  CHECK(other.State().misc.front().item.count == 7);
  CHECK(other.State().order.misc.empty());
  InventoryOk(other.RebuildOrder(items::InventoryTable::kMisc));
  CHECK(other.State().order.misc == std::vector<std::uint16_t>{0});
  CHECK(items::LiveInventory().State() == before);
  CHECK(warnings.messages.empty());
}

TEST_CASE("Ashley's live loadouts are refused without her battle actor",
          "[items-slice][items]") {
  LiveItemsState state;
  items::ReplaceLiveInventory(MakeInventory());
  const auto before = items::LiveInventory().State();
  const auto armor =
      InventoryHandle(items::LiveInventory(), items::InventoryTable::kArmor);
  ItemsWarnings warnings;
  VS::Battle::characterState = nullptr;
  inv::UnequipLiveWeapon();
  inv::UnequipLiveShield();
  inv::StoreLiveEquippedStats();
  items::EquipLiveAshleyArmor(2, armor);
  state.actor.stats = nullptr;
  VS::Battle::characterState = &state.actor;
  items::EquipLiveAshleyAccessory(armor);
  constexpr std::string_view kActor = "actor outside the battle actor table";
  CHECK(warnings.messages == std::vector<std::string>{
                                 Refused("UnequipWeapon", kActor),
                                 Refused("UnequipShield", kActor),
                                 Refused("StoreEquippedStats", kActor),
                                 Refused("EquipAshleyArmor", kActor),
                                 Refused("EquipAshleyAccessory", kActor),
                             });
  CHECK(items::LiveInventory().State() == before);
}

TEST_CASE("Unequipping Ashley's live shield clears every equipped mark",
          "[items-slice][items]") {
  LiveItemsState state;
  auto inventory = MakeInventory();
  items::ReplaceLiveInventory(inventory);
  items::ShieldLoadout shield{};
  shield.base.id = 4;
  state.stats.shield = shield;
  FakeStatusHost host(0);
  InventoryOk(items::EquipAshleyShield(shield, std::nullopt, inventory, host));
  ItemsWarnings warnings;
  inv::UnequipLiveShield();
  CHECK(state.stats.shield == shield);
  const auto& unequipped = items::LiveInventory().State();
  for (const auto& entry : unequipped.shields) CHECK_FALSE(entry.item.equipped);
  CHECK(unequipped.weapons == inventory.State().weapons);
  CHECK(warnings.messages.empty());
}

TEST_CASE("Ashley's live armour and accessory follow the equip rules",
          "[items-slice][items]") {
  LiveItemsState state;
  items::ReplaceLiveInventory(MakeInventory());
  const auto armor =
      InventoryHandle(items::LiveInventory(), items::InventoryTable::kArmor);
  const auto ring =
      InventoryHandle(items::LiveInventory(), items::InventoryTable::kArmor, 1);
  ItemsWarnings warnings;
  items::EquipLiveAshleyArmor(2, armor);
  CHECK(state.stats.limbs[2].armor.inventory_item == armor);
  CHECK(state.stats.limbs[2].armor.armor.id == 143);
  CHECK(state.stats.limbs[1].armor == items::ArmorLoadout{});
  items::EquipLiveAshleyArmor(6, armor);
  items::EquipLiveAshleyAccessory(ring);
  CHECK(state.stats.accessory.inventory_item == ring);
  CHECK(state.stats.accessory.accessory.id == 207);

  auto rebuilt = state.stats.limbs[2].armor;
  items::RebuildArmorClassAffinity(rebuilt);
  items::RebuildLiveArmorClassAffinity(&state.stats, 2);
  CHECK(state.stats.limbs[2].armor == rebuilt);
  items::RebuildLiveArmorClassAffinity(&state.stats, 6);
  items::RebuildLiveArmorClassAffinity(&state.stats, -1);
  items::RebuildLiveArmorClassAffinity(nullptr, 0);
  items::WriteLiveInventoryArmorStats(nullptr, nullptr);
  constexpr std::string_view kBodyPart = "body part outside the limb table";
  CHECK(warnings.messages ==
        std::vector<std::string>{
            Refused("EquipAshleyArmor", kBodyPart),
            Refused("RebuildArmorClassAffinity", kBodyPart),
            Refused("RebuildArmorClassAffinity", kBodyPart),
            "RebuildArmorClassAffinity refused: null record",
            "WriteInventoryArmorStats refused: null record",
        });
}

TEST_CASE("Native armor ratings rebuild beyond the sixth body part",
          "[items-slice][items][dynamic-body-plans]") {
  LiveItemsState state;
  state.stats.ResizeBodyParts(9);
  auto& armor = state.stats.limbs.back().armor;
  armor = ExpectedInventoryArmor(0x21);
  armor.class_affinity = {};
  auto expected = armor;
  items::RebuildArmorClassAffinity(expected);
  ItemsWarnings warnings;
  items::RebuildLiveArmorClassAffinity(&state.stats, 8);
  CHECK(armor == expected);
  CHECK(warnings.messages.empty());
}

TEST_CASE("The live item recovery reads the action's hit stat factor",
          "[items-slice][items]") {
  VS::Battle::ResolutionContext resolution{};
  ItemsWarnings warnings;
  VS::Content::ActionRule action;
  VS::test_support::AuthorHit(action, 0).stat_factor = 3;
  VS::test_support::AuthorHit(action, 1).stat_factor = 31;
  CHECK(items::CalculateLiveItemRecovery(&action, nullptr, nullptr, 0, 0,
                                         resolution) == 15);
  CHECK(items::CalculateLiveItemRecovery(&action, nullptr, nullptr, 1, 0,
                                         resolution) == 155);
  CHECK(items::CalculateLiveItemRecovery(&action, nullptr, nullptr, 2, 0,
                                         resolution) == 0);
  action.hits.emplace_back(VS::Content::ActionHit{.stat_factor = 37});
  CHECK(items::CalculateLiveItemRecovery(&action, nullptr, nullptr, 2, 0,
                                         resolution) == 185);
  CHECK(items::CalculateLiveItemRecovery(nullptr, nullptr, nullptr, 0, 0,
                                         resolution) == 0);
  CHECK(warnings.messages ==
        std::vector<std::string>{
            Refused("CalculateItemRecovery",
                    "hit index outside the action's two hits"),
            "CalculateItemRecovery refused: null record",
        });
}

namespace {
// Two containers on tile 1, 2: a plain loot chest on layer 0 and a keyed one
// on layer 1.
VS::Content::RoomDefinition ChestRoom() {
  VS::Content::RoomDefinition room = VS::test_support::ContainerRoom(2);
  room.gameplay.containers[0] = {
      .tile_x = 1, .tile_z = 2, .lid_rotation = 101, .opened_flag = 0x20};
  room.gameplay.containers[1] = {.tile_x = 1,
                                 .tile_z = 2,
                                 .layer = 1,
                                 .lid_rotation = 102,
                                 .lock = VS::Content::RoomContainerLock::kKey,
                                 .required_item = 0x1A3,
                                 .opened_flag = 0x21,
                                 .facing = 3};
  return room;
}

// One item, 0x150 x2, offered on every difficulty.
VS::Content::RoomLoot RoomLoot() {
  VS::Content::RoomLoot loot;
  loot.items = {VS::Content::RoomLootItem{
      .item = 0x150, .difficulty_flags = items::kLootDropped, .count = 2}};
  return loot;
}

// ChestRoom's second container as the instance builds it: closed.
void CheckKeyedChest(const VS::Items::TreasureChest& keyed) {
  CHECK(keyed.layer == 1);
  CHECK(keyed.lid_rotation_id == 102);
  CHECK(keyed.lock_level == 1);
  CHECK(keyed.required_item == 0x1A3);
  CHECK(keyed.opened_flag == 0x21);
  CHECK(keyed.facing == 3);
  CHECK(keyed.is_open == 0);
}
}  // namespace

TEST_CASE("The live room chests are the room instance's container records",
          "[items-slice][items]") {
  LiveItemsState state;
  const VS::test_support::ScopedRoomInstance room{ChestRoom()};
  ItemsWarnings warnings;

  const std::span<VS::Items::TreasureChest> chests =
      items::LiveRoomTreasureChests();
  REQUIRE(chests.size() == 2);
  CHECK(chests.data() == room.Chests().data());
  CheckKeyedChest(chests[1]);
  CHECK(items::FindLiveTreasureChestAtTile(1, 2, 1) == &chests[1]);
  CHECK(items::FindLiveTreasureChestAtTile(5, 6, 1) == nullptr);
  CHECK(warnings.messages.empty());
}

TEST_CASE("The live room's first chest takes the room's loot",
          "[items-slice][items]") {
  LiveItemsState state;
  VS::Content::RoomDefinition records = ChestRoom();
  records.gameplay.loot = RoomLoot();
  const VS::test_support::ScopedRoomInstance room{std::move(records)};
  ItemsWarnings warnings;

  const items::BattleLoot& loot = room.Chests()[0].loot;
  CHECK(
      loot.misc[0] ==
      items::LootedItem{.difficulty_flags = items::kLootDropped,
                        .item = {VS::test_support::ItemDefinition(0x150), 2}});
  CHECK(loot ==
        InventoryValue(items::ChestLoot(RoomLoot(), InventoryCatalog())));
  CHECK(room.Chests()[1].loot == items::BattleLoot{});
  CHECK(warnings.messages.empty());
}

TEST_CASE("A live room without chests ignores chest loot",
          "[items-slice][items]") {
  LiveItemsState state;
  ItemsWarnings warnings;
  {
    // Original rooms such as MAP416 carry loot but no container.
    VS::Content::RoomDefinition records;
    records.gameplay.loot = RoomLoot();
    const VS::test_support::ScopedRoomInstance room{std::move(records)};
    CHECK(items::LiveRoomTreasureChests().empty());
  }
  // No room is current.
  CHECK(items::LiveRoomTreasureChests().empty());
  CHECK(items::FindLiveTreasureChestAtTile(1, 2, 0) == nullptr);

  items::QueueLiveEnemyLoot(nullptr);
  CHECK(warnings.messages == std::vector<std::string>{
                                 "QueueEnemyLoot refused: null record",
                             });
}

namespace {
namespace content = VS::Content;

// Loot in every slot kind, with a gap in each list: signed statistics, the
// blade's packed type and shape bits and a weapon name.
content::RoomLoot FullRoomLoot() {
  content::RoomLootBlade blade;
  blade.item = 1;
  blade.category = 1;
  blade.max_dp = 300;
  blade.dp = 250;
  blade.strength = -4;
  blade.damage_type = 2;
  blade.cost_type = 4;
  blade.recovery_delay = 0x123;
  blade.range = 3;
  blade.attack_shape = 3;
  blade.attack_angle = 17;
  blade.classes.at(1) = -7;
  blade.material = 4;
  content::RoomLootGrip grip;
  grip.item = 96;
  grip.category = 1;
  grip.gem_slots = 2;
  grip.types.at(2) = -3;
  content::RoomLootGem gem;
  gem.item = 261;
  gem.agility = -2;
  gem.affinities.at(6) = 5;
  content::RoomLootArmor armor;
  armor.item = 128;
  armor.category = 1;
  armor.gem_slots = 1;
  armor.max_dp = 50;
  armor.types.at(0) = -1;
  content::RoomLoot loot;
  loot.weapon = content::RoomLootWeapon{.difficulty_flags = 3,
                                        .blade = blade,
                                        .grip = grip,
                                        .gems = {std::nullopt, gem},
                                        .name = {0x0B, 0x24, 0x37, 0xE7}};
  loot.blade = content::RoomLootPart<content::RoomLootBlade>{
      .difficulty_flags = 1, .record = blade};
  loot.grip = content::RoomLootPart<content::RoomLootGrip>{
      .difficulty_flags = 2, .record = grip};
  loot.shield = content::RoomLootShield{
      .difficulty_flags = 1, .shield = armor, .gems = {gem}};
  armor.item = 143;
  armor.category = 2;
  loot.armor = {std::nullopt, content::RoomLootPart<content::RoomLootArmor>{
                                  .difficulty_flags = 3, .record = armor}};
  armor.item = 207;
  armor.category = 7;
  loot.accessory = content::RoomLootPart<content::RoomLootArmor>{
      .difficulty_flags = 2, .record = armor};
  loot.gem = content::RoomLootPart<content::RoomLootGem>{.difficulty_flags = 3,
                                                         .record = gem};
  loot.items = {
      std::nullopt,
      content::RoomLootItem{.item = 0x150, .difficulty_flags = 3, .count = 2}};
  return loot;
}

// The weapon slot keeps signed statistics, the blade's packed bits, gem gaps
// and the name.
void CheckChestWeapon(const items::LootedWeapon& weapon) {
  CHECK(weapon.blade.attributes.strength == -4);
  CHECK(weapon.blade.damage_type == 2);
  CHECK(weapon.blade.cost_type == 4);
  CHECK(weapon.blade.range.AttackShapeAngle() == 17);
  CHECK_FALSE(weapon.gems[0]);
  CHECK(std::string_view(weapon.name.data()) == "\x0B\x24\x37\xE7");
}

// Empty list entries stay zero records in their slots.
void CheckChestGaps(const items::BattleLoot& loot) {
  CHECK(loot.armor[0] == items::LootedArmor{});
  CHECK(loot.armor[1].header.difficulty_flags == 3);
  CHECK(loot.misc[0] == items::LootedItem{});
  CHECK(
      loot.misc[1] ==
      items::LootedItem{.difficulty_flags = 3,
                        .item = {VS::test_support::ItemDefinition(0x150), 2}});
}
}  // namespace

TEST_CASE("A room's native loot survives the room import boundary",
          "[items-slice][items]") {
  content::RoomGameplay records;
  records.loot = FullRoomLoot();
  content::MpdFile file;
  REQUIRE(content::EncodeRoomGameplay(records, nullptr, file).has_value());
  REQUIRE(file.loot.size() == items::layout::kBattleLootBytes);
  const auto decoded = InventoryValue(content::DecodeRoomGameplay(file));
  if (!decoded.records.loot) FAIL("canonical room loot missing");
  const auto loot =
      InventoryValue(items::ChestLoot(*records.loot, InventoryCatalog()));
  CHECK(loot == InventoryValue(items::ChestLoot(*decoded.records.loot,
                                                InventoryCatalog())));
  CheckChestWeapon(loot.weapon);
  CheckChestGaps(loot);
}

TEST_CASE("Items native bindings retire the module entries they replace",
          "[items-slice][items][redirect-binding]") {
  const auto symbols = VS::Content::ModuleSymbols();
  const auto resolve = [&](unsigned address) {
    return VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                             address);
  };
  // The equipment, inventory and loot rules are typed C++ now; no BATTLE.PRG
  // image or table stores these addresses.
  constexpr std::array<unsigned, 54> kRetired{
      0x8006A334u, 0x8006A65Cu, 0x8006A8ECu, 0x8006A9F0u, 0x8006AB44u,
      0x8006AC74u, 0x8006ACFCu, 0x8006AE0Cu, 0x8006AEACu, 0x8006B02Cu,
      0x8006B110u, 0x8006B194u, 0x8006B214u, 0x8006B270u, 0x8006B2D4u,
      0x8006B338u, 0x8006B460u, 0x8006B4B8u, 0x8006B524u, 0x8006B57Cu,
      0x8006B6ACu, 0x8006B728u, 0x8006B7BCu, 0x8006B8C0u, 0x8006B9E0u,
      0x8006BAA8u, 0x8006BADCu, 0x8006BB0Cu, 0x8006BBECu, 0x8006BCB0u,
      0x8006BD14u, 0x8006BDA0u, 0x8006BDF0u, 0x8006BE64u, 0x8006FB48u,
      0x8007BA98u, 0x8007E200u, 0x8007E2ACu, 0x8007E380u, 0x8007E454u,
      0x8007FF8Cu, 0x800802C4u, 0x800803A4u, 0x80080534u, 0x800807E8u,
      0x80080A9Cu, 0x80080C9Cu, 0x80080F78u, 0x8008A6FCu, 0x8008D508u,
      0x8008D710u, 0x8008E370u, 0x8008E6A8u, 0x800CCB9Cu};
  for (const auto address : kRetired) {
    INFO("address " << address);
    CHECK(resolve(address) == nullptr);
  }
  // VS::Battle::statCalculators[15] still stores the item recovery entry.
  CHECK(resolve(0x80083430u) ==
        reinterpret_cast<void*>(&items::CalculateLiveItemRecovery));
  CHECK(resolve(0x800F1900u) == static_cast<void*>(&VS::Items::lootListHead));
  CHECK(resolve(0x800F5210u) == nullptr);
  CHECK(resolve(0x800E8214u) == nullptr);
}
