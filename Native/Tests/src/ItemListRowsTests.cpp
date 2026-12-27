#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Battle/ActionCatalogLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/ModuleData.hpp"
#include "Items/Inventory.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/ItemRecords.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/ItemRows.hpp"
#include "Menu/Framework/ItemRowsLiveHost.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Inventory/Inventory.hpp"
#include "Menu/Inventory/ItemList.hpp"
#include "Menu/Inventory/ItemListRows.hpp"
#include "Menu/Inventory/ItemListRowsLive.hpp"
#include "Menu/InventorySortingLiveFixture.hpp"
#include "TestSupport/ActionRoot.hpp"
#include "TestSupport/Inventory.hpp"

namespace {
namespace inventory = VS::Menu::Inventory;
namespace framework = VS::Menu::Framework;
namespace items = VS::Items;
namespace support = VS::test_support;
using inventory::ItemRowsContext;
using inventory::ItemRowsRefusal;
using support::InventoryHandle;
using support::InventoryOk;
using support::InventoryValue;
using VS::Items::ItemCategory;
using Table = items::InventoryTable;

constexpr int kWeapon = 0;
constexpr int kBlade = 1;
constexpr int kGrip = 2;
constexpr int kShield = 3;
constexpr int kArmor = 4;
constexpr int kGem = 5;
constexpr int kMisc = 6;
constexpr int kManage = 7;
constexpr std::uint8_t kMiscAction = 0xE0;
constexpr std::uint8_t kLowAction = 105;
constexpr std::uint8_t kUpgradable = 106;
constexpr std::uint8_t kLastUpgradable = 133;
constexpr std::uint8_t kAboveUpgradable = 134;
constexpr std::uint16_t kFirstMisc = 323;
constexpr std::uint16_t kLastMisc = kFirstMisc + 133;
constexpr std::int32_t kRememberedRow = 3;
constexpr std::int32_t kSlidingRow = 22;
constexpr std::int16_t kTargetX = 77;
constexpr std::int16_t kSlidingX = 300;
constexpr std::uint32_t kFormattedType = 0x11;
constexpr std::int32_t kWrappedCursor = 58;

struct FormatCall {
  ItemCategory category;
  std::size_t slot;
  std::size_t row;
  friend bool operator==(const FormatCall&, const FormatCall&) = default;
};

class FakeRowsWorld final : public inventory::ItemRowsWorld {
 public:
  explicit FakeRowsWorld(std::size_t row_capacity = 256)
      : types(row_capacity) {}

  std::vector<FormatCall> formats;
  std::vector<std::uint32_t> types;
  std::vector<std::pair<std::size_t, std::int32_t>> actions;
  std::vector<std::uint32_t> unlocked;
  std::size_t writes = 0;
  std::size_t action_queries = 0;

  bool ActionUnlocked(std::uint32_t action) override {
    ++action_queries;
    return std::ranges::find(unlocked, action) != unlocked.end();
  }
  void FormatRow(ItemCategory category, std::size_t slot,
                 std::size_t row) override {
    formats.push_back({category, slot, row});
    types.at(row) = kFormattedType;
    ++writes;
  }
  void AddRowFlags(std::size_t row, std::uint32_t flags) override {
    types.at(row) |= flags;
    ++writes;
  }
  void StoreMiscAction(std::size_t row, std::int32_t action) override {
    actions.emplace_back(row, action);
    ++writes;
  }
};

inventory::ItemRowsInput Input(
    ItemCategory category, std::span<const std::uint16_t> order,
    const VS::Content::ActionCatalog* actions = nullptr,
    ItemRowsContext context = ItemRowsContext::kItemMenu) {
  return {.category = category,
          .context = context,
          .order = order,
          .capacity = order.size(),
          .actions = actions,
          .row_capacity = 256};
}

class FakeRestoreWorld final : public inventory::ItemRowsRestoreWorld {
 public:
  std::array<framework::MenuRow, framework::kRowCount> rows{};
  std::vector<std::uint8_t> memory = std::vector<std::uint8_t>(0xF2);
  std::uint8_t list_row = 16;
  std::uint8_t step = 1;
  int advances = 0;
  int row_calls = 0;
  int missing_row = -1;
  // The main pass call that rewrites the cursor, or -1.
  int rewrite_call = -1;
  std::size_t rewrite_index = 0;
  std::uint8_t rewrite_value = 0;

  std::uint8_t ListAnimationRow() override { return list_row; }
  void AdvanceListRows() override {
    ++advances;
    list_row = static_cast<std::uint8_t>(list_row + step);
  }
  framework::MenuRow* Row(std::int32_t index) override {
    ++row_calls;
    if (row_calls == rewrite_call) memory[rewrite_index] = rewrite_value;
    if (index == missing_row) return nullptr;
    return &rows[static_cast<std::size_t>(index)];
  }
  std::span<const std::uint8_t> CursorMemory() override { return memory; }
};

std::size_t CursorIndex(int category) {
  return static_cast<std::size_t>(category + inventory::kItemListCursorBase) *
         2;
}

items::InventoryModel FromState(
    items::InventoryState state,
    const items::InventoryPolicy& policy = items::kCarriedPolicy) {
  return InventoryValue(items::InventoryModel::FromState(
      support::InventoryCatalog(), policy, std::move(state)));
}

items::MiscItem Misc(std::uint32_t id = kFirstMisc, std::uint8_t count = 1) {
  return {.definition = support::ItemDefinition(id), .count = count};
}

items::InventoryModel AssembledItems() {
  items::InventoryState state;
  for (std::uint16_t slot = 0; slot < 3; ++slot) {
    state.blades.push_back({slot, support::InventoryBlade(1U + slot)});
    state.grips.push_back({slot, support::InventoryGrip(96U + slot)});
    state.armor.push_back({slot, support::InventoryArmor(143U + slot)});
    state.shields.push_back(
        {slot, {.base = support::InventoryArmor(127U + slot)}});
  }
  for (std::uint16_t slot = 0; slot < 4; ++slot) {
    state.gems.push_back({slot, support::InventoryGem(261U + slot)});
  }
  state.weapons = {
      {0,
       {.blade = 0,
        .grip = 0,
        .gems = {std::nullopt, 2, std::nullopt},
        .equipped = true}},
      {1, {.blade = 1, .grip = 1}},
  };
  state.shields[0].item.gems[1] = 1;
  state.shields[2].item.gems[2] = 0;
  state.shields[2].item.equipped = true;
  state.armor[0].item.worn_limb = 2;
  return FromState(std::move(state));
}

items::InventoryModel WideItems() {
  auto policy = items::kCarriedPolicy;
  policy.capacities.fill(300);
  items::InventoryState state;
  state.blades = {{257, support::InventoryBlade()}};
  state.grips = {{258, support::InventoryGrip()}};
  state.gems = {{0, support::InventoryGem()},
                {256, support::InventoryGem()},
                {298, support::InventoryGem()},
                {299, support::InventoryGem()}};
  state.weapons = {
      {299,
       {.blade = 257,
        .grip = 258,
        .gems = {std::nullopt, std::nullopt, 299},
        .equipped = true}},
  };
  state.shields = {
      {297,
       {.base = support::InventoryArmor(127),
        .gems = {256, std::nullopt, 298}}},
  };
  state.order.weapons = {299};
  state.order.shields = {297};
  state.order.blades = {257};
  state.order.grips = {258};
  state.order.gems = {299, 0, 256, 298};
  return FromState(std::move(state), policy);
}

// The refusal of a list, which must leave the world untouched.
std::optional<ItemRowsRefusal> Refusal(const inventory::ItemRowsInput& input,
                                       const items::InventoryModel& source) {
  FakeRowsWorld world(input.row_capacity);
  const auto rows = inventory::BuildItemRows(input, source, world);
  CHECK(world.writes == 0);
  CHECK(world.action_queries == 0);
  if (rows) return std::nullopt;
  return rows.error();
}
}  // namespace

TEST_CASE(
    "Inventory ParentWeaponIndex resolves native blade grip and gem parents",
    "[inventory-rows][F02593]") {
  const auto source = AssembledItems();
  CHECK(inventory::ParentWeaponIndex(kBlade, 0, source) == 1);
  CHECK(inventory::ParentWeaponIndex(kGrip, 1, source) == 2);
  CHECK(inventory::ParentWeaponIndex(kGem, 2, source) == 1);
  CHECK(inventory::ParentWeaponIndex(kGem, 0, source) == 0);
  CHECK(inventory::ParentWeaponIndex(kBlade, 2, source) == 0);
}

TEST_CASE("Inventory ParentWeaponIndex skips other categories without reads",
          "[inventory-rows][F02593]") {
  const auto source = support::EmptyInventory();
  for (const int category : {kWeapon, kShield, kArmor, kMisc, kManage, -1}) {
    CHECK(inventory::ParentWeaponIndex(category, 1000, source) == 0);
  }
  CHECK(inventory::ParentWeaponIndex(kBlade, 0, source) == std::nullopt);
  CHECK(inventory::ParentWeaponIndex(kBlade, 16, source) == std::nullopt);
  CHECK(inventory::ParentWeaponIndex(kGrip, -1, source) == std::nullopt);
  CHECK(inventory::ParentWeaponIndex(kGem, 48, source) == std::nullopt);
}

TEST_CASE(
    "Inventory ParentShieldIndex distinguishes shields weapons and loose gems",
    "[inventory-rows][F02594]") {
  const auto source = AssembledItems();
  CHECK(inventory::ParentShieldIndex(kGem, 0, source) == 3);
  CHECK(inventory::ParentShieldIndex(kGem, 1, source) == 1);
  CHECK(inventory::ParentShieldIndex(kGem, 2, source) == 0);
  CHECK(inventory::ParentShieldIndex(kGem, 3, source) == 0);
  CHECK(inventory::ParentShieldIndex(kBlade, 0, source) == 0);
  CHECK(inventory::ParentShieldIndex(kWeapon, 1000, source) == 0);
  CHECK(inventory::ParentShieldIndex(kGem, 4, source) == std::nullopt);
  CHECK(inventory::ParentShieldIndex(kGem, -1, source) == std::nullopt);
}

TEST_CASE(
    "Inventory parent tokens retain wide slots and sparse socket relations",
    "[inventory-rows][F02593][F02594]") {
  const auto source = WideItems();
  CHECK(inventory::ParentWeaponIndex(kBlade, 257, source) == 300);
  CHECK(inventory::ParentWeaponIndex(kGrip, 258, source) == 300);
  CHECK(inventory::ParentWeaponIndex(kGem, 299, source) == 300);
  CHECK(inventory::ParentWeaponIndex(kGem, 256, source) == 0);
  CHECK(inventory::ParentShieldIndex(kGem, 256, source) == 298);
  CHECK(inventory::ParentShieldIndex(kGem, 298, source) == 298);
  CHECK(inventory::ParentShieldIndex(kGem, 299, source) == 0);
  CHECK(inventory::ParentShieldIndex(kGem, 0, source) == 0);
}

TEST_CASE(
    "Inventory row sources refuse broken shared and duplicate parent graphs",
    "[inventory-rows][F02593][F02594][F02595]") {
  const auto source = AssembledItems();
  auto invalid = source.State();
  SECTION("shared blade") { invalid.weapons[1].item.blade = 0; }
  SECTION("missing grip") { invalid.grips.clear(); }
  SECTION("gem shared by a weapon and shield") {
    invalid.weapons[1].item.gems[0] = 0;
  }
  SECTION("duplicate shield sockets") { invalid.shields[2].item.gems[0] = 0; }
  SECTION("socket beyond its parent's capacity") {
    invalid.shields[0].item.base.gem_capacity = 1;
  }
  CHECK_FALSE(items::InventoryModel::FromState(
      support::InventoryCatalog(), source.Policy(), std::move(invalid)));
}

TEST_CASE(
    "Inventory row parents cannot be constructed from stale or foreign parts",
    "[inventory-rows][F02593][F02595]") {
  auto source = support::EmptyInventory();
  const auto stale = InventoryValue(source.Add(support::InventoryBlade()));
  InventoryOk(source.Remove(stale));
  const auto blade = InventoryValue(source.Add(support::InventoryBlade()));
  const auto grip = InventoryValue(source.Add(support::InventoryGrip()));
  auto other = support::EmptyInventory();
  const auto foreign = InventoryValue(other.Add(support::InventoryBlade()));
  const auto before = source.State();
  for (const auto invalid : std::array{stale, foreign}) {
    CHECK_FALSE(source.Parent(invalid));
    CHECK_FALSE(source.Assemble({.blade = invalid, .grip = grip}));
    CHECK(source.State() == before);
  }
  const auto weapon =
      InventoryValue(source.Assemble({.blade = blade, .grip = grip}));
  InventoryOk(source.SetEquipped(weapon, true));
  CHECK(inventory::ParentWeaponIndex(kBlade, blade.slot, source) == 1);
}

TEST_CASE("Inventory BuildItemRows formats the order until its first gap",
          "[inventory-rows][F02595]") {
  auto source = AssembledItems();
  InventoryOk(
      source.SetEquipped(InventoryHandle(source, Table::kWeapon, 1), true));
  const std::array<std::uint16_t, 4> order{2, 1, 0, 3};
  FakeRowsWorld world;
  const auto rows = inventory::BuildItemRows(
      Input(ItemCategory::kWeapon, order), source, world);
  REQUIRE(rows == 2);
  CHECK(world.formats ==
        std::vector<FormatCall>{{ItemCategory::kWeapon, 1, 0},
                                {ItemCategory::kWeapon, 0, 1}});
  CHECK(world.types[0] == (kFormattedType | inventory::kEquippedRowFlags));
  CHECK(world.types[1] == kFormattedType);
  CHECK(world.actions.empty());
}

TEST_CASE("Inventory BuildItemRows flags equipped and assembled parts",
          "[inventory-rows][F02595]") {
  const auto source = AssembledItems();
  const std::array<std::uint16_t, 3> three{1, 2, 3};
  for (const auto category : {ItemCategory::kBlade, ItemCategory::kGrip}) {
    FakeRowsWorld parts;
    REQUIRE(inventory::BuildItemRows(Input(category, three), source, parts) ==
            3);
    CHECK(parts.types[0] == (kFormattedType | inventory::kEquippedRowFlags));
    CHECK(parts.types[1] == (kFormattedType | inventory::kAssembledRowFlags));
    CHECK(parts.types[2] == kFormattedType);
  }
  FakeRowsWorld armor;
  REQUIRE(inventory::BuildItemRows(Input(ItemCategory::kArmor, three), source,
                                   armor) == 3);
  CHECK(armor.types[0] == (kFormattedType | inventory::kEquippedRowFlags));
  CHECK(armor.types[1] == kFormattedType);
}

TEST_CASE("Inventory BuildItemRows flags gems by their weapon or shield",
          "[inventory-rows][F02595]") {
  const auto source = AssembledItems();
  const std::array<std::uint16_t, 4> four{1, 2, 3, 4};
  FakeRowsWorld gems;
  REQUIRE(inventory::BuildItemRows(Input(ItemCategory::kGem, four), source,
                                   gems) == 4);
  CHECK(gems.types[0] == (kFormattedType | inventory::kEquippedRowFlags));
  CHECK(gems.types[1] == (kFormattedType | inventory::kAssembledRowFlags));
  CHECK(gems.types[2] == (kFormattedType | inventory::kEquippedRowFlags));
  CHECK(gems.types[3] == kFormattedType);
  const std::array<std::uint16_t, 3> three{1, 2, 3};
  FakeRowsWorld shields;
  REQUIRE(inventory::BuildItemRows(Input(ItemCategory::kShield, three), source,
                                   shields) == 3);
  CHECK(shields.types[2] == (kFormattedType | inventory::kEquippedRowFlags));
  CHECK(shields.types[0] == kFormattedType);
}

TEST_CASE(
    "Inventory rows follow wide display slots without compacting sparse "
    "sockets",
    "[inventory-rows][F02595]") {
  const auto source = WideItems();
  const auto order = items::Inventory::DisplayOrder(source, ItemCategory::kGem);
  FakeRowsWorld world;
  REQUIRE(inventory::BuildItemRows(Input(ItemCategory::kGem, order), source,
                                   world) == 4);
  CHECK(world.formats == std::vector<FormatCall>{{ItemCategory::kGem, 299, 0},
                                                 {ItemCategory::kGem, 0, 1},
                                                 {ItemCategory::kGem, 256, 2},
                                                 {ItemCategory::kGem, 298, 3}});
  CHECK(world.types[0] == (kFormattedType | inventory::kEquippedRowFlags));
  CHECK(world.types[1] == kFormattedType);
  CHECK(world.types[2] == (kFormattedType | inventory::kAssembledRowFlags));
  CHECK(world.types[3] == (kFormattedType | inventory::kAssembledRowFlags));
}

TEST_CASE("Inventory BuildItemRows steps item menu misc actions when unlocked",
          "[inventory-rows][F02595]") {
  auto source = support::EmptyInventory();
  auto actions = support::SyntheticActions().definitions;
  std::swap(actions.actions[224], actions.actions[kLowAction]);
  std::swap(actions.actions[225], actions.actions[kUpgradable]);
  std::swap(actions.actions[226], actions.actions[kLastUpgradable]);
  std::swap(actions.actions[227], actions.actions[kAboveUpgradable]);
  for (std::size_t slot = 0; slot < 4; ++slot) {
    InventoryValue(
        source.Add(Misc(static_cast<std::uint32_t>(kFirstMisc + slot))));
  }
  InventoryValue(source.Add(Misc(kLastMisc)));
  const std::array<std::uint16_t, 5> order{1, 2, 3, 4, 5};
  FakeRowsWorld world;
  world.unlocked = {kLowAction,      kUpgradable,          kUpgradable + 1U,
                    kLastUpgradable, kLastUpgradable + 1U, kLastUpgradable + 2U,
                    kAboveUpgradable};
  REQUIRE(inventory::BuildItemRows(Input(ItemCategory::kMisc, order, &actions),
                                   source, world) == 5);
  using Action = std::pair<std::size_t, std::int32_t>;
  CHECK(world.actions == std::vector<Action>{{0, kLowAction},
                                             {1, kUpgradable + 2},
                                             {2, kLastUpgradable + 3},
                                             {3, kAboveUpgradable},
                                             {4, 73}});
  CHECK(world.types[0] == kFormattedType);
}

TEST_CASE(
    "Item rows resolve a native-only consumable and action without byte "
    "aliases",
    "[inventory-rows][native-item-use]") {
  auto catalog = InventoryValue(VS::Content::ItemCatalog::Create(
      {{.id = "consumable.tonic",
        .kind = VS::Content::ItemKind::kConsumable,
        .use_action = "action.tonic"}}));
  auto source = InventoryValue(items::InventoryModel::Create(
      std::make_shared<const VS::Content::ItemCatalog>(std::move(catalog)),
      items::kCarriedPolicy));
  InventoryValue(source.Add(items::MiscItem{"consumable.tonic", 1}));
  auto actions = support::SyntheticActions().definitions;
  actions.native_actions.emplace_back().id = "action.tonic";
  FakeRowsWorld world;
  const std::array<std::uint16_t, 1> order{1};
  REQUIRE(inventory::BuildItemRows(Input(ItemCategory::kMisc, order, &actions),
                                   source, world) == 1);
  REQUIRE(world.actions.size() == 1);
  CHECK(world.actions.front().second == 256);
}

TEST_CASE("Inventory BuildItemRows loot lists skip the misc action map",
          "[inventory-rows][F02595]") {
  auto source = support::EmptyInventory();
  InventoryValue(source.Add(Misc(kFirstMisc)));
  const std::array<std::uint16_t, 2> order{1, 0};
  FakeRowsWorld world;
  auto input = Input(ItemCategory::kMisc, order, {}, ItemRowsContext::kLoot);
  input.misc_action_capacity = 0;
  REQUIRE(inventory::BuildItemRows(input, source, world) == 1);
  CHECK(world.actions.empty());
  CHECK(world.formats.size() == 1);
  CHECK(Refusal(Input(ItemCategory::kMisc, order), source) ==
        ItemRowsRefusal::kMiscItem);
}

TEST_CASE(
    "Inventory BuildItemRows respects capacity and refuses native manage "
    "entries",
    "[inventory-rows][F02595]") {
  const auto source = AssembledItems();
  const std::array<std::uint16_t, 4> order{1, 2, 65535, 0};
  auto input = Input(ItemCategory::kWeapon, order);
  input.capacity = 2;
  FakeRowsWorld world;
  REQUIRE(inventory::BuildItemRows(input, source, world) == 2);
  CHECK(world.formats.size() == 2);
  input.capacity = 0;
  FakeRowsWorld empty;
  REQUIRE(inventory::BuildItemRows(input, source, empty) == 0);
  CHECK(empty.writes == 0);
  const std::array<std::uint16_t, 3> manage{1, 255, 0};
  CHECK(Refusal(Input(ItemCategory::kManage, manage), source) ==
        ItemRowsRefusal::kSlot);
}

TEST_CASE("Inventory BuildItemRows refuses invalid lists before writing",
          "[inventory-rows][F02595]") {
  const auto source = AssembledItems();
  const auto refusal = [&](const inventory::ItemRowsInput& input) {
    return Refusal(input, source);
  };
  const std::array<std::uint16_t, 2> two{1, 2};
  auto past_order = Input(ItemCategory::kWeapon, two);
  past_order.capacity = 3;
  CHECK(refusal(past_order) == ItemRowsRefusal::kOrder);
  const std::array<std::uint16_t, 2> past_slot{
      1, static_cast<std::uint16_t>(source.Policy().Capacity(Table::kWeapon) +
                                    1U)};
  CHECK(refusal(Input(ItemCategory::kWeapon, past_slot)) ==
        ItemRowsRefusal::kSlot);
  const std::array<std::uint16_t, 2> empty_slot{1, 3};
  CHECK(refusal(Input(ItemCategory::kWeapon, empty_slot)) ==
        ItemRowsRefusal::kSlot);
  auto rows = Input(ItemCategory::kWeapon, two);
  rows.row_capacity = 1;
  CHECK(refusal(rows) == ItemRowsRefusal::kRows);
}

TEST_CASE(
    "Inventory stale display snapshots refuse before formatting any surviving "
    "row",
    "[inventory-rows][F02593][F02595]") {
  auto source = AssembledItems();
  const auto removed = InventoryHandle(source, Table::kBlade);
  const auto kept = InventoryHandle(source, Table::kBlade, 1);
  InventoryOk(source.SetOrder(Table::kBlade, std::array{kept, removed}));
  const auto order =
      items::Inventory::DisplayOrder(source, ItemCategory::kBlade);
  InventoryOk(source.Remove(InventoryHandle(source, Table::kWeapon)));
  CHECK_FALSE(source.Parent(removed));
  CHECK(inventory::ParentWeaponIndex(kBlade, removed.slot, source) ==
        std::nullopt);
  CHECK(Refusal(Input(ItemCategory::kBlade, order), source) ==
        ItemRowsRefusal::kSlot);
}

TEST_CASE("Inventory BuildItemRows refuses invalid misc lists before writing",
          "[inventory-rows][F02595]") {
  const std::array<std::uint16_t, 1> one{1};
  auto actions = support::SyntheticActions().definitions;
  for (const auto id : {kFirstMisc, kLastMisc}) {
    auto source = support::EmptyInventory();
    InventoryValue(source.Add(Misc(id)));
    CHECK(Refusal(Input(ItemCategory::kMisc, one), source) ==
          ItemRowsRefusal::kMiscItem);
  }
  auto source = support::EmptyInventory();
  InventoryValue(source.Add(Misc()));
  InventoryValue(source.Add(Misc(kFirstMisc + 1)));
  const std::array<std::uint16_t, 2> two{1, 2};
  actions.actions.at(225).id.clear();
  CHECK(Refusal(Input(ItemCategory::kMisc, two, &actions), source) ==
        ItemRowsRefusal::kMiscItem);
}

TEST_CASE(
    "Inventory misc rows use dynamic action and caller capacities above a byte",
    "[inventory-rows][F02595]") {
  auto policy = items::kCarriedPolicy;
  policy.capacities[static_cast<std::size_t>(Table::kMisc)] = 300;
  items::InventoryState state;
  for (std::uint16_t slot = 0; slot < 300; ++slot) {
    state.misc.push_back({slot, Misc()});
    state.order.misc.push_back(slot);
  }
  const auto source = FromState(std::move(state), policy);
  const auto order =
      items::Inventory::DisplayOrder(source, ItemCategory::kMisc);
  const auto actions = support::SyntheticActions().definitions;
  auto input = Input(ItemCategory::kMisc, order, &actions);
  input.row_capacity = 300;
  input.misc_action_capacity = 299;
  CHECK(Refusal(input, source) == ItemRowsRefusal::kMiscRows);
  input.misc_action_capacity = 300;
  input.row_capacity = 299;
  CHECK(Refusal(input, source) == ItemRowsRefusal::kRows);
  input.row_capacity = 300;
  FakeRowsWorld world(input.row_capacity);
  REQUIRE(inventory::BuildItemRows(input, source, world) == 300);
  CHECK(world.formats.back() == FormatCall{ItemCategory::kMisc, 299, 299});
  CHECK(world.actions.size() == 300);
  CHECK(world.actions.back() ==
        std::pair<std::size_t, std::int32_t>{299, kMiscAction});
}

TEST_CASE("Inventory BuildItemRows rebuilds identical rows on reentry",
          "[inventory-rows][F02595]") {
  const auto source = AssembledItems();
  const std::array<std::uint16_t, 2> order{1, 0};
  FakeRowsWorld world;
  REQUIRE(inventory::BuildItemRows(Input(ItemCategory::kGrip, order), source,
                                   world) == 1);
  const auto first = world.types[0];
  REQUIRE(inventory::BuildItemRows(Input(ItemCategory::kGrip, order), source,
                                   world) == 1);
  CHECK(world.types[0] == first);
  CHECK(first == (kFormattedType | inventory::kEquippedRowFlags));
  CHECK(world.formats.size() == 2);
}

TEST_CASE(
    "Inventory row reentry clears flags after unequipping and disassembly",
    "[inventory-rows][F02593][F02595]") {
  auto source = AssembledItems();
  const auto weapon = InventoryHandle(source, Table::kWeapon);
  const std::array<std::uint16_t, 1> order{1};
  FakeRowsWorld world;
  REQUIRE(inventory::BuildItemRows(Input(ItemCategory::kGrip, order), source,
                                   world) == 1);
  CHECK(world.types[0] == (kFormattedType | inventory::kEquippedRowFlags));
  InventoryOk(source.SetEquipped(weapon, false));
  REQUIRE(inventory::BuildItemRows(Input(ItemCategory::kGrip, order), source,
                                   world) == 1);
  CHECK(world.types[0] == (kFormattedType | inventory::kAssembledRowFlags));
  InventoryOk(source.Disassemble(weapon));
  REQUIRE(inventory::BuildItemRows(Input(ItemCategory::kGrip, order), source,
                                   world) == 1);
  CHECK(world.types[0] == kFormattedType);
  CHECK(inventory::ParentWeaponIndex(kGrip, 0, source) == 0);
}

TEST_CASE("Inventory RestoreItemRows finishes the list and reselects its row",
          "[inventory-rows][F02596]") {
  FakeRestoreWorld world;
  world.list_row = 13;
  world.memory[CursorIndex(kGem)] = kRememberedRow;
  auto& sliding = world.rows[kSlidingRow];
  sliding.state = framework::RowState::kSlideX;
  sliding.x = kSlidingX;
  sliding.target0 = kTargetX;
  world.rows[0].selected = 1;
  world.rows[30].selected = 1;
  world.rows[31].state = framework::RowState::kSlideY;
  REQUIRE(inventory::RestoreItemRows(world, kGem).has_value());
  CHECK(world.advances == 3);
  CHECK(sliding.state == framework::RowState::kIdle);
  CHECK(sliding.x == kTargetX);
  CHECK(world.rows[31].state == framework::RowState::kSlideY);
  CHECK(world.rows[0].selected == 1);
  for (int row = inventory::kFirstItemListRow; row < framework::kNoRow; ++row) {
    CHECK(world.rows[static_cast<std::size_t>(row)].selected ==
          (row == inventory::kFirstItemListRow + kRememberedRow ? 1 : 0));
  }
}

TEST_CASE("Inventory RestoreItemRows rereads the cursor for every row",
          "[inventory-rows][F02596]") {
  FakeRestoreWorld world;
  world.memory[CursorIndex(kWeapon)] = 1;
  // The 20 checks precede the main pass; its sixth row rewrites the cursor.
  world.rewrite_call = 26;
  world.rewrite_index = CursorIndex(kWeapon);
  world.rewrite_value = 9;
  REQUIRE(inventory::RestoreItemRows(world, kWeapon).has_value());
  CHECK(world.rows[21].selected == 1);
  CHECK(world.rows[29].selected == 1);
  CHECK(world.advances == 0);
}

TEST_CASE("Inventory RestoreItemRows wraps the cursor offset in 32 bits",
          "[inventory-rows][F02596]") {
  FakeRestoreWorld world;
  world.memory[kWrappedCursor] = kRememberedRow;
  REQUIRE(inventory::RestoreItemRows(world,
                                     std::numeric_limits<std::int32_t>::max())
              .has_value());
  CHECK(world.rows[inventory::kFirstItemListRow + kRememberedRow].selected ==
        1);
}

TEST_CASE("Inventory RestoreItemRows refuses stalls missing rows and cursors",
          "[inventory-rows][F02596]") {
  const auto untouched = [](const FakeRestoreWorld& world) {
    return std::ranges::all_of(world.rows, [](const framework::MenuRow& row) {
      return row.selected == 0;
    });
  };
  for (const int category : {-31, 200}) {
    FakeRestoreWorld world;
    CHECK(inventory::RestoreItemRows(world, category).error() ==
          ItemRowsRefusal::kCursorMemory);
    CHECK(untouched(world));
  }
  FakeRestoreWorld stalled;
  stalled.list_row = 4;
  stalled.step = 0;
  CHECK(inventory::RestoreItemRows(stalled, kWeapon).error() ==
        ItemRowsRefusal::kStalled);
  CHECK(stalled.advances == 1);
  FakeRestoreWorld missing;
  missing.list_row = 4;
  missing.missing_row = 39;
  CHECK(inventory::RestoreItemRows(missing, kWeapon).error() ==
        ItemRowsRefusal::kRow);
  CHECK(missing.advances == 0);
  CHECK(untouched(missing));
}

namespace {
constexpr std::size_t kCallerRows = 64;

items::InventoryModel NamedInventory(const items::InventoryModel& source) {
  const auto definitions = source.Items().Definitions();
  std::vector<VS::Content::ItemDefinition> named(definitions.begin(),
                                                 definitions.end());
  for (auto& item : named) {
    item.name = "text." + item.id;
    item.help = item.name + ".help";
  }
  const auto catalog = std::make_shared<const VS::Content::ItemCatalog>(
      InventoryValue(VS::Content::ItemCatalog::Create(std::move(named))));
  return InventoryValue(items::InventoryModel::FromState(
      catalog, source.Policy(), source.State()));
}

struct ListedRow {
  std::string_view name;
  std::string_view help;
  std::uint32_t type = 0;
  friend bool operator==(const ListedRow&, const ListedRow&) = default;
};

struct RowsLiveFixture : inventory::sorting_test::LiveFixture,
                         inventory::ItemRowsWorld {
  support::ActionRoot actions;
  std::vector<std::int32_t> saved_actions = inventory::miscActions;
  std::vector<ListedRow> rows;

  explicit RowsLiveFixture(
      items::InventoryModel source = support::EmptyInventory(),
      std::size_t row_capacity = kCallerRows)
      : inventory::sorting_test::LiveFixture(NamedInventory(source)),
        rows(row_capacity) {
    inventory::miscActions.clear();
  }
  ~RowsLiveFixture() override {
    inventory::miscActions = std::move(saved_actions);
  }
  RowsLiveFixture(const RowsLiveFixture&) = delete;
  RowsLiveFixture& operator=(const RowsLiveFixture&) = delete;
  RowsLiveFixture(RowsLiveFixture&&) = delete;
  RowsLiveFixture& operator=(RowsLiveFixture&&) = delete;

  bool ActionUnlocked(std::uint32_t action) override {
    return VS::Battle::LiveActionUnlocked(static_cast<int>(action));
  }
  void FormatRow(ItemCategory category, std::size_t slot,
                 std::size_t row) override {
    const auto& owner = items::LiveInventory();
    const auto item = items::Inventory::ItemOccupancyId(category, slot, owner);
    REQUIRE(item);
    const auto label = InventoryValue(framework::StandaloneRow(owner, *item));
    REQUIRE(label);
    rows.at(row) = {label->name, label->help, label->row_type};
  }
  void AddRowFlags(std::size_t row, std::uint32_t flags) override {
    rows.at(row).type |= flags;
  }
  void StoreMiscAction(std::size_t row, std::int32_t action) override {
    inventory::miscActions.at(row) = action;
  }
  std::expected<std::int32_t, ItemRowsRefusal> Build(
      ItemCategory category,
      ItemRowsContext context = ItemRowsContext::kItemMenu) {
    const auto& owner = items::LiveInventory();
    const auto order = inventory::CategoryOrder(category);
    if (context == ItemRowsContext::kItemMenu) {
      inventory::miscActions.resize(owner.Policy().Capacity(Table::kMisc));
    }
    auto input =
        Input(category, order, VS::Battle::LiveActionCatalog(), context);
    input.row_capacity = rows.size();
    input.misc_action_capacity = inventory::miscActions.size();
    return inventory::BuildItemRows(input, owner, *this);
  }
};
}  // namespace

TEST_CASE(
    "Inventory live parent links keep wide native slots and refuse missing "
    "items",
    "[inventory-rows-live][F02593][F02594]") {
  const inventory::sorting_test::LiveFixture fixture(WideItems());
  CHECK(inventory::LiveParentWeaponIndex(kBlade, 257) == 300);
  CHECK(inventory::LiveParentWeaponIndex(kGem, 256) == 0);
  CHECK(inventory::LiveParentShieldIndex(kGem, 256) == 298);
  const auto before = inventory::ItemListRowsLiveRefusalCount();
  CHECK(inventory::LiveParentWeaponIndex(kBlade, 0) == 0);
  CHECK(inventory::LiveParentWeaponIndex(kBlade, 300) == 0);
  CHECK(inventory::LiveParentShieldIndex(kGem, -1) == 0);
  CHECK(inventory::ItemListRowsLiveRefusalCount() == before + 3);
}

TEST_CASE("Inventory rows registry binds the MENU3 and MENUB addresses",
          "[inventory-rows-live][F02593][F02594][F02595][F02596]") {
  struct Entry {
    const char* module;
    unsigned address;
    const void* target;
  };
  // Both overlays use the typed row builder, not the registered byte ABI.
  const std::array entries = {
      Entry{"MENU/MENU3.PRG", 0x80104EC0,
            reinterpret_cast<const void*>(&inventory::LiveParentWeaponIndex)},
      Entry{"MENU/MENUB.PRG", 0x80104FB4,
            reinterpret_cast<const void*>(&inventory::LiveParentWeaponIndex)},
      Entry{"MENU/MENU3.PRG", 0x80104F50,
            reinterpret_cast<const void*>(&inventory::LiveParentShieldIndex)},
      Entry{"MENU/MENUB.PRG", 0x80105044,
            reinterpret_cast<const void*>(&inventory::LiveParentShieldIndex)},
      Entry{"MENU/MENU3.PRG", 0x80104F94, nullptr},
      Entry{"MENU/MENUB.PRG", 0x80105088, nullptr},
      Entry{"MENU/MENU3.PRG", 0x80105314,
            reinterpret_cast<const void*>(&inventory::LiveRestoreItemRows)},
      Entry{"MENU/MENUB.PRG", 0x8010537C,
            reinterpret_cast<const void*>(&inventory::LiveRestoreItemRows)},
  };
  const auto symbols = VS::Content::ModuleSymbols();
  for (const Entry& entry : entries) {
    CAPTURE(entry.module, entry.address);
    CHECK(VS::Content::ResolveModuleAddress(symbols, entry.module,
                                            entry.address) == entry.target);
  }
}

TEST_CASE("Inventory live rows fill the caller heap block and misc actions",
          "[inventory-rows-live][F02595]") {
  RowsLiveFixture fixture;
  auto& source = items::LiveInventory();
  const auto first = Misc(kFirstMisc, 1);
  const auto second = Misc(kFirstMisc + 1, 2);
  InventoryValue(source.Add(first));
  InventoryValue(source.Add(second));
  inventory::SetCategoryOrder(ItemCategory::kMisc,
                              std::array<std::uint16_t, 2>{2, 1});
  REQUIRE(fixture.Build(ItemCategory::kMisc) == 2);
  CHECK(fixture.rows[0] == ListedRow{"text.consumable.item-324",
                                     "text.consumable.item-324.help",
                                     framework::StackRowType(second.count)});
  CHECK(fixture.rows[1] == ListedRow{"text.consumable.item-323",
                                     "text.consumable.item-323.help",
                                     framework::StackRowType(first.count)});
  const auto ref = source.Items().Find(second.definition);
  REQUIRE(ref);
  CHECK(fixture.rows[0].name.data() == source.Items().Get(*ref)->name.data());
  CHECK(fixture.rows[0].help.data() == source.Items().Get(*ref)->help.data());
  CHECK(inventory::miscActions[0] == 225);
  CHECK(inventory::miscActions[1] == 224);
  CHECK(inventory::miscActions.size() ==
        source.Policy().Capacity(Table::kMisc));
}

TEST_CASE("Inventory live loot rows leave the misc actions alone",
          "[inventory-rows-live][F02595]") {
  RowsLiveFixture fixture;
  auto& source = items::LiveInventory();
  const auto item = InventoryValue(source.Add(Misc(kFirstMisc)));
  InventoryOk(source.SetOrder(Table::kMisc, std::array{item}));
  inventory::miscActions.assign(source.Policy().Capacity(Table::kMisc), 0x55);
  REQUIRE(fixture.Build(ItemCategory::kMisc, ItemRowsContext::kLoot) == 1);
  CHECK(std::ranges::all_of(inventory::miscActions,
                            [](auto value) { return value == 0x55; }));
  CHECK(fixture.rows[0].name == "text.consumable.item-323");
  CHECK(fixture.rows[0].help == "text.consumable.item-323.help");
  const auto written = fixture.rows;
  VS::Content::DataStore::ScopedOverride absent;
  CHECK(fixture.Build(ItemCategory::kMisc) ==
        std::unexpected(ItemRowsRefusal::kMiscItem));
  CHECK(fixture.rows == written);
  CHECK(std::ranges::all_of(inventory::miscActions,
                            [](auto value) { return value == 0x55; }));
}

TEST_CASE(
    "Inventory live rows fill 64 misc and 48 gem rows in the caller block",
    "[inventory-rows-live][F02595]") {
  items::InventoryState state;
  for (std::uint16_t slot = 0;
       slot < items::kCarriedPolicy.Capacity(Table::kMisc); ++slot) {
    state.misc.push_back({slot, Misc()});
    state.order.misc.push_back(slot);
  }
  for (std::uint16_t slot = 0;
       slot < items::kCarriedPolicy.Capacity(Table::kGem); ++slot) {
    state.gems.push_back({slot, support::InventoryGem()});
    state.order.gems.push_back(slot);
  }
  RowsLiveFixture fixture(FromState(std::move(state)));
  REQUIRE(fixture.Build(ItemCategory::kMisc) == static_cast<int>(kCallerRows));
  const ListedRow misc{"text.consumable.item-323",
                       "text.consumable.item-323.help",
                       framework::StackRowType(1)};
  CHECK(std::ranges::all_of(fixture.rows,
                            [&](const auto& row) { return row == misc; }));
  const auto gems = items::kCarriedPolicy.Capacity(Table::kGem);
  REQUIRE(fixture.Build(ItemCategory::kGem) == gems);
  CHECK(fixture.rows[gems - 1] == ListedRow{"text.gem.item-261",
                                            "text.gem.item-261.help",
                                            framework::kGemRowType});
  CHECK(fixture.rows[gems] == misc);
}

TEST_CASE(
    "Inventory live row buffers and actions expand with a wide native policy",
    "[inventory-rows-live][F02595]") {
  auto policy = items::kCarriedPolicy;
  policy.capacities[static_cast<std::size_t>(Table::kMisc)] = 300;
  items::InventoryState state;
  for (std::uint16_t slot = 0; slot < 300; ++slot) {
    state.misc.push_back({slot, Misc(kFirstMisc, 2)});
    state.order.misc.push_back(slot);
  }
  RowsLiveFixture fixture(FromState(std::move(state), policy), 300);
  REQUIRE(fixture.Build(ItemCategory::kMisc) == 300);
  REQUIRE(inventory::miscActions.size() == 300);
  CHECK(inventory::miscActions.back() == kMiscAction);
  CHECK(fixture.rows.back() == ListedRow{"text.consumable.item-323",
                                         "text.consumable.item-323.help",
                                         framework::StackRowType(2)});
}

TEST_CASE(
    "Inventory live row reentry uses the replacement owner and its action "
    "capacity",
    "[inventory-rows-live][F02595]") {
  auto policy = items::kCarriedPolicy;
  policy.capacities[static_cast<std::size_t>(Table::kMisc)] = 300;
  items::InventoryState state;
  state.misc = {{299, Misc()}};
  state.order.misc = {299};
  RowsLiveFixture fixture(FromState(std::move(state), policy));
  const auto previous =
      InventoryHandle(items::LiveInventory(), Table::kMisc, 299);
  REQUIRE(fixture.Build(ItemCategory::kMisc) == 1);
  CHECK(fixture.rows.front().name == "text.consumable.item-323");
  CHECK(inventory::miscActions.size() == 300);
  auto replacement = support::EmptyInventory();
  const auto misc = Misc(kFirstMisc + 1, 3);
  const auto item = InventoryValue(replacement.Add(misc));
  InventoryOk(replacement.SetOrder(Table::kMisc, std::array{item}));
  items::ReplaceLiveInventory(NamedInventory(replacement));
  REQUIRE(fixture.Build(ItemCategory::kMisc) == 1);
  CHECK(inventory::miscActions.size() ==
        items::kCarriedPolicy.Capacity(Table::kMisc));
  CHECK(inventory::miscActions[0] == 225);
  CHECK(fixture.rows.front() == ListedRow{"text.consumable.item-324",
                                          "text.consumable.item-324.help",
                                          framework::StackRowType(misc.count)});
  CHECK_FALSE(items::LiveInventory().Check(previous));
  CHECK_FALSE(framework::StandaloneRow(items::LiveInventory(), previous));
}

TEST_CASE(
    "Inventory live row capacity refusal preserves every caller buffer and "
    "action",
    "[inventory-rows-live][F02595]") {
  auto source = support::EmptyInventory();
  const auto first = InventoryValue(source.Add(Misc()));
  const auto second = InventoryValue(source.Add(Misc(kFirstMisc + 1)));
  InventoryOk(source.SetOrder(Table::kMisc, std::array{first, second}));
  RowsLiveFixture fixture(std::move(source), 1);
  fixture.rows.front() = {"text.previous", "text.previous.help", 0x5A};
  const auto before = fixture.rows;
  inventory::miscActions.assign(
      items::LiveInventory().Policy().Capacity(Table::kMisc), 0x55);
  const auto actions = inventory::miscActions;
  CHECK(fixture.Build(ItemCategory::kMisc) ==
        std::unexpected(ItemRowsRefusal::kRows));
  CHECK(fixture.rows == before);
  CHECK(inventory::miscActions == actions);
}

TEST_CASE("Inventory live rows refuse row buffers outside the live heap",
          "[inventory-rows-live][F02595]") {
  RowsLiveFixture fixture(support::EmptyInventory(), 0);
  auto& source = items::LiveInventory();
  const auto gem = InventoryValue(source.Add(support::InventoryGem()));
  InventoryOk(source.SetOrder(Table::kGem, std::array{gem}));
  CHECK(fixture.Build(ItemCategory::kGem) ==
        std::unexpected(ItemRowsRefusal::kRows));
  CHECK(fixture.rows.empty());
  framework::LiveItemRowsHost host(source);
  const auto row = InventoryValue(host.DetailRow(gem));
  CHECK(row.View().name_id == "text.gem.item-261");
  CHECK(row.View().help_id == "text.gem.item-261.help");
  InventoryOk(source.Remove(gem));
  CHECK_FALSE(host.DetailRow(gem));
}

TEST_CASE("Inventory live rows refuse categories without an order table",
          "[inventory-rows-live][F02595]") {
  RowsLiveFixture fixture;
  const std::array<std::uint16_t, 1> order{1};
  const auto before = fixture.rows;
  CHECK(inventory::BuildItemRows(Input(ItemCategory::kManage, order),
                                 items::LiveInventory(), fixture) ==
        std::unexpected(ItemRowsRefusal::kSlot));
  for (auto invalid : {8U, 255U}) {
    REQUIRE_THROWS_AS(
        inventory::CategoryOrder(static_cast<ItemCategory>(invalid)),
        std::invalid_argument);
  }
  CHECK(fixture.Build(ItemCategory::kWeapon) == 0);
  CHECK(fixture.rows == before);
}

TEST_CASE("Inventory native row ordering and flags survive reload and reentry",
          "[inventory-rows-live][inventory-rows-reload][F02595]") {
  RowsLiveFixture fixture(WideItems());
  const auto weapon =
      InventoryHandle(items::LiveInventory(), Table::kWeapon, 299);
  const auto order = inventory::CategoryOrder(ItemCategory::kGem);
  REQUIRE(fixture.Build(ItemCategory::kGem) == 4);
  const auto rows = fixture.rows;
  CHECK(rows[0].type ==
        (framework::kGemRowType | inventory::kEquippedRowFlags));
  CHECK(rows[1].type == framework::kGemRowType);
  CHECK(rows[2].type ==
        (framework::kGemRowType | inventory::kAssembledRowFlags));
  for (const auto program : std::array{framework::MenuProgram::kMenu3,
                                       framework::MenuProgram::kMenuB,
                                       framework::MenuProgram::kMainMenu}) {
    framework::EndProgramState(program);
    REQUIRE(fixture.Build(ItemCategory::kGem) == 4);
    CHECK(fixture.rows == rows);
    CHECK(inventory::CategoryOrder(ItemCategory::kGem) == order);
    CHECK(items::LiveInventory().Check(weapon));
  }
  inventory::SetCategoryOrder(ItemCategory::kGem,
                              std::array<std::uint16_t, 4>{257, 300, 1, 299});
  REQUIRE(fixture.Build(ItemCategory::kGem) == 4);
  CHECK(std::ranges::equal(std::span(fixture.rows).first(4),
                           std::array{rows[2], rows[0], rows[1], rows[3]}));
}

TEST_CASE("Inventory live restore settles the live menu rows",
          "[inventory-rows-live][F02596]") {
  std::array<VS::Menu::Framework::MenuRow, framework::kRowCount> rows{};
  const auto saved_rows = VS::Menu::Framework::SessionWorkspace().rows;
  const auto saved_list_row =
      VS::Menu::Framework::SessionState().main_menu.items_list_row;
  const auto memory = framework::LiveMenuCursorMemory();
  const auto saved_cursor = memory[CursorIndex(kArmor)];
  rows[kSlidingRow].state = framework::RowState::kSlideX;
  rows[kSlidingRow].target0 = kTargetX;
  VS::Menu::Framework::SessionWorkspace().rows = rows;
  VS::Menu::Framework::SessionState().main_menu.items_list_row = 16;
  memory[CursorIndex(kArmor)] = kRememberedRow;
  inventory::LiveRestoreItemRows(kArmor);
  CHECK(rows[kSlidingRow].state == framework::RowState::kIdle);
  CHECK(rows[kSlidingRow].x == kTargetX);
  CHECK(rows[inventory::kFirstItemListRow + kRememberedRow].selected == 1);
  VS::Menu::Framework::SessionWorkspace().rows = {};
  const auto before = inventory::ItemListRowsLiveRefusalCount();
  inventory::LiveRestoreItemRows(kArmor);
  CHECK(inventory::ItemListRowsLiveRefusalCount() == before + 1);
  VS::Menu::Framework::SessionWorkspace().rows = saved_rows;
  VS::Menu::Framework::SessionState().main_menu.items_list_row = saved_list_row;
  memory[CursorIndex(kArmor)] = saved_cursor;
}
