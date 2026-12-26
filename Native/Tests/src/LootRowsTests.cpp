#include <algorithm>
#include <array>
#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/ModuleData.hpp"
#include "Items/InventoryLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Loot/LootRows.hpp"
#include "Menu/Loot/LootRowsLive.hpp"
#include "Menu/Loot/LootScreen.hpp"
#include "Menu/Loot/LootStagingLive.hpp"
#include "Menu/Loot/Paging.hpp"
#include "Menu/LootTestItems.hpp"
#include "State/ScriptFlagsLive.hpp"
#include "State/StateFlags.hpp"

namespace {
namespace items = VS::Items;
namespace loot = VS::Menu::Loot;
namespace live = VS::Menu::Loot::Live;
namespace support = VS::tests::loot_support;
using support::Row;
using support::Take;
using Category = items::ItemCategory;
using Status = items::ItemsStatus;

class FakeCheck final : public loot::ClaimCheck {
 public:
  bool Fits(const loot::LootRow& row, const items::InventoryModel&) override {
    seen.push_back(row.item);
    return fits(row);
  }
  std::function<bool(const loot::LootRow&)> fits = [](const loot::LootRow&) {
    return true;
  };
  std::vector<items::ItemHandle> seen;
};

items::BattleLoot MixedRecord() {
  items::BattleLoot record;
  record.weapon = support::Weapon();
  record.weapon.header.difficulty_flags = 1;
  record.blade = {{2}, support::Blade(2)};
  record.armor[1] = {{3}, support::Armor()};
  record.misc[1] = {1, support::Misc(2)};
  record.misc[2] = {3, support::Misc(0, 324)};
  return record;
}

std::array<items::BattleLoot, 9> ArmorRecords() {
  std::array<items::BattleLoot, 9> records;
  for (std::size_t i = 0; i < records.size(); ++i) {
    for (std::size_t part = 0; part < 2; ++part) {
      records[i].armor[part] = {
          {1}, support::Armor(143 + static_cast<int>((i * 2 + part) % 16))};
    }
  }
  return records;
}

struct LiveRowsFixture {
  items::InventoryModel staged = support::Model();
  std::vector<loot::LootRow> rows =
      std::vector<loot::LootRow>(loot::LootRowCapacity(staged.Policy()));
  items::InventoryModel* previous_inventory = loot::stagedInventory;
  loot::LootRow* previous_rows = loot::lootList;
  std::size_t previous_capacity = loot::lootListCapacity;
  loot::LootCursor previous_cursor{loot::lootListCount, loot::lootListOffset,
                                   loot::selectedLoot};
  std::optional<items::InventoryModel> previous_ashley =
      std::move(items::LiveInventoryOwner());
  items::BattleLoot* previous_entry = VS::Menu::Framework::SessionLootEntry();
  std::uint8_t previous_difficulty = VS::State::stateFlags.difficulty;

  LiveRowsFixture() {
    live::ResetPaging();
    loot::stagedInventory = &staged;
    loot::lootList = rows.data();
    loot::lootListCapacity = rows.size();
    loot::lootListCount = 0;
    loot::lootListOffset = 0;
    loot::selectedLoot = 0;
    items::ReplaceLiveInventory(support::Model());
    VS::State::stateFlags.difficulty = 0;
  }
  ~LiveRowsFixture() {
    live::ResetPaging();
    loot::stagedInventory = previous_inventory;
    loot::lootList = previous_rows;
    loot::lootListCapacity = previous_capacity;
    loot::lootListCount = previous_cursor.count;
    loot::lootListOffset = previous_cursor.offset;
    loot::selectedLoot = previous_cursor.selected;
    items::LiveInventoryOwner() = std::move(previous_ashley);
    VS::Menu::Framework::SetSessionLootEntry(previous_entry);
    VS::State::stateFlags.difficulty = previous_difficulty;
  }
  LiveRowsFixture(const LiveRowsFixture&) = delete;
  LiveRowsFixture& operator=(const LiveRowsFixture&) = delete;
};

template <typename Entry>
bool IsBound(unsigned address, Entry entry) {
  return VS::Content::ResolveModuleAddress(VS::Content::ModuleSymbols(),
                                           "MENU/MENUB.PRG", address) ==
         reinterpret_cast<const void*>(entry);
}

void CheckLiveCountForwarding(loot::LootRow& row) {
  CHECK(live::CountContainedCategory(static_cast<int>(Category::kArmor),
                                     &row) == 1);
  CHECK(live::CountContainedCategory(static_cast<int>(Category::kManage),
                                     &row) == 0);
  CHECK(live::CountContainedCategory(8, &row) == 0);
  CHECK(live::CountContainedCategory(static_cast<int>(Category::kArmor),
                                     nullptr) == 0);
}
}  // namespace

TEST_CASE("Loot refresh checks only valid handles in the listed rows",
          "[loot-native][loot-rows][F02853]") {
  support::Staging staged;
  const auto blade = Take(staged.inventory.Add(support::Blade()));
  const auto gem = Take(staged.inventory.Add(support::Gem()));
  staged.rows[0] = Row(Category::kBlade, blade, 9);
  staged.rows[1] = Row(Category::kGem, gem, 9);
  staged.rows[2] = Row(Category::kMisc, blade, 9);
  staged.rows[3].state = 9;
  staged.view.cursor.count = 3;
  FakeCheck check;
  check.fits = [](const loot::LootRow& row) {
    return row.category != static_cast<std::uint8_t>(Category::kBlade);
  };
  loot::RefreshClaimableRows(staged.view, check);
  CHECK(check.seen == std::vector{blade, gem});
  CHECK(staged.rows[0].state == 0);
  CHECK(staged.rows[1].state == 1);
  CHECK(staged.rows[2].state == 0);
  CHECK(staged.rows[3].state == 9);
}

TEST_CASE("Loot refresh clamps the cursor after claims and across pages",
          "[loot-native][loot-rows][F02853]") {
  struct Case {
    loot::LootCursor before;
    loot::LootCursor after;
  };
  const auto test =
      GENERATE(Case{{0, 0, 0}, {0, 0, loot::kNoLootSelection}},
               Case{{5, 0, 6}, {5, 0, 4}}, Case{{5, 3, 1}, {5, 0, 4}},
               Case{{8, 0, 7}, {8, 0, 7}}, Case{{9, 0, 7}, {9, 1, 6}},
               Case{{20, 15, 3}, {20, 12, 6}}, Case{{20, 4, 7}, {20, 5, 6}},
               Case{{20, 30, 0}, {20, 12, 7}});
  support::Staging staged;
  const auto gem = Take(staged.inventory.Add(support::Gem()));
  std::ranges::fill(staged.rows, Row(Category::kGem, gem));
  staged.view.cursor = test.before;
  FakeCheck check;
  loot::RefreshClaimableRows(staged.view, check);
  CHECK(staged.view.cursor == test.after);
}

TEST_CASE("Loot row append refuses category mismatches and foreign owners",
          "[loot-native][loot-rows][F02854]") {
  support::Staging staged;
  const auto gem = Take(staged.inventory.Add(support::Gem()));
  auto foreign = support::Model();
  const auto other = Take(foreign.Add(support::Gem()));
  CHECK(loot::AppendLootRow(staged.view, Category::kGem, gem));
  CHECK_FALSE(loot::AppendLootRow(staged.view, Category::kArmor, gem));
  CHECK_FALSE(loot::AppendLootRow(staged.view, Category::kGem, other));
  CHECK(staged.view.cursor.count == 1);
  staged.view.cursor.count = staged.rows.size();
  const auto before = staged.rows;
  CHECK_FALSE(loot::AppendLootRow(staged.view, Category::kGem, gem));
  CHECK(staged.rows == before);
}

TEST_CASE("Loot row category counts include sparse assembled components",
          "[loot-native][loot-rows][F02855]") {
  auto inventory = support::Model();
  const auto weapon = Row(
      Category::kWeapon, Take(loot::StageWeapon(support::Weapon(), inventory)));
  const auto shield = Row(
      Category::kShield, Take(loot::StageShield(support::Shield(), inventory)));
  CHECK(loot::CountContainedCategory(Category::kWeapon, weapon, inventory)
            .count == 1);
  CHECK(
      loot::CountContainedCategory(Category::kBlade, weapon, inventory).count ==
      1);
  CHECK(
      loot::CountContainedCategory(Category::kGrip, weapon, inventory).count ==
      1);
  CHECK(loot::CountContainedCategory(Category::kGem, weapon, inventory).count ==
        2);
  CHECK(loot::CountContainedCategory(Category::kShield, weapon, inventory)
            .count == 0);
  CHECK(loot::CountContainedCategory(Category::kGem, shield, inventory).count ==
        2);
}

TEST_CASE("Loot counts refuse stale assemblies rather than reused slots",
          "[loot-native][loot-rows][F02855]") {
  auto inventory = support::Model();
  const auto handle = Take(loot::StageWeapon(support::Weapon(), inventory));
  const auto row = Row(Category::kWeapon, handle);
  support::Ok(inventory.Remove(handle));
  Take(loot::StageWeapon(support::Weapon(), inventory));
  CHECK(loot::CountContainedCategory(Category::kBlade, row, inventory).status ==
        Status::kSlotOutOfRange);
  CHECK(loot::CountContainedCategory(Category::kGem, row, inventory).status ==
        Status::kSlotOutOfRange);
}

TEST_CASE("Loot stages eligible native drops in source order",
          "[loot-native][loot-rows][F02857][F02858]") {
  support::Staging staged;
  FakeCheck check;
  check.fits = [](const loot::LootRow& row) {
    return row.category != static_cast<std::uint8_t>(Category::kArmor);
  };
  loot::StageDropRecord(MixedRecord(), 7, staged.view, check);
  CHECK(staged.view.cursor == loot::LootCursor{3, 0, 0});
  CHECK(staged.batch.drops ==
        std::vector<loot::StagedDrop>{{7, loot::DropSlot::kWeapon},
                                      {7, loot::DropSlot::kArmor1},
                                      {7, loot::DropSlot::kMisc, 1}});
  CHECK(staged.rows[1].state == 0);
  CHECK(staged.inventory.State().blades.size() == 1);
  CHECK(staged.inventory.State().misc.front().item == support::Misc(2));
  CHECK_FALSE(staged.batch.deferred);
}

TEST_CASE("Loot defers complete drops instead of partially filling the model",
          "[loot-native][loot-rows][F02858]") {
  auto policy = items::kCarriedPolicy;
  policy.capacities[static_cast<std::size_t>(items::InventoryTable::kGrip)] = 0;
  support::Staging staged(policy);
  FakeCheck check;
  loot::StageDropRecord(MixedRecord(), 0, staged.view, check);
  CHECK(staged.batch.deferred);
  CHECK(staged.inventory.State().weapons.empty());
  CHECK(staged.inventory.State().blades.empty());
  CHECK(staged.inventory.State().gems.empty());
  CHECK(staged.view.cursor.count == 2);
}

TEST_CASE("Loot stages no item when no row remains",
          "[loot-native][loot-rows][F02858]") {
  support::Staging staged;
  staged.view.cursor.count = staged.rows.size();
  const auto before = staged.inventory.State();
  FakeCheck check;
  loot::StageDropRecord(MixedRecord(), 0, staged.view, check);
  CHECK(staged.inventory.State() == before);
  CHECK(staged.batch.drops.empty());
  CHECK(staged.batch.deferred);
}

TEST_CASE("Loot rebuild replaces only staging and invalidates previous handles",
          "[loot-native][loot-rows][F02859]") {
  support::Staging staged;
  const auto old = Take(staged.inventory.Add(support::Misc()));
  staged.view.cursor = {5, 2, 3};
  staged.batch.deferred = true;
  const std::array records{MixedRecord()};
  auto target = support::Model();
  const auto held = Take(target.Add(support::Blade()));
  support::ClaimCheck check(target);
  loot::BuildStagedInventory(records, staged.view, check);
  CHECK_FALSE(staged.inventory.Check(old));
  CHECK(target.Check(held));
  CHECK(staged.view.cursor == loot::LootCursor{3, 0, 0});
  CHECK_FALSE(staged.batch.deferred);
  CHECK(staged.inventory.Check(staged.rows[2].item));
}

TEST_CASE(
    "Loot advancement clears the completed batch and keeps deferred drops",
    "[loot-native][loot-rows][F02859]") {
  auto records = ArmorRecords();
  support::Staging staged;
  FakeCheck check;
  loot::BuildStagedInventory(records, staged.view, check);
  REQUIRE(staged.batch.deferred);
  const auto old = staged.rows[0].item;
  REQUIRE(loot::AdvanceStagedInventory(records, staged.view, check));
  CHECK(staged.view.cursor == loot::LootCursor{2, 0, 0});
  CHECK(records[0].armor[0].header.difficulty_flags == 0);
  CHECK(records.back().armor[0].header.difficulty_flags == 1);
  CHECK_FALSE(staged.inventory.Check(old));
  CHECK_FALSE(staged.batch.deferred);
  const auto before = records;
  CHECK_FALSE(loot::AdvanceStagedInventory(records, staged.view, check));
  CHECK(records == before);
}

TEST_CASE("Deferred miscellaneous loot retains its source index beyond a byte",
          "[loot-native][loot-rows][native-item-drops]") {
  std::array<items::BattleLoot, 1> records;
  auto& slots = records.front().misc;
  slots.resize(258);
  slots[0] = {1, support::Misc(1)};
  slots[256] = {1, support::Misc(2)};
  slots[257] = {1, support::Misc(3)};
  support::Staging staged;
  staged.view.rows = staged.view.rows.first(2);
  FakeCheck check;
  loot::BuildStagedInventory(records, staged.view, check);
  REQUIRE(staged.batch.deferred);
  REQUIRE(loot::AdvanceStagedInventory(records, staged.view, check));
  CHECK(slots[256].difficulty_flags == 0);
  CHECK(slots[257].difficulty_flags == 1);
  REQUIRE(staged.view.cursor.count == 1);
  CHECK(staged.inventory.State().misc.front().item == support::Misc(3));
  CHECK_FALSE(staged.batch.deferred);
}

TEST_CASE("Loot difficulty and key rules keep their input semantics",
          "[loot-native][loot-rows][F02857][F02866]") {
  CHECK(loot::DropDifficultyMatch(3, 0) != 0);
  CHECK(loot::DropDifficultyMatch(2, 0) == 0);
  CHECK(loot::DropDifficultyMatch(2, 1) != 0);
  CHECK_FALSE(loot::ClaimedKeyFlag(457));
  CHECK(loot::ClaimedKeyFlag(458) == 896);
  CHECK(loot::ClaimedKeyFlag(467) == 905);
}

TEST_CASE("Live loot refresh borrows owners instead of copying live inventory",
          "[loot-native][loot-rows][live]") {
  LiveRowsFixture fixture;
  const auto held = Take(items::LiveInventory().Add(support::Misc(80)));
  const auto incoming = Take(fixture.staged.Add(support::Misc(5)));
  live::AppendLootRow(Category::kMisc, incoming);
  const auto before = items::LiveInventory().State();
  live::RefreshClaimableRows();
  live::RefreshClaimableRows();
  CHECK(fixture.rows[0].state == 1);
  CHECK(fixture.staged.Check(incoming));
  CHECK(items::LiveInventory().Check(held));
  CHECK(items::LiveInventory().State() == before);
  CHECK(loot::lootListCount == 1);
}

TEST_CASE("Live loot forwarding preserves handles and difficulty",
          "[loot-native][loot-rows][F02854][F02855][F02857]") {
  LiveRowsFixture fixture;
  VS::State::stateFlags.difficulty = 1;
  CHECK(live::IsDropAllowed(2) == 2);
  CHECK(live::IsDropAllowed(1) == 0);
  const auto armor = Take(fixture.staged.Add(support::Armor()));
  live::AppendLootRow(Category::kArmor, armor);
  CHECK(loot::lootListCount == 1);
  CHECK(fixture.rows[0] == Row(Category::kArmor, armor, 0));
  live::AppendLootRow(Category::kManage, armor);
  CHECK(loot::lootListCount == 1);
  CheckLiveCountForwarding(fixture.rows[0]);
}

TEST_CASE("Loot rows retain seven native module bindings",
          "[loot-native][loot-rows][F02853][F02854][F02855][F02857][F02858]"
          "[F02859][F02866]") {
  CHECK(IsBound(0x801080F0U, &live::RefreshClaimableRows));
  CHECK(IsBound(0x8010822CU, &live::AppendLootRow));
  CHECK(IsBound(0x80108264U, &live::CountContainedCategory));
  CHECK(IsBound(0x801086DCU, &live::IsDropAllowed));
  CHECK(IsBound(0x801086F4U, &live::StageDropRecord));
  CHECK(IsBound(0x801088D4U, &live::BuildStagedInventory));
  CHECK(IsBound(0x8010A24CU, &live::RecordClaimedKey));
}

TEST_CASE("Loot staging retains seven native module bindings",
          "[loot-native][loot-staging][F02846][F02847][F02848][F02849]"
          "[F02850][F02851][F02852]") {
  CHECK(IsBound(0x80107C54U, &live::StageBlade));
  CHECK(IsBound(0x80107CE8U, &live::StageGrip));
  CHECK(IsBound(0x80107D7CU, &live::StageGem));
  CHECK(IsBound(0x80107E10U, &live::StageWeapon));
  CHECK(IsBound(0x80107F1CU, &live::StageArmor));
  CHECK(IsBound(0x80107F9CU, &live::StageShield));
  CHECK(IsBound(0x8010808CU, &live::StageMiscItem));
}

TEST_CASE("Live chest staging resets native ownership on re-entry",
          "[loot-native][loot-rows][live]") {
  LiveRowsFixture fixture;
  items::BattleLoot chest;
  chest.misc[0] = {3, support::Misc(2)};
  chest.misc[1] = {3, support::Misc(1, 467)};
  VS::Menu::Framework::SetSessionLootEntry(&chest);
  live::BuildStagedInventory(nullptr);
  REQUIRE(loot::lootListCount == 2);
  const auto old = fixture.rows[0].item;
  live::ResetPaging();
  live::BuildStagedInventory(nullptr);
  CHECK_FALSE(fixture.staged.Check(old));
  CHECK(fixture.staged.Check(fixture.rows[0].item));
  CHECK(fixture.rows[1].state == 1);
  CHECK(live::AdvanceStagedInventory() == 0);
  CHECK(fixture.staged.State().misc.front().item == support::Misc(2));
}

TEST_CASE("Live key claims raise only the key's script flag",
          "[loot-native][loot-rows][F02866]") {
  constexpr auto kFlag = 458 + loot::kKeyItemFlagBase;
  const auto previous = VS::State::LiveScriptFlag(kFlag);
  VS::State::SetLiveScriptFlag(kFlag, 0);
  live::RecordClaimedKey(457);
  CHECK(VS::State::LiveScriptFlag(kFlag) == 0);
  live::RecordClaimedKey(458);
  CHECK(VS::State::LiveScriptFlag(kFlag) == 1);
  VS::State::SetLiveScriptFlag(kFlag, previous);
}
