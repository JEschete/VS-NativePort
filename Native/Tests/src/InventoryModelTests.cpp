#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <expected>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/DataStore.hpp"
#include "Content/WepModelFiles.hpp"
#include "Items/GearShortcuts.hpp"
#include "Items/InventoryModel.hpp"
#include "TestSupport/ItemCatalogRoot.hpp"
#include "Title/NewGame.hpp"

namespace {
namespace items = VS::Items;
using items::InventoryModel;
using items::InventoryTable;

template <typename Value>
Value RequireValue(std::expected<Value, std::string> result) {
  if (!result) FAIL(result.error());
  return std::move(*result);
}

void RequireOk(const std::expected<void, std::string>& result) {
  if (!result) FAIL(result.error());
}

void RequireRefusal(const std::expected<void, std::string>& result,
                    const std::string& reason) {
  REQUIRE_FALSE(result.has_value());
  if (result) return;
  INFO(result.error());
  CHECK(result.error().find(reason) != std::string::npos);
}

template <typename Value>
void RequireRefusal(const std::expected<Value, std::string>& result,
                    const std::string& reason) {
  REQUIRE_FALSE(result.has_value());
  if (result) return;
  INFO(result.error());
  CHECK(result.error().find(reason) != std::string::npos);
}

const InventoryModel::Catalog& Catalog() {
  static const auto catalog = VS::test_support::AllItemCatalog();
  return catalog;
}

InventoryModel Carried() {
  return RequireValue(InventoryModel::Create(Catalog(), items::kCarriedPolicy));
}

items::BladeItem Blade(int legacy = 1) {
  return {.definition = "blade.item-" + std::to_string(legacy),
          .model = 2,
          .category = 1,
          .durability = {.dp = 40, .max_dp = 50, .pp = 0, .max_pp = 100},
          .attributes = {.strength = 3, .intelligence = 0, .agility = -1},
          .cost = 4,
          .damage_type = 2,
          .cost_type = 5,
          .source_flags = 1,
          .material = "material.bronze"};
}

items::GripItem Grip(int legacy = 96, std::uint8_t sockets = 2) {
  return {.definition = "grip.item-" + std::to_string(legacy),
          .category = 1,
          .gem_capacity = sockets};
}

items::GemItem Gem(int legacy = 261) {
  return {.definition = "gem.item-" + std::to_string(legacy), .effects = 1};
}

items::ArmorItem Armor(std::string definition = "helm.item-143") {
  return {.definition = std::move(definition),
          .model = 1,
          .category = 2,
          .durability = {.dp = 10, .max_dp = 20},
          .gem_capacity = 1,
          .material = "material.iron"};
}

items::MiscItem Misc(int count = 3) {
  return {.definition = "consumable.item-323",
          .count = static_cast<std::uint8_t>(count)};
}

items::WeaponDelivery Weapon(
    std::vector<std::optional<items::GemItem>> gems = {}) {
  return {.blade = Blade(), .grip = Grip(), .gems = std::move(gems)};
}

void CheckCopiedWeapon(const items::WeaponItem& weapon,
                       const items::ItemName& name) {
  CHECK(weapon.blade == 1);
  CHECK(weapon.grip == 1);
  CHECK_FALSE(weapon.gems[0]);
  CHECK(weapon.gems[1] == 1);
  CHECK(weapon.name == name);
  CHECK_FALSE(weapon.equipped);
}

void CheckExportedBlade(const items::InventoryRecords& records) {
  const auto& blade = records.items.blades[0];
  CHECK(blade.id == 1);
  CHECK(blade.sub_id == 1);
  CHECK(blade.assembled_weapon_index == 1);
  CHECK(blade.DamageType() == 2);
  CHECK(blade.CostType() == 5);
  CHECK(blade.ReservedBits() == 1);
  CHECK(blade.material == 3);
}

void CheckExportedParts(const items::InventoryRecords& records) {
  CHECK(records.items.grips[0].sub_id == 1);
  CHECK(records.items.gems[0].id == 262);
  CHECK(records.items.gems[0].sub_id == 2);
  CHECK(records.items.shields[0].base.id == 128);
  CHECK(records.items.shields[0].base.sub_id == 2);
  CHECK(records.items.misc[0].id == 323);
}

void CheckExportedRelations(const items::InventoryRecords& records) {
  CHECK(records.items.weapons[0].gems[0] == 1);
  CHECK(records.items.weapons[0].is_equipped == 1);
  CHECK(records.items.gems[0].set_item_index == 1);
  CHECK(records.items.gems[1].set_item_index == (0x80 | 1));
  CHECK(records.items.shields[0].gems[0] == 2);
  CHECK(records.order.misc[0] == 1);
  CHECK(records.order.misc[1] == 0);
  // Empty carried slots keep their number, as the game's slot reset does.
  CHECK(records.items.misc[5].index == 6);
  CHECK(records.items.misc[5].id == 0);
}

// Empty template slots hold dead name bytes; the model exports them cleared.
void CheckTemplateWeapons(const items::InventoryRecords& records,
                          const items::InventoryContents& contents) {
  for (std::size_t i = 0; i < contents.weapons.size(); ++i) {
    INFO("weapon slot " << i);
    const auto& expected = contents.weapons[i];
    const auto& exported = records.items.weapons[i];
    CHECK((expected.blade == 0 ? exported.blade == 0 : exported == expected));
  }
}
}  // namespace

TEST_CASE("Numbered gear pins cycle independently and skip a reused slot",
          "[inventory-model][gear]") {
  auto model = Carried();
  const auto first = RequireValue(model.Deliver(Weapon()));
  const auto second = RequireValue(model.Deliver(Weapon()));
  const auto shield = RequireValue(
      model.Deliver(items::ShieldDelivery{.base = Armor("shield.item-127")}));
  items::GearBook book;
  RequireOk(book.TogglePin(model, first));
  RequireOk(book.TogglePin(model, second));
  RequireOk(book.TogglePin(model, shield));
  CHECK(book.Number(model, first) == 1);
  CHECK(book.Number(model, shield) == 1);
  CHECK(book.Cycle(model, InventoryTable::kWeapon, first, true) == second);
  RequireOk(model.Remove(first));
  const auto replaced = RequireValue(model.Deliver(Weapon()));
  CHECK(book.Number(model, replaced) == 0);
  CHECK(book.Cycle(model, InventoryTable::kWeapon, second, false) == second);
  RequireOk(book.TogglePin(model, replaced));
  CHECK(book.Number(model, replaced) == 1);
  CHECK(book.Number(model, second) == 2);
  RequireOk(model.Disassemble(second));
  CHECK(book.Cycle(model, InventoryTable::kWeapon, {}, true) == replaced);
}

TEST_CASE("A full pin list refuses extra weapons until a number is released",
          "[inventory-model][gear]") {
  auto model = Carried();
  items::GearBook book;
  const auto first = RequireValue(model.Deliver(Weapon()));
  RequireOk(book.TogglePin(model, first));
  for (std::size_t i = 1; i < items::kGearSlots; ++i) {
    RequireOk(book.TogglePin(model, RequireValue(model.Deliver(Weapon()))));
  }
  const auto extra = RequireValue(model.Deliver(Weapon()));
  CHECK_FALSE(book.TogglePin(model, extra));
  CHECK(book.Number(model, first) == 1);
  RequireOk(book.TogglePin(model, first));
  RequireOk(book.TogglePin(model, extra));
  CHECK(book.Number(model, extra) == 1);
  CHECK(book.Number(model, first) == 0);
}

TEST_CASE("Missing armor is distinct from a saved empty slot",
          "[inventory-model][gear]") {
  auto model = Carried();
  items::GearBook book;
  const auto cap = RequireValue(model.Add(Armor()));
  RequireOk(model.Wear(cap, 3));
  RequireOk(book.Remember(model, 0));
  RequireOk(model.Wear(cap, 0));
  RequireOk(model.Remove(cap));
  const auto set = book.Recall(model, 0);
  if (!set) FAIL("missing armor set");
  CHECK(set->missing.at(2));
  CHECK_FALSE(set->missing.at(1));
  CHECK_FALSE(set->items.at(2));
  CHECK_FALSE(book.Recall(model, 1));
}

TEST_CASE("Inventory model delivers a weapon with its parts and gems",
          "[inventory-model]") {
  auto model = Carried();
  const auto weapon = RequireValue(model.Deliver(Weapon({Gem()})));
  const auto* assembled = model.Weapon(weapon);
  REQUIRE(assembled != nullptr);
  if (assembled == nullptr) return;
  CHECK(model.State().blades.size() == 1);
  CHECK(model.State().grips.size() == 1);
  CHECK(assembled->gems[0] == std::optional<std::uint16_t>(0));
  CHECK_FALSE(assembled->gems[1].has_value());
}

TEST_CASE("Inventory model delivers a shield with its gems",
          "[inventory-model]") {
  auto model = Carried();
  RequireValue(model.Deliver(Weapon({Gem()})));
  const auto shield = RequireValue(model.Deliver(items::ShieldDelivery{
      .base = Armor("shield.item-127"), .gems = {Gem()}}));
  const auto* held = model.Shield(shield);
  REQUIRE(held != nullptr);
  if (held == nullptr) return;
  CHECK(held->gems[0] == std::optional<std::uint16_t>(1));
  CHECK(model.State().gems.size() == 2);
}

TEST_CASE("Inventory model refuses a whole delivery the grip cannot hold",
          "[inventory-model]") {
  auto model = Carried();
  RequireValue(model.Deliver(Weapon({Gem()})));
  RequireValue(model.Deliver(items::ShieldDelivery{
      .base = Armor("shield.item-127"), .gems = {Gem()}}));
  // More gems than the grip holds: nothing of the delivery is added.
  const auto before = model.State();
  RequireRefusal(model.Deliver(Weapon({Gem(), Gem(), Gem()})),
                 "gems[2]=5: dangling, duplicate or excess reference");
  CHECK(model.State() == before);
}

TEST_CASE("Inventory model refuses a full table without changing anything",
          "[inventory-model]") {
  auto model = Carried();
  for (int i = 0; i < 64; ++i) {
    REQUIRE(model.Add(Misc()).has_value());
  }
  const auto before = model.State();
  RequireRefusal(model.Add(Misc()), "inventory.misc: all 64 slots are full");
  CHECK(model.State() == before);

  for (int i = 0; i < 48; ++i) {
    REQUIRE(model.Add(Gem()).has_value());
  }
  const auto full = model.State();
  RequireRefusal(model.Deliver(Weapon({Gem()})),
                 "inventory.gems: all 48 slots are full");
  CHECK(model.State() == full);
}

TEST_CASE(
    "Inventory model removes weapons with their parts and keeps "
    "attached parts",
    "[inventory-model]") {
  auto model = Carried();
  const auto weapon = RequireValue(model.Deliver(Weapon({Gem()})));
  const auto misc = RequireValue(model.Add(Misc()));
  const auto blade = model.HandleAt(InventoryTable::kBlade, 0);
  const auto gem = model.HandleAt(InventoryTable::kGem, 0);
  REQUIRE(blade.has_value());
  REQUIRE(gem.has_value());
  if (!blade || !gem) return;
  RequireRefusal(model.Remove(*blade), "attached to weapons/slot 1");
  RequireRefusal(model.Remove(*gem), "attached to weapons/slot 1");
  RequireOk(model.SetOrder(InventoryTable::kWeapon, std::array{weapon}));

  RequireOk(model.Remove(weapon));
  CHECK(model.State().weapons.empty());
  CHECK(model.State().blades.empty());
  CHECK(model.State().grips.empty());
  CHECK(model.State().gems.empty());
  CHECK(model.State().order.weapons.empty());
  CHECK(model.Misc(misc) != nullptr);
}

TEST_CASE("Inventory model handles stay stale after their slot is reused",
          "[inventory-model]") {
  auto model = Carried();
  const auto weapon = RequireValue(model.Deliver(Weapon({Gem()})));
  RequireOk(model.Remove(weapon));
  RequireRefusal(model.Check(weapon), "stale item handle");
  CHECK(model.Weapon(weapon) == nullptr);
  RequireRefusal(model.Remove(weapon), "inventory.weapons/slot 1");
  const auto reused = RequireValue(model.Deliver(Weapon()));
  CHECK(reused.slot == weapon.slot);
  CHECK(reused.generation != weapon.generation);
  RequireRefusal(model.Check(weapon), "stale item handle");
  CHECK(model.Weapon(reused) != nullptr);
}

TEST_CASE("Inventory model handles belong to the model that issued them",
          "[inventory-model]") {
  auto model = Carried();
  const auto misc = RequireValue(model.Add(Misc()));
  auto copy = model;
  RequireRefusal(copy.Check(misc), "belongs to another inventory");
  CHECK(copy.Misc(misc) == nullptr);
  const auto own = copy.HandleAt(InventoryTable::kMisc, 0);
  REQUIRE(own.has_value());
  if (own) CHECK(copy.Misc(*own) != nullptr);
  CHECK_FALSE(model.HandleAt(InventoryTable::kMisc, 1).has_value());

  // A moved model keeps its identity.
  auto moved = std::move(model);
  CHECK(moved.Misc(misc) != nullptr);
}

TEST_CASE("Inventory model refuses invalid list tables without changing order",
          "[inventory-model][inventory-table-validation]") {
  auto model = Carried();
  const auto misc = RequireValue(model.Add(Misc()));
  RequireOk(model.SetOrder(InventoryTable::kMisc, std::array{misc}));
  const auto before = model.State();
  const auto result = model.SetOrder(
      static_cast<InventoryTable>(items::kInventoryTableCount), {});
  CHECK_FALSE(result.has_value());
  CHECK(model.State() == before);
  if (!result) CHECK(result.error().contains("invalid inventory table"));
}

TEST_CASE("Inventory model rejects handles with invalid tables before indexing",
          "[inventory-model][inventory-table-validation]") {
  auto model = Carried();
  const auto misc = RequireValue(model.Add(Misc()));
  auto invalid = misc;
  invalid.table = static_cast<InventoryTable>(items::kInventoryTableCount);
  RequireRefusal(model.Check(invalid), "invalid inventory table");
  RequireRefusal(model.Remove(invalid), "invalid inventory table");
  CHECK(model.Misc(misc) != nullptr);
}

TEST_CASE("Inventory consumption keeps wide-slot handles until exhaustion",
          "[inventory-model][inventory-native-operations]") {
  auto policy = items::kCarriedPolicy;
  policy.capacities[static_cast<std::size_t>(InventoryTable::kMisc)] = 300;
  items::InventoryState state;
  state.misc.push_back({260, Misc(2)});
  state.order.misc = {260};
  auto model = RequireValue(
      InventoryModel::FromState(Catalog(), policy, std::move(state)));
  const auto handle = model.HandleAt(InventoryTable::kMisc, 260);
  if (!handle) FAIL("missing wide-slot stack");
  RequireOk(model.Consume(*handle));
  const auto* remaining = model.Misc(*handle);
  if (remaining == nullptr) FAIL("consuming one invalidated a live stack");
  CHECK(remaining->count == 1);
  RequireOk(model.Consume(*handle));
  CHECK(model.State().misc.empty());
  CHECK(model.State().order.misc.empty());
  RequireRefusal(model.Consume(*handle), "stale item handle");
}

TEST_CASE("Inventory consumption refuses other item kinds and foreign handles",
          "[inventory-model][inventory-native-operations]") {
  auto model = Carried();
  const auto blade = RequireValue(model.Add(Blade()));
  auto other = Carried();
  const auto foreign = RequireValue(other.Add(Misc()));
  const auto before = model.State();
  RequireRefusal(model.Consume(blade), "only a misc stack");
  RequireRefusal(model.Consume(foreign), "another inventory");
  CHECK(model.State() == before);
}

TEST_CASE("Inventory order repair retains survivors and appends reused slots",
          "[inventory-model][inventory-native-operations]") {
  auto model = Carried();
  const auto first = RequireValue(model.Add(Gem()));
  const auto second = RequireValue(model.Add(Gem(262)));
  const auto third = RequireValue(model.Add(Gem(263)));
  RequireOk(model.SetOrder(InventoryTable::kGem, std::array{third}));
  RequireOk(model.RebuildOrder(InventoryTable::kGem));
  CHECK(model.State().order.gems ==
        std::vector<std::uint16_t>{third.slot, first.slot, second.slot});
  RequireOk(model.Remove(first));
  const auto replacement = RequireValue(model.Add(Gem(264)));
  RequireOk(model.RebuildOrder(InventoryTable::kGem));
  CHECK(model.State().order.gems ==
        std::vector<std::uint16_t>{third.slot, second.slot, replacement.slot});
  RequireRefusal(model.Check(first), "stale item handle");
}

TEST_CASE("Inventory order repair refuses invalid tables and storage orders",
          "[inventory-model][inventory-native-operations]") {
  auto model = Carried();
  const auto misc = RequireValue(model.Add(Misc()));
  RequireOk(model.SetOrder(InventoryTable::kMisc, std::array{misc}));
  const auto before = model.State();
  RequireRefusal(model.RebuildOrder(
                     static_cast<InventoryTable>(items::kInventoryTableCount)),
                 "invalid inventory table");
  CHECK(model.State() == before);
  auto storage =
      RequireValue(InventoryModel::Create(Catalog(), items::kStoragePolicy));
  RequireRefusal(storage.RebuildOrder(InventoryTable::kMisc),
                 "only the carried inventory");
}

TEST_CASE("Native assembly joins held parts without duplicating them",
          "[inventory-model][inventory-native-assembly]") {
  auto model = Carried();
  const auto blade = RequireValue(model.Add(Blade()));
  const auto grip = RequireValue(model.Add(Grip()));
  const auto gem = RequireValue(model.Add(Gem()));
  const auto weapon = RequireValue(model.Assemble({blade, grip, {gem}}));
  const auto* assembled = model.Weapon(weapon);
  if (assembled == nullptr) FAIL("assembled weapon is missing");
  CHECK(assembled->blade == blade.slot);
  CHECK(assembled->grip == grip.slot);
  CHECK(assembled->gems[0] == gem.slot);
  CHECK(model.State().blades.size() == 1);
  CHECK(model.State().grips.size() == 1);
  CHECK(model.State().gems.size() == 1);
}

TEST_CASE("Native assembly preserves part references above a byte",
          "[inventory-model][inventory-native-assembly]") {
  auto policy = items::kCarriedPolicy;
  for (const auto table :
       {InventoryTable::kBlade, InventoryTable::kGrip, InventoryTable::kGem}) {
    policy.capacities[static_cast<std::size_t>(table)] = 300;
  }
  items::InventoryState state;
  state.blades.push_back({260, Blade()});
  state.grips.push_back({270, Grip(96, 1)});
  state.gems.push_back({280, Gem()});
  auto model = RequireValue(
      InventoryModel::FromState(Catalog(), policy, std::move(state)));
  const auto blade = model.HandleAt(InventoryTable::kBlade, 260);
  const auto grip = model.HandleAt(InventoryTable::kGrip, 270);
  const auto gem = model.HandleAt(InventoryTable::kGem, 280);
  if (!blade || !grip || !gem) FAIL("missing wide-slot parts");
  const auto weapon = RequireValue(model.Assemble({*blade, *grip, {*gem}}));
  const auto* assembled = model.Weapon(weapon);
  if (assembled == nullptr) FAIL("assembled weapon is missing");
  CHECK(assembled->blade == 260);
  CHECK(assembled->grip == 270);
  CHECK(assembled->gems[0] == 280);
}

TEST_CASE("Native reassembly keeps its slot and releases unused parts",
          "[inventory-model][inventory-native-assembly]") {
  auto model = Carried();
  const auto old_blade = RequireValue(model.Add(Blade()));
  const auto grip = RequireValue(model.Add(Grip()));
  const auto gem = RequireValue(model.Add(Gem()));
  const auto weapon = RequireValue(model.Assemble({old_blade, grip, {gem}}));
  RequireOk(model.SetEquipped(weapon, true));
  const auto blade = RequireValue(model.Add(Blade(2)));
  const auto rebuilt = RequireValue(model.Assemble({blade, grip}, weapon));
  CHECK(rebuilt == weapon);
  const auto* assembled = model.Weapon(rebuilt);
  if (assembled == nullptr) FAIL("rebuilt weapon is missing");
  CHECK(assembled->blade == blade.slot);
  CHECK_FALSE(assembled->equipped);
  CHECK_FALSE(assembled->gems[0]);
  RequireOk(model.Remove(old_blade));
  RequireOk(model.Remove(gem));
  CHECK(model.Blade(blade) != nullptr);
}

TEST_CASE("Native assembly refuses shared parts without changing either weapon",
          "[inventory-model][inventory-native-assembly]") {
  auto model = Carried();
  const auto blade = RequireValue(model.Add(Blade()));
  const auto grip = RequireValue(model.Add(Grip()));
  const auto spare_grip = RequireValue(model.Add(Grip(97)));
  RequireValue(model.Assemble({blade, grip}));
  const auto before = model.State();
  RequireRefusal(model.Assemble({blade, spare_grip}), "shared part");
  CHECK(model.State() == before);
}

TEST_CASE("Native assembly refuses foreign and wrong-kind handles atomically",
          "[inventory-model][inventory-native-assembly]") {
  auto model = Carried();
  const auto blade = RequireValue(model.Add(Blade()));
  const auto grip = RequireValue(model.Add(Grip()));
  auto other = Carried();
  const auto foreign = RequireValue(other.Add(Blade()));
  const auto before = model.State();
  RequireRefusal(model.Assemble({foreign, grip}), "another inventory");
  RequireRefusal(model.Assemble({grip, blade}), "expected the blades table");
  CHECK(model.State() == before);
}

TEST_CASE("Native disassembly keeps parts and invalidates only the assembly",
          "[inventory-model][inventory-native-assembly]") {
  auto model = Carried();
  const auto blade = RequireValue(model.Add(Blade()));
  const auto grip = RequireValue(model.Add(Grip()));
  const auto gem = RequireValue(model.Add(Gem()));
  const items::WeaponAssembly parts{blade, grip, {gem}};
  const auto weapon = RequireValue(model.Assemble(parts));
  RequireOk(model.SetOrder(InventoryTable::kWeapon, std::array{weapon}));
  RequireOk(model.Disassemble(weapon));
  CHECK(model.State().order.weapons.empty());
  RequireRefusal(model.Check(weapon), "stale item handle");
  const auto rebuilt = RequireValue(model.Assemble(parts));
  CHECK(rebuilt.slot == weapon.slot);
  CHECK(rebuilt.generation != weapon.generation);
  CHECK(model.Blade(blade) != nullptr);
  CHECK(model.Grip(grip) != nullptr);
  CHECK(model.Gem(gem) != nullptr);
}

TEST_CASE("Native shield sockets keep holes and detach without removing gems",
          "[inventory-model][inventory-native-assembly]") {
  auto model = Carried();
  auto base = Armor("shield.item-127");
  base.gem_capacity = 2;
  const auto shield = RequireValue(
      model.Deliver(items::ShieldDelivery{.base = base, .gems = {}}));
  const auto gem = RequireValue(model.Add(Gem()));
  RequireOk(model.SetGems(shield, {std::nullopt, gem}));
  const auto* socketed = model.Shield(shield);
  if (socketed == nullptr) FAIL("shield disappeared");
  CHECK_FALSE(socketed->gems[0]);
  CHECK(socketed->gems[1] == gem.slot);
  const auto before = model.State();
  RequireRefusal(model.SetGems(shield, {gem, gem}), "duplicate");
  CHECK(model.State() == before);
  RequireOk(model.SetGems(shield, {}));
  RequireOk(model.Remove(gem));
  CHECK(model.Shield(shield) != nullptr);
}

TEST_CASE("Native weapon sockets reject excess and differently owned gems",
          "[inventory-model][inventory-native-assembly]") {
  auto model = Carried();
  const auto blade = RequireValue(model.Add(Blade()));
  const auto grip = RequireValue(model.Add(Grip(96, 1)));
  const auto first = RequireValue(model.Add(Gem()));
  const auto second = RequireValue(model.Add(Gem(262)));
  const auto weapon = RequireValue(model.Assemble({blade, grip}));
  const auto shield = RequireValue(model.Deliver(
      items::ShieldDelivery{.base = Armor("shield.item-127"), .gems = {}}));
  RequireOk(model.SetGems(shield, {first}));
  const auto before = model.State();
  RequireRefusal(model.SetGems(weapon, {first}), "duplicate");
  RequireRefusal(model.SetGems(weapon, {std::nullopt, second}), "excess");
  RequireRefusal(model.SetGems(weapon, {blade}), "expected the gems table");
  RequireRefusal(
      model.SetGems(weapon, {std::nullopt, std::nullopt, std::nullopt, second}),
      "4 sockets exceed 3");
  CHECK(model.State() == before);
}

TEST_CASE("Native inventory copies own independent parts and sparse sockets",
          "[inventory-model][inventory-native-transfer]") {
  auto source = Carried();
  const auto blade = RequireValue(source.Add(Blade()));
  const auto grip = RequireValue(source.Add(Grip()));
  const auto gem = RequireValue(source.Add(Gem()));
  items::ItemName name{};
  name[0] = 'A';
  const auto weapon =
      RequireValue(source.Assemble({blade, grip, {std::nullopt, gem}, name}));
  RequireOk(source.SetEquipped(weapon, true));
  const auto before = source.State();
  auto target = Carried();
  const auto held = RequireValue(target.Add(Blade(2)));
  RequireValue(target.Add(Grip(97)));
  RequireValue(target.Add(Gem(262)));
  const auto copied = RequireValue(target.CopyFrom(source, weapon));
  const auto* received = target.Weapon(copied);
  if (received == nullptr) FAIL("copied weapon is missing");
  CheckCopiedWeapon(*received, name);
  CHECK(source.State() == before);
  CHECK(target.Blade(held) != nullptr);
}

TEST_CASE("Native shield copies retain saved base metadata but not equipment",
          "[inventory-model][inventory-native-transfer]") {
  items::InventoryState state;
  state.shields.push_back({0,
                           {.base = Armor("shield.item-127"),
                            .equipped = true,
                            .legacy_index = 41}});
  auto source = RequireValue(InventoryModel::FromState(
      Catalog(), items::kCarriedPolicy, std::move(state)));
  const auto shield = source.HandleAt(InventoryTable::kShield, 0);
  if (!shield) FAIL("missing source shield");
  auto target =
      RequireValue(InventoryModel::Create(Catalog(), items::kStoragePolicy));
  const auto copied = RequireValue(target.CopyFrom(source, *shield));
  const auto* received = target.Shield(copied);
  if (received == nullptr) FAIL("copied shield is missing");
  CHECK(received->legacy_index == 41);
  CHECK(received->base == source.State().shields.front().item.base);
  CHECK_FALSE(received->equipped);
}

TEST_CASE("Native weapon copy capacity failure leaves no copied parts",
          "[inventory-model][inventory-native-transfer]") {
  auto source = Carried();
  const auto weapon = RequireValue(source.Deliver(Weapon({Gem()})));
  auto policy = items::kCarriedPolicy;
  policy.capacities[static_cast<std::size_t>(InventoryTable::kWeapon)] = 0;
  auto target = RequireValue(InventoryModel::Create(Catalog(), policy));
  const auto before = target.State();
  const auto original = source.State();
  RequireRefusal(target.CopyFrom(source, weapon), "all 0 slots are full");
  CHECK(target.State() == before);
  CHECK(source.State() == original);
}

TEST_CASE("Native misc copies merge in carried display order",
          "[inventory-model][inventory-native-transfer]") {
  auto source = Carried();
  const auto incoming = RequireValue(source.Add(Misc(7)));
  auto target = Carried();
  const auto first = RequireValue(target.Add(Misc(95)));
  const auto second = RequireValue(target.Add(Misc(95)));
  RequireOk(target.SetOrder(InventoryTable::kMisc, std::array{second, first}));
  const auto received = RequireValue(target.CopyFrom(source, incoming));
  CHECK(received == second);
  const auto* first_stack = target.Misc(first);
  const auto* second_stack = target.Misc(second);
  if (first_stack == nullptr || second_stack == nullptr) {
    FAIL("merge lost a receiving stack");
  }
  CHECK(first_stack->count == 97);
  CHECK(second_stack->count == 100);
  CHECK(target.State().misc.size() == 2);
  CHECK(source.State().misc.front().item.count == 7);
}

TEST_CASE(
    "Native misc copy refuses a partial merge when the remainder cannot fit",
    "[inventory-model][inventory-native-transfer]") {
  auto source = Carried();
  const auto incoming = RequireValue(source.Add(Misc(7)));
  auto policy = items::kCarriedPolicy;
  policy.capacities[static_cast<std::size_t>(InventoryTable::kMisc)] = 1;
  auto target = RequireValue(InventoryModel::Create(Catalog(), policy));
  RequireValue(target.Add(Misc(95)));
  const auto before = target.State();
  RequireRefusal(target.CopyFrom(source, incoming), "all 1 slots are full");
  CHECK(target.State() == before);
  CHECK(source.State().misc.front().item.count == 7);
}

TEST_CASE(
    "Native storage misc copies merge in slot order and allocate remainders",
    "[inventory-model][inventory-native-transfer]") {
  auto source = Carried();
  const auto incoming = RequireValue(source.Add(Misc(12)));
  auto target =
      RequireValue(InventoryModel::Create(Catalog(), items::kStoragePolicy));
  RequireValue(target.Add(Misc(95)));
  RequireValue(target.Add(Misc(95)));
  const auto received = RequireValue(target.CopyFrom(source, incoming));
  const auto* remainder = target.Misc(received);
  if (remainder == nullptr) FAIL("missing remainder stack");
  CHECK(received.slot == 2);
  CHECK(remainder->count == 2);
  CHECK(target.State().misc[0].item.count == 100);
  CHECK(target.State().misc[1].item.count == 100);
  CHECK(target.State().order.misc.empty());
}

TEST_CASE(
    "Native transfers invalidate moved identities and retain target handles",
    "[inventory-model][inventory-native-transfer]") {
  auto source = Carried();
  const auto weapon = RequireValue(source.Deliver(Weapon({Gem()})));
  const auto gem = source.HandleAt(InventoryTable::kGem, 0);
  if (!gem) FAIL("missing source gem");
  RequireOk(source.SetOrder(InventoryTable::kWeapon, std::array{weapon}));
  auto target = Carried();
  const auto held = RequireValue(target.Add(Misc()));
  const auto received = RequireValue(target.TransferFrom(source, weapon));
  RequireRefusal(source.Check(weapon), "stale item handle");
  RequireRefusal(source.Check(*gem), "stale item handle");
  CHECK(source.State().blades.empty());
  CHECK(source.State().order.weapons.empty());
  CHECK(target.Weapon(received) != nullptr);
  CHECK(target.Misc(held) != nullptr);
}

TEST_CASE(
    "Native transfers roll back copied parts when source removal is refused",
    "[inventory-model][inventory-native-transfer]") {
  auto source = Carried();
  RequireValue(source.Deliver(Weapon()));
  const auto blade = source.HandleAt(InventoryTable::kBlade, 0);
  if (!blade) FAIL("missing attached blade");
  auto target = Carried();
  const auto before_source = source.State();
  const auto before_target = target.State();
  RequireRefusal(target.TransferFrom(source, *blade), "attached to");
  CHECK(source.State() == before_source);
  CHECK(target.State() == before_target);
}

TEST_CASE("Native copies reject stale handles and isolate self-copy reads",
          "[inventory-model][inventory-native-transfer]") {
  auto model = Carried();
  const auto stale = RequireValue(model.Add(Gem()));
  RequireOk(model.Remove(stale));
  RequireRefusal(model.CopyFrom(model, stale), "stale item handle");
  const auto stack = RequireValue(model.Add(Misc(4)));
  const auto received = RequireValue(model.CopyFrom(model, stack));
  CHECK(received == stack);
  const auto* doubled = model.Misc(stack);
  if (doubled == nullptr) FAIL("self-copy invalidated its source stack");
  CHECK(doubled->count == 8);
  RequireRefusal(model.TransferFrom(model, stack), "same inventory");
}

TEST_CASE(
    "Native combination replaces the first identity without taking an earlier "
    "hole",
    "[inventory-model][inventory-native-combination]") {
  auto model = Carried();
  const auto hole = RequireValue(model.Add(Blade()));
  const auto first = RequireValue(model.Add(Blade(2)));
  const auto second = RequireValue(model.Add(Blade(3)));
  RequireOk(model.Remove(hole));
  RequireOk(model.SetOrder(InventoryTable::kBlade, std::array{first, second}));
  const auto combined = RequireValue(model.Combine(first, second, Blade(4)));
  CHECK(combined.slot == first.slot);
  CHECK(combined.generation != first.generation);
  RequireRefusal(model.Check(first), "stale item handle");
  RequireRefusal(model.Check(second), "stale item handle");
  CHECK(model.State().blades.size() == 1);
  CHECK(model.State().order.blades ==
        std::vector<std::uint16_t>{combined.slot});
}

TEST_CASE(
    "Native blade combination retains the disassembled weapon's other parts",
    "[inventory-model][inventory-native-combination]") {
  auto model = Carried();
  const auto weapon = RequireValue(model.Deliver(Weapon({Gem()})));
  RequireOk(model.SetEquipped(weapon, true));
  const auto first = model.HandleAt(InventoryTable::kBlade, 0);
  const auto grip = model.HandleAt(InventoryTable::kGrip, 0);
  const auto gem = model.HandleAt(InventoryTable::kGem, 0);
  if (!first || !grip || !gem) FAIL("missing assembled ingredients");
  const auto second = RequireValue(model.Add(Blade(2)));
  const auto result = RequireValue(model.Combine(*first, second, Blade(3)));
  CHECK(model.Blade(result) != nullptr);
  CHECK(model.State().weapons.empty());
  CHECK(model.Grip(*grip) != nullptr);
  CHECK(model.Gem(*gem) != nullptr);
  RequireRefusal(model.Check(weapon), "stale item handle");
}

TEST_CASE(
    "Native shield combination detaches rather than deletes both sets of gems",
    "[inventory-model][inventory-native-combination]") {
  auto model = Carried();
  const auto first = RequireValue(model.Deliver(items::ShieldDelivery{
      .base = Armor("shield.item-127"), .gems = {Gem()}}));
  const auto second = RequireValue(model.Deliver(items::ShieldDelivery{
      .base = Armor("shield.item-128"), .gems = {Gem(262)}}));
  RequireOk(model.SetEquipped(first, true));
  const auto result =
      RequireValue(model.Combine(first, second, Armor("shield.item-129")));
  const auto* shield = model.Shield(result);
  if (shield == nullptr) FAIL("missing combined shield");
  CHECK_FALSE(shield->equipped);
  CHECK_FALSE(shield->gems[0]);
  CHECK(model.State().gems.size() == 2);
  const auto gem = model.HandleAt(InventoryTable::kGem, 0);
  if (!gem) FAIL("detachment deleted the gem");
  RequireOk(model.Remove(*gem));
  CHECK(model.State().gems.size() == 1);
}

TEST_CASE("Native armor combination clears worn placement from the result",
          "[inventory-model][inventory-native-combination]") {
  auto model = Carried();
  const auto first = RequireValue(model.Add(Armor()));
  const auto second = RequireValue(model.Add(Armor("helm.item-144")));
  RequireOk(model.Wear(first, 1));
  RequireOk(model.Wear(second, 2));
  auto result = Armor("helm.item-145");
  result.worn_limb = 1;
  const auto combined = RequireValue(model.Combine(first, second, result));
  const auto* armor = model.Armor(combined);
  if (armor == nullptr) FAIL("missing combined armor");
  CHECK(armor->worn_limb == items::kNotWorn);
  CHECK(armor->definition == result.definition);
}

TEST_CASE(
    "Native combination failure preserves equipped owners and ingredients",
    "[inventory-model][inventory-native-combination]") {
  auto model = Carried();
  const auto weapon = RequireValue(model.Deliver(Weapon({Gem()})));
  RequireOk(model.SetEquipped(weapon, true));
  const auto first = model.HandleAt(InventoryTable::kBlade, 0);
  if (!first) FAIL("missing blade");
  const auto second = RequireValue(model.Add(Blade(2)));
  auto result = Blade(3);
  result.definition = "blade.missing";
  const auto before = model.State();
  RequireRefusal(model.Combine(*first, second, result),
                 "unknown item definition");
  CHECK(model.State() == before);
  CHECK(model.Weapon(weapon) != nullptr);
}

TEST_CASE("Native combination refuses repeated and foreign ingredients",
          "[inventory-model][inventory-native-combination]") {
  auto model = Carried();
  const auto first = RequireValue(model.Add(Blade()));
  auto other = Carried();
  const auto foreign = RequireValue(other.Add(Blade(2)));
  const auto before = model.State();
  RequireRefusal(model.Combine(first, first, Blade(3)), "distinct ingredients");
  RequireRefusal(model.Combine(first, foreign, Blade(3)), "another inventory");
  CHECK(model.State() == before);
}

TEST_CASE(
    "Native item attributes survive combination and transfer beyond signed "
    "bytes",
    "[inventory-model][inventory-wide-attributes]") {
  auto model = Carried();
  const auto first = RequireValue(model.Add(Blade()));
  const auto second = RequireValue(model.Add(Blade(2)));
  auto result = Blade(3);
  result.attributes = {
      .strength = 70000, .intelligence = -500, .agility = 1000};
  const auto combined = RequireValue(model.Combine(first, second, result));
  auto storage =
      RequireValue(InventoryModel::Create(Catalog(), items::kStoragePolicy));
  const auto transferred = RequireValue(storage.TransferFrom(model, combined));
  const auto* received = storage.Blade(transferred);
  if (received == nullptr) FAIL("missing transferred result");
  CHECK(received->attributes == result.attributes);
  RequireRefusal(storage.ToContainerRecords(),
                 "strength 70000 exceeds legacy signed-byte storage");
  CHECK(model.State().blades.empty());
}

TEST_CASE(
    "Legacy inventory export refuses wide shield attributes without truncation",
    "[inventory-model][inventory-wide-attributes]") {
  auto model = Carried();
  auto base = Armor("shield.item-127");
  base.attributes.intelligence = -129;
  const auto shield = RequireValue(
      model.Deliver(items::ShieldDelivery{.base = base, .gems = {}}));
  const auto before = model.State();
  RequireRefusal(model.ToInventoryRecords(),
                 "intelligence -129 exceeds legacy signed-byte storage");
  CHECK(model.State() == before);
  CHECK(model.Shield(shield) != nullptr);
}

TEST_CASE("Inventory model updates keep the definition and placement",
          "[inventory-model]") {
  auto model = Carried();
  const auto armor = RequireValue(model.Add(Armor()));
  RequireOk(model.Wear(armor, 1));
  auto repaired = Armor();
  repaired.durability.dp = 20;
  RequireOk(model.Update(armor, repaired));
  const auto* updated = model.Armor(armor);
  REQUIRE(updated != nullptr);
  if (updated == nullptr) return;
  CHECK(updated->durability.dp == 20);
  CHECK(updated->worn_limb == 1);

  const auto before = model.State();
  RequireRefusal(model.Update(armor, Armor("helm.item-144")),
                 "cannot change the item's definition");
  auto broken = Armor();
  broken.durability.dp = 21;
  RequireRefusal(model.Update(armor, broken), "DP or PP above its maximum");
  RequireRefusal(model.Update(armor, Misc()), "another kind of item");
  CHECK(model.State() == before);

  const auto stack = RequireValue(model.Add(Misc()));
  RequireRefusal(model.Update(stack, Misc(0)), "empty stack");
  RequireOk(model.Update(stack, Misc(9)));
  CHECK(model.Misc(stack)->count == 9);
}

TEST_CASE("Inventory model equips one weapon, shield and armor per limb",
          "[inventory-model]") {
  auto model = Carried();
  const auto first = RequireValue(model.Deliver(Weapon()));
  const auto second = RequireValue(model.Deliver(Weapon()));
  RequireOk(model.SetEquipped(first, true));
  RequireOk(model.SetEquipped(second, true));
  CHECK_FALSE(model.Weapon(first)->equipped);
  CHECK(model.Weapon(second)->equipped);
  RequireOk(model.SetEquipped(second, false));
  CHECK_FALSE(model.Weapon(second)->equipped);

  const auto helm = RequireValue(model.Add(Armor()));
  const auto spare = RequireValue(model.Add(Armor("helm.item-144")));
  RequireOk(model.Wear(helm, 1));
  RequireOk(model.Wear(spare, 1));
  CHECK(model.Armor(helm)->worn_limb == items::kNotWorn);
  CHECK(model.Armor(spare)->worn_limb == 1);
  RequireRefusal(model.Wear(spare, 8), "invalid worn limb 8");
  RequireRefusal(model.SetEquipped(helm, true), "only a weapon or shield");

  auto storage =
      RequireValue(InventoryModel::Create(Catalog(), items::kStoragePolicy));
  const auto stored = RequireValue(storage.Deliver(Weapon()));
  RequireRefusal(storage.SetEquipped(stored, true),
                 "storage: only the carried inventory has equipment");
  const std::array rows{stored};
  RequireRefusal(storage.SetOrder(InventoryTable::kWeapon, rows),
                 "only the carried inventory has a list order");
}

TEST_CASE(
    "Inventory model refuses definitions the catalog lacks or of "
    "another kind",
    "[inventory-model]") {
  auto model = Carried();
  auto unknown = Blade();
  unknown.definition = "blade.unknown";
  RequireRefusal(model.Add(unknown), "unknown item definition 'blade.unknown'");
  auto misplaced = Blade();
  misplaced.definition = "gem.item-261";
  RequireRefusal(model.Add(misplaced), "'gem.item-261' is a gem definition");
  RequireRefusal(model.Add(Armor("shield.item-127")),
                 "'shield.item-127' is a shield definition");
  auto unmaterial = Blade();
  unmaterial.material = "material.cheese";
  RequireRefusal(model.Add(unmaterial), "unknown material");
  CHECK(model.State() == items::InventoryState{});
  RequireRefusal(InventoryModel::Create(nullptr, items::kCarriedPolicy),
                 "item catalog is unavailable");
}

TEST_CASE("Inventory records round trip through the model",
          "[inventory-model]") {
  auto model = Carried();
  const auto weapon = RequireValue(model.Deliver(Weapon({Gem(262)})));
  RequireOk(model.SetEquipped(weapon, true));
  const auto shield = RequireValue(model.Deliver(items::ShieldDelivery{
      .base = Armor("shield.item-128"), .gems = {Gem()}}));
  const auto misc = RequireValue(model.Add(Misc()));
  RequireOk(model.SetOrder(InventoryTable::kMisc, std::array{misc}));

  const auto records = RequireValue(model.ToInventoryRecords());
  CheckExportedBlade(records);
  CheckExportedParts(records);
  CheckExportedRelations(records);

  const auto restored = RequireValue(InventoryModel::FromRecords(
      Catalog(), records.items, records.order, items::OrderImport::kStrict));
  CHECK(restored.State() == model.State());
  CHECK(RequireValue(restored.ToInventoryRecords()) == records);
  RequireRefusal(model.ToContainerRecords(), "not the storage container");
  (void)shield;
}

TEST_CASE("Native item identities remain native at legacy inventory export",
          "[inventory-model][native-item-identity]") {
  const auto definitions = Catalog()->Definitions();
  std::vector<VS::Content::ItemDefinition> extended(definitions.begin(),
                                                    definitions.end());
  extended.push_back(
      {.id = "blade.practice-knife", .kind = VS::Content::ItemKind::kBlade});
  const auto catalog = std::make_shared<const VS::Content::ItemCatalog>(
      RequireValue(VS::Content::ItemCatalog::Create(std::move(extended))));
  auto model =
      RequireValue(InventoryModel::Create(catalog, items::kCarriedPolicy));
  auto delivery = Weapon();
  delivery.blade.definition = "blade.practice-knife";
  const auto weapon = RequireValue(model.Deliver(delivery));
  CHECK(model.Check(weapon));
  const auto before = model.State();
  RequireRefusal(model.ToInventoryRecords(), "no legacy save representation");
  CHECK(model.State() == before);
  auto stored = before;
  stored.order = {};
  auto storage = RequireValue(InventoryModel::FromState(
      catalog, items::kStoragePolicy, std::move(stored)));
  RequireRefusal(storage.ToContainerRecords(), "no legacy save representation");
  CHECK(storage.State().blades.front().item.definition ==
        "blade.practice-knife");
}

TEST_CASE("Original records refuse an unmapped appearance on a numbered item",
          "[inventory-model][native-item-appearance]") {
  const auto definitions = Catalog()->Definitions();
  std::vector<VS::Content::ItemDefinition> edited(definitions.begin(),
                                                  definitions.end());
  edited.front().model = "model.weapon.authored";
  const auto catalog = std::make_shared<const VS::Content::ItemCatalog>(
      RequireValue(VS::Content::ItemCatalog::Create(std::move(edited))));
  for (const auto& policy : {items::kCarriedPolicy, items::kStoragePolicy}) {
    auto model = RequireValue(InventoryModel::Create(catalog, policy));
    const auto blade = RequireValue(model.Add(Blade()));
    const auto before = model.State();
    if (policy == items::kCarriedPolicy) {
      RequireRefusal(model.ToInventoryRecords(), "model.weapon.authored");
    } else {
      RequireRefusal(model.ToContainerRecords(), "model.weapon.authored");
    }
    CHECK(model.Check(blade));
    CHECK(model.State() == before);
  }
}

TEST_CASE("Legacy inventory records project the bound model, not stale bytes",
          "[inventory-model][native-item-appearance]") {
  namespace content = VS::Content;
  const auto definitions = Catalog()->Definitions();
  std::vector<content::ItemDefinition> edited(definitions.begin(),
                                              definitions.end());
  for (auto& item : edited) {
    if (item.id == "blade.item-1") item.model = "model.weapon.axe";
    if (item.id == "shield.item-128") item.model = "model.weapon.buckler";
  }
  content::ConversionManifest manifest;
  const std::string converter(content::kWepModelConverterName);
  manifest.converters.emplace(converter, content::kWepModelConverterVersion);
  for (const auto& [id, source] :
       {std::pair{"model.weapon.axe", "OBJ/0A.WEP"},
        std::pair{"model.weapon.buckler", "OBJ/60.WEP"}}) {
    auto& output = manifest.outputs.emplace_back();
    output.id = id;
    output.source = source;
    output.converter = converter;
  }
  const auto base =
      RequireValue(content::ItemCatalog::Create(std::move(edited)));
  const auto catalog = std::make_shared<const content::ItemCatalog>(
      RequireValue(base.WithModels(manifest)));
  auto model =
      RequireValue(InventoryModel::Create(catalog, items::kCarriedPolicy));
  RequireValue(model.Add(Blade()));
  RequireValue(
      model.Deliver(items::ShieldDelivery{.base = Armor("shield.item-128")}));
  const auto before = model.State();
  const auto records = RequireValue(model.ToInventoryRecords());
  CHECK(records.items.blades[0].weapon_model_id == 10);
  CHECK(records.items.shields[0].base.weapon_model_id == 96);
  CHECK(model.State() == before);
  auto state = before;
  state.order = {};
  const auto stored = RequireValue(InventoryModel::FromState(
      catalog, items::kStoragePolicy, std::move(state)));
  const auto storage = RequireValue(stored.ToContainerRecords());
  CHECK(storage.blades[0].weapon_model_id == 10);
  CHECK(storage.shields[0].base.weapon_model_id == 96);
}

TEST_CASE("Inventory record import refuses inconsistent records",
          "[inventory-model]") {
  auto model = Carried();
  RequireValue(model.Deliver(Weapon({Gem()})));
  RequireValue(model.Add(Misc()));
  const auto good = RequireValue(model.ToInventoryRecords());
  const auto refuse =
      [](const items::InventoryRecords& records, const std::string& reason,
         items::OrderImport import = items::OrderImport::kStrict) {
        INFO(reason);
        RequireRefusal(InventoryModel::FromRecords(Catalog(), records.items,
                                                   records.order, import),
                       reason);
      };

  auto records = good;
  records.items.blades[0].sub_id = 7;
  refuse(records, "inventory.blades/slot 1: sub id 7 disagrees with item 1");
  records = good;
  records.items.blades[0].id = 254;
  refuse(records, "item 254 has no definition");
  records = good;
  records.items.weapons[0].grip = 2;
  refuse(records, "inventory.weapons/slot 1: blade=1, grip=2: dangling");
  records = good;
  records.items.weapons[1] = records.items.weapons[0];
  records.items.weapons[1].index = 2;
  records.items.weapons[1].is_equipped = 0;
  refuse(records,
         "inventory.weapons/slot 2: blade=1, grip=1: dangling or "
         "shared part");
  records = good;
  records.items.weapons[0].gems[3] = 1;
  refuse(records, "the fourth gem entry is set");
  records = good;
  records.items.misc[0].index = 9;
  refuse(records, "inventory.misc/slot 1: stored index 9, expected 1");
  records = good;
  records.items.gems[0].set_item_index = 0;
  refuse(records, "inventory.gems/slot 1: parent disagrees");
  records = good;
  records.items.weapons[3].is_equipped = 1;
  refuse(records, "inventory.weapons/slot 4: empty slot is equipped");
  records = good;
  records.items.misc[0].count = 0;
  refuse(records, "inventory.misc/slot 1: empty stack");

  records = good;
  records.order.misc = {2};
  refuse(records,
         "inventory_order.misc/slot 1: reference 2 points to an "
         "empty slot");
  records.order.misc = {0, 1};
  refuse(records,
         "inventory_order.misc/slot 2: reference 1 follows an empty "
         "row");
  records.order.misc = {1, 1};
  refuse(records, "inventory_order.misc/slot 2: duplicate reference 1");
  records.order.misc = {65};
  refuse(records, "reference 65 exceeds capacity 64",
         items::OrderImport::kCompact);

  // The original leaves stale rows after an item is consumed; compaction
  // drops them and the holes.
  records.order.misc = {0, 2, 1};
  const auto compact = RequireValue(InventoryModel::FromRecords(
      Catalog(), records.items, records.order, items::OrderImport::kCompact));
  CHECK(compact.State().order.misc == std::vector<std::uint16_t>{0});
}

TEST_CASE("Storage records round trip without equipment or list order",
          "[inventory-model]") {
  auto storage =
      RequireValue(InventoryModel::Create(Catalog(), items::kStoragePolicy));
  RequireValue(storage.Deliver(Weapon({Gem()})));
  for (int i = 0; i < 256; ++i) {
    REQUIRE(storage.Add(Misc()).has_value());
  }
  const auto records = RequireValue(storage.ToContainerRecords());
  // Container indices wrap at 256, as its copy writes them.
  CHECK(records.misc[255].index == 0);
  CHECK(records.misc[254].index == 255);
  CHECK(records.weapons[1].index == 0);
  const auto restored =
      RequireValue(InventoryModel::FromRecords(Catalog(), records));
  CHECK(restored.State() == storage.State());
  RequireRefusal(storage.ToInventoryRecords(), "not the carried inventory");

  // The container does not number its records.
  auto renumbered = records;
  renumbered.misc[0].index = 77;
  CHECK(InventoryModel::FromRecords(Catalog(), renumbered).has_value());
}

TEST_CASE("Structure validation needs no catalog", "[inventory-model]") {
  items::InventoryState state;
  state.misc.push_back({.slot = 64, .item = Misc()});
  RequireRefusal(items::ValidateStructure(state, items::kCarriedPolicy),
                 "inventory.misc/slot 65: outside the 64 slots");
  CHECK(items::ValidateStructure(state, items::kStoragePolicy).has_value());
  state.misc.push_back({.slot = 3, .item = Misc()});
  RequireRefusal(items::ValidateStructure(state, items::kStoragePolicy),
                 "storage.misc/slot 4: slot repeated or out of order");

  items::InventoryState worn;
  auto helm = Armor();
  helm.worn_limb = 1;
  worn.armor = {{.slot = 0, .item = helm}, {.slot = 1, .item = helm}};
  RequireRefusal(items::ValidateStructure(worn, items::kCarriedPolicy),
                 "inventory.armor/slot 2: limb 1 is already worn");
  worn.order.armor = {0};
  RequireRefusal(items::ValidateStructure(worn, items::kStoragePolicy),
                 "storage_order.armor/slot 1: storage has no list order");
}

TEST_CASE("Extracted item catalog accepts the New Game inventory",
          "[inventory-model][content-tables]") {
  if (!VS::Content::DataStore::OpenShared("Native\\data")) {
    SKIP("Extracted Native/data is unavailable");
  }
  const auto* store = VS::Content::DataStore::Get();
  REQUIRE(store != nullptr);
  if (store == nullptr) return;
  items::InventoryContents contents{};
  static_assert(sizeof(VS::Title::kNewGameInventoryTemplate) ==
                sizeof(contents));
  std::memcpy(&contents, VS::Title::kNewGameInventoryTemplate,
              sizeof(contents));
  const auto model = RequireValue(InventoryModel::FromRecords(
      store->ItemsShared(), contents, {}, items::OrderImport::kStrict));
  REQUIRE(model.State().weapons.size() == 1);
  CHECK(model.State().blades[0].item.definition == "blade.scimitar");
  CHECK(model.State().weapons[0].item.equipped);
  const auto records = RequireValue(model.ToInventoryRecords());
  CheckTemplateWeapons(records, contents);
  CHECK(records.items.blades == contents.blades);
}
