#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Menu/LootTerminalWorld.hpp"

namespace VS::tests::loot_terminal {
namespace {
namespace support = loot_support;
using support::Row;
using support::Take;

Items::ItemHandle WeaponLoot(World& world) {
  const auto misc = Take(world.workspace.inventory.Add(support::Misc()));
  const auto weapon =
      Take(loot::StageWeapon(support::Weapon(), world.workspace.inventory));
  world.runtime.cursor = {2, 0, 1};
  world.workspace.rows[0] = Row(Category::kMisc, misc);
  world.workspace.rows[1] = Row(Category::kWeapon, weapon);
  return weapon;
}

void MiscLoot(World& world, std::uint8_t first, std::uint8_t second,
              int first_id = 323) {
  auto& model = world.workspace.inventory;
  world.runtime.cursor = {3, 0, 2};
  world.workspace.rows[0] =
      Row(Category::kMisc, Take(model.Add(support::Misc(first, first_id))));
  world.workspace.rows[1] =
      Row(Category::kBlade, Take(model.Add(support::Blade())));
  world.workspace.rows[2] =
      Row(Category::kMisc, Take(model.Add(support::Misc(second))));
}

void FillRows(World& world, std::size_t count) {
  world.runtime.cursor = {count, 0, 0};
  for (std::size_t row = 0; row < count; ++row) {
    world.workspace.rows[row] = Row(
        Category::kGem, Take(world.workspace.inventory.Add(support::Gem())));
  }
}

void Preview(loot::StackConsolidationState& state, World& world) {
  static_cast<void>(loot::UpdateStackConsolidation(state, world, 0));
  world.runtime.loot_step = 6;
  static_cast<void>(loot::UpdateStackConsolidation(state, world));
}

std::size_t Total(const Items::InventoryModel& inventory, int id) {
  const auto definition = support::Misc(1, id).definition;
  std::size_t total = 0;
  for (const auto& entry : inventory.State().misc) {
    if (entry.item.definition == definition) total += entry.item.count;
  }
  return total;
}

void CheckPanelReturn(World& world, loot::LootSelectionState& state) {
  world.runtime.loot_step = 1;
  world.runtime.controls_enabled = 0;
  world.calls.clear();
  REQUIRE(loot::UpdateLootSelection(state, world) == 0);
  CHECK(state.step == 8);
  CHECK(world.calls.empty());
  world.runtime.loot_step = 0;
  REQUIRE(loot::UpdateLootSelection(state, world) == 0);
  CHECK(state.step == 0);
  CHECK(world.runtime.controls_enabled == 1);
  CHECK(world.calls ==
        std::vector<std::int64_t>{static_cast<int>(Call::kRefresh), 0});
}
}  // namespace

TEST_CASE("Loot transition preserves an already hidden HUD",
          "[loot-native][F02843][menu-loot-terminal]") {
  World world;
  loot::InventoryTransitionState state;
  world.runtime.hud_hidden = 1;
  world.runtime.hud_slide_offset = 41;
  CHECK(loot::UpdateInventoryTransition(state, world, Category::kGem) == 0);
  CHECK(world.runtime.inventory_category == 6);
  CHECK(loot::UpdateInventoryTransition(state, world) == 0);
  CHECK(loot::UpdateInventoryTransition(state, world) == 0);
  world.inventory_result = -1;
  CHECK(loot::UpdateInventoryTransition(state, world) == 0);
  CHECK(world.runtime.hud_hidden == 1);
  CHECK(world.runtime.hud_slide_offset == 41);
  CHECK(loot::UpdateInventoryTransition(state, world) == 1);
  CHECK(world.runtime.show_loot == 1);
}

TEST_CASE(
    "Loot inventory transition keeps native owners and callee panel changes",
    "[loot-native][F02843][menu-loot-terminal]") {
  World world;
  const auto held = Take(world.ashley.Add(support::Blade()));
  const auto staged = WeaponLoot(world);
  loot::InventoryTransitionState state{1, 0};
  world.change_inventory_ui = true;
  world.nested_ui.secondary_title = 1;
  world.nested_category = 3;
  CHECK(loot::UpdateInventoryTransition(state, world) == 0);
  CHECK(world.runtime.hud_slide_offset == 0x200000);
  CHECK(world.runtime.inventory_ui.secondary_step == 1);
  world.inventory_result = 1;
  CHECK(loot::UpdateInventoryTransition(state, world) == 0);
  CHECK(world.runtime.hud_hidden == 0);
  CHECK(world.ashley.Check(held));
  CHECK(world.workspace.inventory.Check(staged));
}

TEST_CASE("Loot transition refuses invalid category and curve indices",
          "[loot-native][F02843][menu-loot-terminal]") {
  World world;
  loot::InventoryTransitionState state;
  CHECK_THROWS_AS(
      loot::UpdateInventoryTransition(state, world, Category::kManage),
      std::runtime_error);
  world.runtime.inventory_ui.secondary_step = 11;
  CHECK_THROWS_AS(loot::UpdateInventoryTransition(state, world),
                  std::runtime_error);
}

TEST_CASE(
    "Loot disassembly removes the assembly and detaches sparse components",
    "[loot-native][F02844][menu-loot-terminal]") {
  World world;
  const auto root = WeaponLoot(world);
  loot::DisassemblyState state;
  CHECK(loot::UpdateDisassembly(state, world, 1) == 0);
  world.runtime.loot_step = 6;
  CHECK(loot::UpdateDisassembly(state, world) == 0);
  CHECK(world.runtime.cursor.count == 5);
  const auto grip = world.workspace.rows[2].item;
  const auto gem = world.workspace.rows[4].item;
  state.step = 5;
  world.runtime.loot_step = 6;
  CHECK(loot::UpdateDisassembly(state, world) == 0);
  CHECK(world.runtime.cursor.count == 5);
  CHECK_FALSE(world.workspace.inventory.Check(root));
  CHECK_FALSE(Take(world.workspace.inventory.Parent(grip)));
  CHECK_FALSE(Take(world.workspace.inventory.Parent(gem)));
}

TEST_CASE("Loot shield disassembly cancellation preserves native identity",
          "[loot-native][F02844][menu-loot-terminal]") {
  World world;
  const auto shield =
      Take(loot::StageShield(support::Shield(), world.workspace.inventory));
  world.runtime.cursor.count = 1;
  world.workspace.rows[0] = Row(Category::kShield, shield);
  const auto before = world.workspace.inventory.State();
  loot::DisassemblyState state;
  CHECK(loot::UpdateDisassembly(state, world, 0) == 0);
  world.runtime.loot_step = 6;
  CHECK(loot::UpdateDisassembly(state, world) == 0);
  CHECK(world.workspace.rows[1].item == shield);
  state.step = 4;
  world.input.pressed = 0x40;
  CHECK(loot::UpdateDisassembly(state, world) == 0);
  world.runtime.loot_step = 6;
  CHECK(loot::UpdateDisassembly(state, world) == 0);
  CHECK(world.workspace.inventory.State() == before);
  CHECK(world.workspace.inventory.Check(shield));
  CHECK(world.runtime.cursor.count == 1);
}

TEST_CASE("Loot disassembly refuses stale and foreign roots before backup",
          "[loot-native][F02844][menu-loot-terminal]") {
  World world;
  const auto root = WeaponLoot(world);
  world.workspace.working_rows[0].state = 9;
  auto copy = world.workspace.inventory;
  const auto foreign = copy.HandleAt(root.table, root.slot);
  if (!foreign) FAIL("missing copied root");
  world.workspace.rows[1].item = *foreign;
  loot::DisassemblyState state;
  CHECK_THROWS_AS(loot::UpdateDisassembly(state, world, 1), std::runtime_error);
  CHECK(world.workspace.working_rows[0].state == 9);
  world.workspace.rows[1].item = root;
  support::Ok(world.workspace.inventory.Remove(root));
  Take(loot::StageWeapon(support::Weapon(), world.workspace.inventory));
  CHECK_THROWS_AS(loot::UpdateDisassembly(state, world, 1), std::runtime_error);
  CHECK(world.workspace.working_rows[0].state == 9);
}

TEST_CASE("Confirmed shield disassembly keeps the base and frees every gem",
          "[loot-native][F02844][menu-loot-terminal]") {
  World world;
  const auto root =
      Take(loot::StageShield(support::Shield(), world.workspace.inventory));
  world.runtime.cursor.count = 1;
  world.workspace.rows[0] = Row(Category::kShield, root);
  loot::DisassemblyState state;
  CHECK(loot::UpdateDisassembly(state, world, 0) == 0);
  world.runtime.loot_step = 6;
  CHECK(loot::UpdateDisassembly(state, world) == 0);
  const auto gem = world.workspace.rows[3].item;
  state.step = 5;
  world.runtime.loot_step = 6;
  CHECK(loot::UpdateDisassembly(state, world) == 0);
  const auto* shield = world.workspace.inventory.Shield(root);
  if (shield == nullptr) FAIL("shield disappeared on disassembly");
  CHECK(shield->gems == Items::GemSockets{});
  CHECK_FALSE(Take(world.workspace.inventory.Parent(gem)));
  CHECK(world.runtime.cursor.count == 3);
}

TEST_CASE("Disassembly backs up the final owned row without byte truncation",
          "[loot-native][F02844][menu-loot-terminal]") {
  World world;
  const auto root = WeaponLoot(world);
  world.runtime.cursor.count = world.workspace.rows.size();
  const auto last = world.workspace.rows.size() - 1;
  world.workspace.rows[last] = Row(Category::kWeapon, root);
  loot::DisassemblyState state;
  CHECK(loot::UpdateDisassembly(state, world, last) == 0);
  CHECK(world.workspace.working_rows[last].item == root);
  state.step = 6;
  world.runtime.loot_step = 6;
  world.workspace.rows[last] = {};
  CHECK(loot::UpdateDisassembly(state, world) == 0);
  CHECK(world.workspace.rows[last].item == root);
}

TEST_CASE("Small consolidated loot is limited by supply, not free bag room",
          "[loot-native][F02845][menu-loot-terminal][issue-412]") {
  World world;
  MiscLoot(world, 2, 3);
  const auto held = Take(world.ashley.Add(support::Misc(80)));
  const auto before = world.ashley.State();
  loot::StackConsolidationState state;
  Preview(state, world);
  CHECK(world.runtime.cursor.count == 1);
  CHECK(Total(world.workspace.inventory, 323) == 5);
  CHECK(state.stack_room == 15);
  state.step = 5;
  world.runtime.loot_step = 6;
  CHECK(loot::UpdateStackConsolidation(state, world) == 0);
  CHECK(world.runtime.cursor.count == 2);
  CHECK(world.workspace.rows[0].category ==
        static_cast<std::uint8_t>(Category::kBlade));
  CHECK(world.ashley.Check(held));
  CHECK(world.ashley.State() == before);
}

namespace {
Items::ItemHandle NativeStackLoot(World& world) {
  const auto catalog = std::make_shared<const Content::ItemCatalog>(
      Take(Content::ItemCatalog::Create({
          {.id = "consumable.practice", .kind = Content::ItemKind::kConsumable},
          {.id = "sigil.practice", .kind = Content::ItemKind::kSigil},
      })));
  auto& source = world.workspace.inventory;
  source = Take(Items::InventoryModel::Create(catalog, Items::kCarriedPolicy));
  world.ashley =
      Take(Items::InventoryModel::Create(catalog, Items::kCarriedPolicy));
  const Items::MiscItem stack{"consumable.practice", 3};
  const auto original = Take(source.Add(stack));
  world.workspace.rows[0] = Row(Category::kMisc, original);
  world.workspace.rows[1] = Row(Category::kMisc, Take(source.Add(stack)));
  world.workspace.rows[2] = Row(
      Category::kMisc, Take(source.Add(Items::MiscItem{"sigil.practice", 1})));
  world.runtime.cursor = {3, 0, 0};
  return original;
}
}  // namespace

TEST_CASE("A missing item prompt rolls back the preview before input",
          "[loot-native][menu-loot-terminal][native-loot-policy][F02845]") {
  World world;
  const auto original = NativeStackLoot(world);
  const auto rows = world.workspace.rows;
  world.prompt_available = false;
  loot::StackConsolidationState state;
  Preview(state, world);
  REQUIRE(loot::UpdateStackConsolidation(state, world) == 0);
  REQUIRE(loot::UpdateStackConsolidation(state, world) == 0);
  CHECK(world.runtime.show_loot == 0);
  world.runtime.loot_step = 6;
  REQUIRE(loot::UpdateStackConsolidation(state, world) == 0);
  CHECK(world.workspace.rows == rows);
  CHECK(world.workspace.inventory.Check(original));
  CHECK_FALSE(world.workspace.inventory_backup);
}

namespace {
void ChooseNativeStackPreview(loot::StackConsolidationState& state,
                              World& world, std::uint32_t button) {
  Preview(state, world);
  for (int frame = 0; frame < 3; ++frame) {
    REQUIRE(loot::UpdateStackConsolidation(state, world) == 0);
  }
  CHECK(world.prompt_item == "consumable.practice");
  world.input.pressed = button;
  REQUIRE(loot::UpdateStackConsolidation(state, world) == 0);
  world.runtime.loot_step = 6;
  REQUIRE(loot::UpdateStackConsolidation(state, world) == 0);
  CHECK_FALSE(world.workspace.inventory_backup);
}
}  // namespace

TEST_CASE("Unnumbered stack previews bind the selected name and can reopen",
          "[loot-native][menu-loot-terminal][native-loot-policy][F02845]") {
  World world;
  const auto original = NativeStackLoot(world);
  auto& source = world.workspace.inventory;
  loot::StackConsolidationState state;
  CHECK_THROWS_AS(loot::UpdateStackConsolidation(state, world, 2),
                  std::runtime_error);
  ChooseNativeStackPreview(state, world, 0x40);
  CHECK(source.Check(original));
  ChooseNativeStackPreview(state, world, 0x20);
  CHECK_FALSE(source.Check(original));
  CHECK(world.runtime.cursor.count == 2);
  CHECK(source.State().misc.size() == 2);
  const auto* combined = source.Misc(world.workspace.rows[1].item);
  if (!combined) FAIL("consolidated native stack missing");
  CHECK(*combined == Items::MiscItem{"consumable.practice", 6});
}

TEST_CASE("Consolidation partitions matching room and full stacks",
          "[loot-native][F02845][menu-loot-terminal]") {
  World world;
  MiscLoot(world, 100, 50);
  Take(world.ashley.Add(support::Misc(60)));
  loot::StackConsolidationState state;
  Preview(state, world);
  const auto& stacks = world.workspace.inventory.State().misc;
  REQUIRE(stacks.size() == 3);
  CHECK(stacks[0].item.count == 40);
  CHECK(stacks[1].item.count == 100);
  CHECK(stacks[2].item.count == 10);
  CHECK(world.workspace.rows[0].state == 1);
  CHECK(world.workspace.rows[1].state == 0);
  CHECK(Total(world.workspace.inventory, 323) == 150);
}

TEST_CASE("Consolidation cancellation restores the original native owner",
          "[loot-native][F02845][menu-loot-terminal]") {
  World world;
  MiscLoot(world, 55, 45);
  const auto original = world.workspace.rows[0].item;
  const auto rows = world.workspace.rows;
  const auto before = world.workspace.inventory.State();
  loot::StackConsolidationState state;
  Preview(state, world);
  const auto preview = world.workspace.rows[0].item;
  CHECK_FALSE(world.workspace.inventory.Check(original));
  state.step = 6;
  world.runtime.loot_step = 6;
  CHECK(loot::UpdateStackConsolidation(state, world) == 0);
  CHECK(world.workspace.inventory.State() == before);
  CHECK(world.workspace.rows == rows);
  CHECK(world.workspace.inventory.Check(original));
  CHECK_FALSE(world.workspace.inventory.Check(preview));
  CHECK_FALSE(world.workspace.inventory_backup);
}

TEST_CASE("Consolidation rejects nested previews and permits a fresh reopening",
          "[loot-native][F02845][menu-loot-terminal]") {
  World world;
  MiscLoot(world, 3, 4);
  loot::StackConsolidationState state;
  Preview(state, world);
  const auto before = world.workspace.inventory.State();
  CHECK_THROWS_AS(loot::UpdateStackConsolidation(state, world, 0),
                  std::runtime_error);
  CHECK(world.workspace.inventory.State() == before);
  state.step = 6;
  world.runtime.loot_step = 6;
  CHECK(loot::UpdateStackConsolidation(state, world) == 0);
  CHECK(loot::UpdateStackConsolidation(state, world, 0) == 0);
  world.runtime.loot_step = 6;
  CHECK(loot::UpdateStackConsolidation(state, world) == 0);
  CHECK(Total(world.workspace.inventory, 323) == 7);
}

TEST_CASE("Consolidation refuses invalid items without overwriting its backup",
          "[loot-native][F02845][menu-loot-terminal]") {
  World world;
  MiscLoot(world, 10, 20, 458);
  loot::StackConsolidationState state;
  world.workspace.working_rows[0].state = 9;
  CHECK_THROWS_AS(loot::UpdateStackConsolidation(state, world, 1),
                  std::runtime_error);
  CHECK(world.workspace.working_rows[0].state == 9);
  CHECK_THROWS_AS(loot::UpdateStackConsolidation(state, world, 0),
                  std::runtime_error);
  world.backups_available = false;
  CHECK_THROWS_AS(loot::UpdateStackConsolidation(state, world, 2),
                  std::runtime_error);
}

TEST_CASE(
    "An unsplittable full consolidation preview leaves all owners unchanged",
    "[loot-native][F02845][menu-loot-terminal]") {
  World world;
  const auto capacity =
      world.workspace.inventory.Policy().Capacity(Items::InventoryTable::kMisc);
  world.runtime.cursor.count = capacity;
  for (std::size_t slot = 0; slot < capacity; ++slot) {
    world.workspace.rows[slot] =
        Row(Category::kMisc, Take(world.workspace.inventory.Add(support::Misc(
                                 slot == 0 ? 100 : 1, slot == 0 ? 323 : 324))));
  }
  Take(world.ashley.Add(support::Misc(50)));
  const auto before = world.workspace.inventory.State();
  const auto rows = world.workspace.rows;
  loot::StackConsolidationState state;
  CHECK(loot::UpdateStackConsolidation(state, world, 0) == 0);
  world.runtime.loot_step = 6;
  CHECK_THROWS_AS(loot::UpdateStackConsolidation(state, world),
                  std::runtime_error);
  CHECK(world.workspace.inventory.State() == before);
  CHECK(world.workspace.rows == rows);
  CHECK(world.runtime.cursor.count == capacity);
  CHECK(world.workspace.inventory.Check(rows[0].item));
  CHECK_FALSE(world.workspace.inventory_backup);
}

TEST_CASE(
    "Consolidation refuses oversized stacks before taking preview ownership",
    "[loot-native][F02845][menu-loot-terminal]") {
  World world;
  MiscLoot(world, 10, 20);
  Take(world.ashley.Add(support::Misc(200)));
  const auto original = world.workspace.rows[0].item;
  const auto before = world.workspace.inventory.State();
  loot::StackConsolidationState state;
  CHECK(loot::UpdateStackConsolidation(state, world, 0) == 0);
  world.runtime.loot_step = 6;
  CHECK_THROWS_AS(loot::UpdateStackConsolidation(state, world),
                  std::runtime_error);
  CHECK(world.workspace.inventory.State() == before);
  CHECK(world.workspace.inventory.Check(original));
  CHECK_FALSE(world.workspace.inventory_backup);
}

TEST_CASE("Take-all transfers only successful claims and records their keys",
          "[loot-native][F02864][menu-loot-terminal]") {
  World world;
  MiscLoot(world, 1, 20, 458);
  const auto blade = world.workspace.rows[1].item;
  world.refused_claims.push_back(blade);
  world.input.pressed = 0x80;
  loot::LootSelectionState state{1, 0, 0};
  CHECK(loot::UpdateLootSelection(state, world) == 0);
  CHECK(world.runtime.claimed == 2);
  CHECK(world.workspace.rows[0].slide_step == 1);
  CHECK(world.workspace.rows[1].slide_step == 0);
  CHECK(world.keys == std::vector<std::uint16_t>{458});
  CHECK(loot::UpdateLootSelection(state, world) == 0);
  CHECK(world.runtime.cursor.count == 1);
  CHECK(world.workspace.rows[0].item == blade);
}

TEST_CASE("Taking native loot never fabricates a key flag",
          "[loot-native][menu-loot-terminal][native-item-drops]") {
  World world;
  const auto catalog = std::make_shared<const Content::ItemCatalog>(
      Take(Content::ItemCatalog::Create({
          {.id = "consumable.tonic", .kind = Content::ItemKind::kConsumable},
          {.id = "key.training", .kind = Content::ItemKind::kKey},
      })));
  auto& source = world.workspace.inventory;
  source = Take(Items::InventoryModel::Create(catalog, Items::kCarriedPolicy));
  world.ashley =
      Take(Items::InventoryModel::Create(catalog, Items::kCarriedPolicy));
  const Items::MiscItem tonic{"consumable.tonic", 2};
  const Items::MiscItem key{"key.training", 1};
  world.workspace.rows[0] = Row(Category::kMisc, Take(source.Add(tonic)));
  world.workspace.rows[1] = Row(Category::kMisc, Take(source.Add(key)));
  world.runtime.cursor = {2, 0, 0};
  world.input.pressed = 0x80;
  loot::LootSelectionState state{1, 0, 0};
  CHECK(loot::UpdateLootSelection(state, world) == 0);
  REQUIRE(world.runtime.claimed == 2);
  CHECK(world.keys.empty());
  CHECK(world.ashley.State().misc.at(0).item == tonic);
  CHECK(world.ashley.State().misc.at(1).item == key);
}

TEST_CASE("A refused single claim records no key and keeps its row",
          "[loot-native][F02864][menu-loot-terminal]") {
  World world;
  auto policy = Items::kCarriedPolicy;
  policy.capacities[static_cast<std::size_t>(Items::InventoryTable::kMisc)] = 1;
  world.ashley = support::Model(policy);
  const auto held = Take(world.ashley.Add(support::Misc(100)));
  MiscLoot(world, 1, 1, 458);
  world.runtime.cursor.selected = 0;
  const auto source = world.workspace.rows[0].item;
  world.input.pressed = 0x20;
  loot::LootSelectionState state{1, 0, 0};
  CHECK(loot::UpdateLootSelection(state, world) == 0);
  CHECK(world.runtime.claimed == 0);
  CHECK(world.keys.empty());
  CHECK(world.workspace.rows[0].slide_step == 0);
  CHECK(world.workspace.inventory.Check(source));
  CHECK(world.ashley.Check(held));
}

TEST_CASE(
    "Single-claim removal waits three frames after transferring ownership",
    "[loot-native][F02864][menu-loot-terminal]") {
  World world;
  MiscLoot(world, 10, 20);
  const auto source = world.workspace.rows[2].item;
  world.input.pressed = 0x20;
  loot::LootSelectionState state{1, 0, 0};
  CHECK(loot::UpdateLootSelection(state, world) == 0);
  CHECK(state.removal_delay == 3);
  CHECK_FALSE(world.workspace.inventory.Check(source));
  for (int frame = 0; frame < 3; ++frame) {
    static_cast<void>(loot::UpdateLootSelection(state, world));
  }
  CHECK(world.runtime.cursor.count == 3);
  CHECK(loot::UpdateLootSelection(state, world) == 0);
  CHECK(world.runtime.cursor.count == 2);
  CHECK(Total(world.ashley, 323) == 20);
}

TEST_CASE("Nine-row wrapping requires a fresh direction press",
          "[loot-native][F02864][menu-loot-terminal]") {
  World world;
  FillRows(world, 9);
  loot::LootSelectionState state{1, 0, 0};
  world.input.repeat = 0x1000;
  CHECK(loot::UpdateLootSelection(state, world) == 0);
  CHECK(world.runtime.cursor == loot::LootCursor{9, 0, 0});
  world.input.pressed = 0x1000;
  CHECK(loot::UpdateLootSelection(state, world) == 0);
  CHECK(world.runtime.cursor == loot::LootCursor{9, 1, 7});
  world.input.repeat = 0x4000;
  world.input.pressed = 0;
  CHECK(loot::UpdateLootSelection(state, world) == 0);
  CHECK(world.runtime.cursor == loot::LootCursor{9, 1, 7});
  world.input.pressed = 0x4000;
  CHECK(loot::UpdateLootSelection(state, world) == 0);
  CHECK(world.runtime.cursor == loot::LootCursor{9, 0, 0});
}

TEST_CASE("Positive leave advances a deferred batch but cancellation does not",
          "[loot-native][F02864][menu-loot-terminal]") {
  World world;
  world.batch_available = true;
  world.staged_count = 8;
  world.leave_result = -1;
  loot::LootSelectionState state{2, 0, 0};
  CHECK(loot::UpdateLootSelection(state, world) == 0);
  CHECK(world.advances == 0);
  state.step = 2;
  world.leave_result = 2;
  CHECK(loot::UpdateLootSelection(state, world) == 0);
  CHECK(world.runtime.cursor == loot::LootCursor{8, 0, 0});
  CHECK(world.runtime.controls_enabled == 0);
  state.step = 2;
  CHECK(loot::UpdateLootSelection(state, world) == 2);
}

TEST_CASE("Loot organization forwards absolute rows and waits for panels",
          "[loot-native][F02864][menu-loot-terminal]") {
  World world;
  FillRows(world, 10);
  const auto weapon =
      Take(loot::StageWeapon(support::Weapon(), world.workspace.inventory));
  world.workspace.rows[3] = Row(Category::kWeapon, weapon);
  world.runtime.cursor = {10, 2, 1};
  world.organize_result = 2;
  loot::LootSelectionState state{3, 0, 0};
  REQUIRE(loot::UpdateLootSelection(state, world) == 0);
  CHECK(state.step == 5);
  CHECK(world.calls ==
        std::vector<std::int64_t>{static_cast<int>(Call::kOrganize), 1, 0,
                                  static_cast<int>(Call::kDisassemble), 1, 4});
  world.disassembly_result = -1;
  REQUIRE(loot::UpdateLootSelection(state, world) == 0);
  CHECK(state.step == 8);
  CheckPanelReturn(world, state);
}

TEST_CASE("Loot selection refuses out-of-range and stale rows",
          "[loot-native][F02864][menu-loot-terminal]") {
  World world;
  FillRows(world, 2);
  world.runtime.cursor = {2, 1, 1};
  loot::LootSelectionState state{1, 0, 0};
  CHECK_THROWS_AS(loot::UpdateLootSelection(state, world), std::runtime_error);
  CHECK(world.runtime.claimed == 0);
  world.runtime.cursor = {1, 0, 0};
  support::Ok(world.workspace.inventory.Remove(world.workspace.rows[0].item));
  CHECK_THROWS_AS(loot::UpdateLootSelection(state, world), std::runtime_error);
}

TEST_CASE("Loot teardown waits for both text layers before destroying staging",
          "[loot-native][F02865][menu-loot-terminal]") {
  World world;
  const auto staged = WeaponLoot(world);
  std::uint8_t step = 5;
  world.dismiss_pending = true;
  world.text_unloaded = false;
  CHECK(loot::UpdateLootScreen(step, world) == 0);
  CHECK(world.releases == 0);
  world.dismiss_pending = false;
  CHECK(loot::UpdateLootScreen(step, world) == 0);
  world.text_unloaded = true;
  CHECK(loot::UpdateLootScreen(step, world) == 1);
  CHECK(world.releases == 1);
  CHECK(world.paging_resets == 1);
  CHECK_FALSE(world.workspace.inventory.Check(staged));
  CHECK(step == 0);
}

TEST_CASE("Loot reopen initializes ownership and clears stale selection",
          "[loot-native][F02865][menu-loot-terminal]") {
  World world;
  const auto old = Take(world.workspace.inventory.Add(support::Misc()));
  std::uint8_t step = 0;
  world.active_workspace = false;
  world.runtime.claimed = 21;
  world.runtime.cursor.offset = 14;
  CHECK(loot::UpdateLootScreen(step, world) == 0);
  CHECK(world.allocations == 1);
  CHECK(world.runtime.claimed == 0);
  CHECK(world.runtime.cursor.offset == 0);
  CHECK_FALSE(world.workspace.inventory.Check(old));
  CHECK(loot::UpdateLootScreen(step, world) == 0);
  CHECK(step == 2);
  world.runtime.loot_step = 0;
  CHECK(loot::UpdateLootScreen(step, world) == 0);
  CHECK(step == 3);
}

TEST_CASE("Empty loot waits for completed information and a face button",
          "[loot-native][F02865][menu-loot-terminal]") {
  World world;
  std::uint8_t step = 1;
  CHECK(loot::UpdateLootScreen(step, world) == 0);
  CHECK(step == 4);
  world.information_done = false;
  world.input.pressed = 0x20;
  CHECK(loot::UpdateLootScreen(step, world) == 0);
  CHECK(step == 4);
  world.information_done = true;
  world.input.pressed = 0x1000;
  CHECK(loot::UpdateLootScreen(step, world) == 0);
  CHECK(step == 4);
  world.input.pressed = 0x20;
  CHECK(loot::UpdateLootScreen(step, world) == 0);
  CHECK(step == 5);
}

TEST_CASE("Loot results classify rewards and defer teardown",
          "[loot-native][F02865][menu-loot-terminal]") {
  const int result = GENERATE(0, 1, 2, -1);
  World world;
  FillRows(world, 8);
  std::uint8_t step = 2;
  world.runtime.show_loot = 1;
  world.runtime.result_kind = -1;
  world.selection_preview = 8;
  world.selection_result = result;
  REQUIRE(loot::UpdateLootScreen(step, world) == 0);
  CHECK(world.runtime.result_kind == (result == 0 ? -1 : result == 1 ? 1 : 0));
  CHECK(step == (result == 0 ? 3 : 5));
  CHECK(world.releases == 0);
  CHECK(world.active_workspace);
  CHECK(world.menu_rows[39].selected == 1);
}

TEST_CASE("Loot screen rejects invalid states and animation indices",
          "[loot-native][F02865][menu-loot-terminal]") {
  World world;
  std::uint8_t step = 6;
  CHECK_THROWS_AS(loot::UpdateLootScreen(step, world), std::runtime_error);
  step = 3;
  world.runtime.inventory_step = 11;
  CHECK_THROWS_AS(loot::UpdateLootScreen(step, world), std::runtime_error);
  CHECK(world.releases == 0);
}
}  // namespace VS::tests::loot_terminal
