#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Items/InventoryLive.hpp"
#include "Menu/CommandTextFixture.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Inventory/InventoryTerminalLive.hpp"
#include "Menu/Loot/LootPolicies.hpp"
#include "Menu/Loot/LootPoliciesLive.hpp"
#include "Menu/Loot/LootScreen.hpp"
#include "Menu/LootTestItems.hpp"
#include "Render/GameFontLive.hpp"
#include "TestSupport/CompactFontFixture.hpp"

namespace {
namespace items = VS::Items;
namespace loot = VS::Menu::Loot;
namespace framework = VS::Menu::Framework;
namespace live = VS::Menu::Loot::Live;
namespace support = VS::tests::loot_support;
using support::Row;
using support::Take;
using Category = items::ItemCategory;
using Status = items::ItemsStatus;
using framework::MenuRow;
using framework::RowPlacement;
using framework::RowState;

struct Drawn {
  std::string what;
  std::uint32_t color{};
  std::uint32_t xy{};
};

class CapacityHost final : public loot::CapacityHost {
 public:
  void DrawLabel(loot::CapacityLabel, std::uint32_t xy) override {
    ++titles;
    title_position = xy;
  }
  void DrawColoredLabel(loot::CapacityLabel label, std::uint8_t category,
                        std::uint32_t xy, std::uint32_t color) override {
    drawn.push_back({LabelKey(label, category), color, xy});
  }
  std::int32_t CountItems(std::uint8_t category) override {
    return counts.at(category);
  }
  std::int32_t CountContained(std::uint8_t category,
                              const loot::LootRow&) override {
    return contained.at(category);
  }
  void DrawInteger(std::int32_t value, std::uint32_t xy,
                   std::uint32_t color) override {
    drawn.push_back({std::to_string(value), color, xy});
  }
  void DrawButtonBackground(std::int32_t x, std::int32_t y, std::int32_t w,
                            std::int32_t h) override {
    backgrounds.push_back({x, y, w, h});
  }
  void DrawButton(framework::ButtonIcon button, std::int32_t,
                  std::int32_t) override {
    buttons.push_back(button);
  }
  const Drawn& Entry(const std::string& text) const {
    for (const auto& entry : drawn) {
      if (entry.what == text) return entry;
    }
    throw std::logic_error("missing capacity panel text");
  }
  std::uint32_t Color(const std::string& text) const {
    return Entry(text).color;
  }
  const Drawn& Label(loot::CapacityLabel label,
                     std::uint8_t category = 0) const {
    return Entry(LabelKey(label, category));
  }
  std::array<std::int32_t, 7> counts{};
  std::array<std::int32_t, 7> contained{};
  std::vector<Drawn> drawn;
  std::vector<framework::ButtonIcon> buttons;
  std::vector<std::array<std::int32_t, 4>> backgrounds;
  std::uint32_t title_position = 0;
  int titles = 0;

 private:
  static std::string LabelKey(loot::CapacityLabel label,
                              std::uint8_t category) {
    return std::to_string(static_cast<int>(label)) + ":" +
           std::to_string(category);
  }
};

void CheckCapacityColors(const CapacityHost& host, bool selected_preview) {
  CHECK(host.Label(loot::CapacityLabel::kCategory).color == 0x808080);
  CHECK(host.Label(loot::CapacityLabel::kCategory, 6).color ==
        (selected_preview ? 0x404040 : 0x808080));
  CHECK(host.Color("7") == (selected_preview ? 0x404040 : 0x804020));
  CHECK(host.Label(loot::CapacityLabel::kGet).color == 0x808080);
  CHECK(host.Label(loot::CapacityLabel::kAll).color ==
        (selected_preview ? 0x404040 : 0x808080));
  CHECK(host.Label(loot::CapacityLabel::kEnd).color == 0x808080);
}

void CheckCapacityLayout(const CapacityHost& host) {
  CHECK(host.title_position == framework::PackXy(186, 12));
  CHECK(host.Label(loot::CapacityLabel::kCategory, 2).xy ==
        framework::PackXy(202, 48));
  CHECK(host.Entry("16").xy == framework::PackXy(306, 36));
  CHECK(host.backgrounds == std::vector<std::array<std::int32_t, 4>>{
                                {194, 112, 112, 10}, {194, 128, 64, 10}});
  CHECK(host.buttons == std::vector{framework::ButtonIcon::kCircle,
                                    framework::ButtonIcon::kSquare,
                                    framework::ButtonIcon::kCross});
}

class RowsHost final : public loot::LootRowsHost {
 public:
  MenuRow& Row(int row) override { return rows.at(row); }
  MenuRow& SetRow(const RowPlacement& placement,
                  std::span<const std::uint8_t> text) override {
    placements.push_back(placement);
    texts.emplace_back(text.begin(), text.end());
    auto& row = rows.at(placement.row);
    row = {};
    row.state = RowState::kIdle;
    row.x = static_cast<std::int16_t>(placement.x);
    return row;
  }
  MenuRow* SetItemRow(const RowPlacement& placement,
                      const VS::Content::ItemDefinition& item) override {
    names.push_back(item.id);
    return &SetRow(placement, {});
  }
  std::array<MenuRow, 40> rows{};
  std::vector<RowPlacement> placements;
  std::vector<std::vector<std::uint8_t>> texts;
  std::vector<std::string> names;
};

void CheckDecoratedLootRows(const RowsHost& host) {
  CHECK(host.rows[32].row_icon == 4);
  CHECK(host.rows[32].material == 3);
  CHECK(host.rows[33].row_icon == 12);
  CHECK(host.rows[33].background_width == 0x18);
  CHECK(host.rows[34].count == 5);
  CHECK(host.rows[34].font_color == 1);
}

void CheckScrollingLootMotion(const RowsHost& host, const loot::LootRow& row) {
  CHECK(host.rows[32].gradient_state == 7);
  CHECK(host.rows[32].x == 24 - 96);
  CHECK(row.slide_step == 3);
  CHECK(host.rows[33].x == 24 + 14);
  CHECK(host.rows[34].unselectable == 1);
}

class DescriptionHost final : public loot::DescriptionHost {
 public:
  void ShowEquipmentDescription(items::ItemHandle item,
                                const items::InventoryModel& model) override {
    seen_item = item;
    seen_model = &model;
    if (observe) observe();
    shown.assign(text.begin(), text.end());
  }
  void ShowItemHelp(std::string_view id) override {
    if (observe) observe();
    help = id;
  }
  std::string help;
  const items::InventoryModel* seen_model = nullptr;
  std::optional<items::ItemHandle> seen_item;
  std::array<std::uint8_t, 3> text{1, 2, 3};
  std::vector<std::uint8_t> shown;
  std::function<void()> observe;
};

class PromptHost final : public loot::PromptHost {
 public:
  std::optional<loot::PromptText> refused;
  MenuRow* SetRow(const RowPlacement& placement,
                  loot::PromptText text) override {
    if (refused == text) return nullptr;
    set_rows.push_back(placement.row);
    set_texts.push_back(text);
    return &rows.at(placement.row);
  }
  MenuRow& Row(int row) override { return rows.at(row); }
  void InitInformationTextBox() override { calls.emplace_back("textbox"); }
  void InitInformationBox() override { calls.emplace_back("infobox"); }
  bool ShowInformation(loot::PromptText text,
                       std::string_view definition) override {
    if (refused == text) return false;
    if (!definition.empty()) string_items.emplace_back(definition);
    shown.push_back(text);
    return true;
  }
  bool RowsIdle() override { return idle; }
  void FlyOutRight(int row) override { flown.push_back(row); }
  void DismissInformationBox() override { calls.emplace_back("dismiss"); }
  void PlayLeaveSound() override { calls.emplace_back("leave"); }
  void PlayChangeSound() override { calls.emplace_back("change"); }
  void PlaySelectSound() override { calls.emplace_back("select"); }
  void PlayDiscardSound() override { calls.emplace_back("discard"); }
  std::uint8_t DrawCursor(std::uint8_t step, int position) override {
    cursor_positions.push_back(position);
    return static_cast<std::uint8_t>(step + 1);
  }
  bool idle = true;
  std::array<MenuRow, 40> rows{};
  std::vector<int> set_rows;
  std::vector<loot::PromptText> set_texts;
  std::vector<loot::PromptText> shown;
  std::vector<int> flown;
  std::vector<int> cursor_positions;
  std::vector<std::string> string_items;
  std::vector<std::string> calls;
};

loot::LeaveConfirmation OpenLeave(PromptHost& host, bool claimed) {
  loot::LeaveConfirmation prompt;
  auto model = support::Model();
  const std::array rows{Row(Category::kGem, Take(model.Add(support::Gem())))};
  REQUIRE(loot::InitLeaveConfirmation(
              prompt, {.rows = rows, .count = 1, .claimed = claimed}, model) ==
          Status::kOk);
  for (int frame = 0; frame < 3; ++frame) {
    REQUIRE(loot::UpdateLeaveConfirmation(prompt, claimed, {}, host) == 0);
  }
  return prompt;
}

loot::OrganizeMenu OpenOrganize(PromptHost& host, const loot::LootRow& row,
                                const items::InventoryModel& model) {
  loot::OrganizeMenu menu;
  REQUIRE(loot::InitOrganizeMenu(menu, row, model, host) == Status::kOk);
  REQUIRE(loot::UpdateOrganizeMenu(menu, {}, host) == 0);
  REQUIRE(loot::UpdateOrganizeMenu(menu, {}, host) == 0);
  return menu;
}

struct LiveFixture {
  VS::test_support::CommandTextFixture catalog;
  VS::Render::ScopedLiveVariableFont font{
      VS::test_support::StockFonts().advances};
  items::InventoryModel staged = support::Model();
  std::optional<items::InventoryModel> backup;
  std::vector<loot::LootRow> rows =
      std::vector<loot::LootRow>(loot::LootRowCapacity(staged.Policy()));
  std::array<MenuRow, 40> menu_rows{};
  std::span<MenuRow> previous_menu_rows = framework::SessionWorkspace().rows;
  items::InventoryModel* previous_inventory = loot::stagedInventory;
  std::optional<items::InventoryModel>* previous_backup = loot::inventoryBackup;
  loot::LootRow* previous_rows = loot::lootList;
  std::size_t previous_capacity = loot::lootListCapacity;
  loot::LootCursor previous_cursor{loot::lootListCount, loot::lootListOffset,
                                   loot::selectedLoot};
  std::size_t previous_claimed = loot::lootClaimed;
  items::BattleLoot* previous_entry = framework::SessionLootEntry();
  std::optional<items::InventoryModel> previous_ashley =
      std::move(items::LiveInventoryOwner());

  LiveFixture() {
    VS::Menu::Inventory::ResetInventoryTerminalSession();
    for (const auto id :
         {"text.loot.action.disassemble", "text.loot.action.organize",
          "text.loot.action.inventory", "text.loot.choice.yes",
          "text.loot.choice.no"}) {
      catalog.text["strings"][id] = "Row";
    }
    catalog.Publish();
    framework::EndProgramState(framework::MenuProgram::kMenuB);
    framework::SessionWorkspace().rows = menu_rows;
    loot::stagedInventory = &staged;
    loot::inventoryBackup = &backup;
    loot::lootList = rows.data();
    loot::lootListCapacity = rows.size();
    loot::lootListCount = 0;
    loot::lootListOffset = 0;
    loot::lootClaimed = 0;
    framework::SetSessionLootEntry(nullptr);
    items::ReplaceLiveInventory(support::Model());
  }
  ~LiveFixture() {
    VS::Menu::Inventory::ResetInventoryTerminalSession();
    framework::EndProgramState(framework::MenuProgram::kMenuB);
    framework::SessionWorkspace().rows = previous_menu_rows;
    loot::stagedInventory = previous_inventory;
    loot::inventoryBackup = previous_backup;
    loot::lootList = previous_rows;
    loot::lootListCapacity = previous_capacity;
    loot::lootListCount = previous_cursor.count;
    loot::lootListOffset = previous_cursor.offset;
    loot::selectedLoot = previous_cursor.selected;
    loot::lootClaimed = previous_claimed;
    framework::SetSessionLootEntry(previous_entry);
    items::LiveInventoryOwner() = std::move(previous_ashley);
  }
  LiveFixture(const LiveFixture&) = delete;
  LiveFixture& operator=(const LiveFixture&) = delete;
};

void PrimeLiveOrganization(LiveFixture& fixture) {
  const auto item = Take(fixture.staged.Add(support::Misc(1, 458)));
  auto row = Row(Category::kMisc, item);
  REQUIRE(live::UpdateOrganizationMenu(&row) == 0);
  REQUIRE(live::UpdateOrganizationMenu(nullptr) == 0);
}

void CheckResetLivePrompts() {
  CHECK(live::UpdateLeaveConfirmation(0) == 0);
  CHECK(framework::LiveMenuRow(30).state == RowState::kSlideX);
  CHECK(framework::LiveMenuRow(30).target0 == 0xC2);
  CHECK(live::UpdateOrganizationMenu(nullptr) == 0);
  CHECK(framework::LiveMenuRow(31).state == RowState::kSlideX);
  CHECK(framework::LiveMenuRow(31).y == 0xA2);
}
}  // namespace

TEST_CASE("Loot capacity display reads wide policy limits without narrowing",
          "[loot-native][loot-policies][F02856]") {
  CapacityHost host;
  host.counts = {7, 0, 0, 0, 0, 0, 270};
  host.contained[0] = 2;
  const std::array<loot::LootRow, 1> rows{};
  const std::array<std::uint16_t, 7> capacities{8, 16, 16, 8, 16, 48, 300};
  loot::CapacityPanel panel{.rows = rows,
                            .cursor = {.count = 1},
                            .previewed = 1,
                            .capacities = capacities};
  REQUIRE(loot::RenderBagCapacities(0, panel, host));
  CHECK(host.Color("7") == loot::kCapacityOverflowColor);
  CHECK(host.Color("300") == loot::kCapacityDimColor);
  CHECK(host.buttons.size() == 3);
}

TEST_CASE("Loot capacity display refuses an invalid preview before drawing",
          "[loot-native][loot-policies][F02856]") {
  CapacityHost host;
  const std::array<loot::LootRow, 1> rows{};
  const std::array<std::uint16_t, 7> capacities{8, 16, 16, 8, 16, 48, 64};
  loot::CapacityPanel panel{.rows = rows,
                            .cursor = {.count = 1},
                            .previewed = 2,
                            .capacities = capacities};
  CHECK_FALSE(loot::RenderBagCapacities(0, panel, host));
  panel.previewed = 1;
  panel.cursor.count = 2;
  CHECK_FALSE(loot::RenderBagCapacities(0, panel, host));
  panel.cursor.count = 1;
  panel.capacities = std::span(capacities).first(6);
  CHECK_FALSE(loot::RenderBagCapacities(0, panel, host));
  CHECK(host.titles == 0);
  CHECK(host.drawn.empty());
}

TEST_CASE("Loot capacity previews preserve colors and layout",
          "[loot-native][loot-policies][F02856]") {
  const auto preview = static_cast<std::uint8_t>(GENERATE(0, 1, 0x10));
  auto model = support::Model();
  const auto weapon = Take(loot::StageWeapon(support::Weapon(), model));
  const std::array rows{Row(Category::kWeapon, weapon, 0)};
  CapacityHost host;
  host.counts = {1, 2, 3, 4, 5, 6, 7};
  host.contained = {1, 1, 1, 0, 0, 2, 0};
  const std::array<std::uint16_t, 7> capacities{8, 16, 16, 8, 16, 48, 64};
  const loot::CapacityPanel panel{.rows = rows,
                                  .cursor = {.count = 1},
                                  .previewed = preview,
                                  .controls_enabled = 1,
                                  .capacities = capacities};
  REQUIRE(loot::RenderBagCapacities(10, panel, host));
  CheckCapacityColors(host, preview == 1);
  CheckCapacityLayout(host);
}

TEST_CASE("Loot rows resolve native definitions, materials and owned names",
          "[loot-native][loot-policies][F02860]") {
  auto model = support::Model();
  auto weapon = support::Weapon();
  weapon.name[0] = 'A';
  weapon.blade.category = 4;
  auto grip = support::Grip();
  grip.category = 2;
  std::array rows{
      Row(Category::kWeapon, Take(loot::StageWeapon(weapon, model))),
      Row(Category::kGrip, Take(model.Add(grip)), 2),
      Row(Category::kMisc, Take(model.Add(support::Misc(5, 458))), 4)};
  loot::LootRowsView view{.rows = rows, .cursor = {.count = 3}};
  RowsHost host;
  REQUIRE(loot::RenderLootRows(4, view, model, host) == Status::kOk);
  CHECK(host.placements.at(0).x == 20);
  CHECK(host.placements.at(1).y == 66);
  CHECK(host.texts.at(0).at(0) == 'A');
  CheckDecoratedLootRows(host);
  CHECK(host.names ==
        std::vector{grip.definition, support::Misc(5, 458).definition});
}

TEST_CASE("Loose loot binds unnumbered names without losing count or key color",
          "[loot-native][loot-policies][native-loot-labels][F02860]") {
  namespace content = VS::Content;
  const auto catalog = std::make_shared<const content::ItemCatalog>(
      Take(content::ItemCatalog::Create({
          {.id = "consumable.tea",
           .kind = content::ItemKind::kConsumable,
           .name = "text.tea",
           .help = "text.tea.help"},
          {.id = "sigil.gate",
           .kind = content::ItemKind::kSigil,
           .name = "text.seal"},
      })));
  auto model =
      Take(items::InventoryModel::Create(catalog, items::kCarriedPolicy));
  std::array rows{
      Row(Category::kMisc,
          Take(model.Add(items::MiscItem{"consumable.tea", 12}))),
      Row(Category::kMisc, Take(model.Add(items::MiscItem{"sigil.gate", 1})))};
  loot::LootRowsView view{.rows = rows, .cursor = {.count = 2}};
  RowsHost host;
  REQUIRE(loot::RenderLootRows(0, view, model, host) == Status::kOk);
  CHECK(host.names == std::vector<std::string>{"consumable.tea", "sigil.gate"});
  CHECK(host.rows[32].count == 12);
  CHECK(host.rows[32].font_color == 0);
  CHECK(host.rows[33].font_color == 1);
  DescriptionHost info;
  CHECK(loot::ShowLootDescription(rows[0], model, info) == Status::kOk);
  CHECK(info.help == "text.tea.help");
  CHECK(loot::ShowLootDescription(rows[1], model, info) == Status::kOk);
  CHECK(info.help.empty());
}

TEST_CASE("Loot row scrolling keeps gradients and selection beyond a byte",
          "[loot-native][loot-policies][F02860]") {
  auto model = support::Model();
  const auto gem = Take(model.Add(support::Gem()));
  std::vector rows(300, Row(Category::kGem, gem));
  rows[290].slide_step = 2;
  rows[291].state = 5;
  rows[292].state = 0;
  loot::LootRowsView view{.rows = rows,
                          .cursor = {.count = rows.size(), .offset = 290},
                          .gradient_state_index = 289};
  RowsHost host;
  host.rows[33].gradient_state = 7;
  REQUIRE(loot::RenderLootRows(0, view, model, host) == Status::kOk);
  CheckScrollingLootMotion(host, rows[290]);
  CHECK(host.rows[32].is_scrollable == 1);
  CHECK(host.rows[39].is_scrollable == 2);
  CHECK(view.gradient_state_index == 290);
}

TEST_CASE("Shortened loot lists clear unused visible rows",
          "[loot-native][loot-policies][F02860]") {
  auto model = support::Model();
  std::array rows{Row(Category::kGem, Take(model.Add(support::Gem())))};
  loot::LootRowsView view{.rows = rows, .cursor = {.count = 1}};
  RowsHost host;
  for (std::size_t row = 32; row < host.rows.size(); ++row) {
    host.rows[row].state = RowState::kIdle;
  }
  REQUIRE(loot::RenderLootRows(0, view, model, host) == Status::kOk);
  CHECK(host.placements.size() == 1);
  CHECK(host.rows[32].state == RowState::kIdle);
  for (std::size_t row = 33; row < host.rows.size(); ++row) {
    CHECK(host.rows[row].state == RowState::kInactive);
  }
}

TEST_CASE("Loot row bounds refuse before changing visible rows",
          "[loot-native][loot-policies][F02860]") {
  const bool bad_offset = GENERATE(false, true);
  auto model = support::Model();
  std::array rows{Row(Category::kGem, Take(model.Add(support::Gem())))};
  loot::LootRowsView view{.rows = rows,
                          .cursor = {.count = bad_offset ? 1U : 2U,
                                     .offset = bad_offset ? 2U : 0U}};
  RowsHost host;
  host.rows[32].state = RowState::kIdle;
  host.rows[39].state = RowState::kIdle;
  CHECK(loot::RenderLootRows(0, view, model, host) == Status::kSlotOutOfRange);
  CHECK(host.placements.empty());
  CHECK(host.rows[32].state == RowState::kIdle);
  CHECK(host.rows[39].state == RowState::kIdle);
}

TEST_CASE("Claimed loot animates copied menu text after its source is removed",
          "[loot-native][loot-policies][F02860]") {
  auto source = support::Model();
  auto target = support::Model();
  const auto item = Take(loot::StageWeapon(support::Weapon(), source));
  std::array rows{Row(Category::kWeapon, item)};
  loot::LootRowsView view{.rows = rows, .cursor = {.count = 1}};
  RowsHost host;
  REQUIRE(loot::RenderLootRows(0, view, source, host) == Status::kOk);
  Take(loot::ClaimStagedItem(target, item, source));
  rows[0].slide_step = 1;
  REQUIRE(loot::RenderLootRows(0, view, source, host) == Status::kOk);
  CHECK(host.texts.size() == 1);
  CHECK(host.rows[32].x == 24 - 48);
  CHECK(host.rows[32].state == RowState::kIdle);
  CHECK_FALSE(source.Check(item));
}

TEST_CASE(
    "Loot presentation refuses stale rows instead of using a matching slot",
    "[loot-native][loot-policies][F02860]") {
  auto model = support::Model();
  const auto old = Take(model.Add(support::Gem()));
  support::Ok(model.Remove(old));
  Take(model.Add(support::Gem(262)));
  std::array rows{Row(Category::kGem, old)};
  loot::LootRowsView view{.rows = rows, .cursor = {.count = 1}};
  RowsHost host;
  CHECK(loot::RenderLootRows(0, view, model, host) == Status::kSlotOutOfRange);
  CHECK(host.placements.empty());
}

TEST_CASE("Loot descriptions explicitly borrow staging without changing Ashley",
          "[loot-native][loot-policies][F02861]") {
  LiveFixture fixture;
  const auto held = Take(items::LiveInventory().Add(support::Blade(2)));
  const auto staged = Take(fixture.staged.Add(support::Blade()));
  const auto before = items::LiveInventory().State();
  DescriptionHost host;
  host.observe = [&] {
    CHECK(items::LiveInventory().Check(held));
    CHECK_FALSE(items::LiveInventory().Check(staged));
  };
  CHECK(loot::ShowLootDescription(Row(Category::kBlade, staged), fixture.staged,
                                  host) == Status::kOk);
  CHECK(host.seen_model == &fixture.staged);
  CHECK(host.seen_item == staged);
  CHECK(host.shown == std::vector<std::uint8_t>{1, 2, 3});
  CHECK(items::LiveInventory().State() == before);
}

TEST_CASE("Failed descriptions cannot leave another model in the live owner",
          "[loot-native][loot-policies][F02861]") {
  LiveFixture fixture;
  const auto held = Take(items::LiveInventory().Add(support::Misc()));
  const auto staged = Take(fixture.staged.Add(support::Gem()));
  DescriptionHost host;
  host.observe = [] { throw std::runtime_error("format failed"); };
  CHECK_THROWS_AS(loot::ShowLootDescription(Row(Category::kGem, staged),
                                            fixture.staged, host),
                  std::runtime_error);
  CHECK(items::LiveInventory().Check(held));
  CHECK(fixture.staged.Check(staged));
  CHECK(host.shown.empty());
}

TEST_CASE("Loot descriptions reject stale and foreign item handles",
          "[loot-native][loot-policies][F02861]") {
  auto model = support::Model();
  auto other = support::Model();
  const auto foreign = Take(other.Add(support::Armor()));
  DescriptionHost host;
  CHECK(loot::ShowLootDescription(Row(Category::kArmor, foreign), model,
                                  host) == Status::kSlotOutOfRange);
  const auto item = Take(model.Add(support::Armor()));
  support::Ok(model.Remove(item));
  CHECK(loot::ShowLootDescription(Row(Category::kArmor, item), model, host) ==
        Status::kSlotOutOfRange);
  CHECK_FALSE(host.seen_item);
}

TEST_CASE("Native key loot selects the leave-blocking prompt",
          "[loot-native][loot-policies][F02862]") {
  auto model = support::Model();
  const std::array rows{
      Row(Category::kMisc, Take(model.Add(support::Misc(1, 460)))),
      Row(Category::kGem, Take(model.Add(support::Gem()))),
      Row(Category::kMisc, Take(model.Add(support::Misc(1, 470))))};
  loot::LeaveConfirmation prompt;
  REQUIRE(loot::InitLeaveConfirmation(prompt, {.rows = rows}, model) ==
          Status::kOk);
  CHECK(prompt.state == 4);
  REQUIRE(loot::InitLeaveConfirmation(
              prompt, {.rows = rows, .count = 3, .single_entry = true},
              model) == Status::kOk);
  CHECK(prompt.state == 5);
  REQUIRE(loot::InitLeaveConfirmation(
              prompt, {.rows = rows, .count = 3, .claimed = true}, model) ==
          Status::kOk);
  CHECK(prompt.state == 6);
  CHECK(prompt.kept_item == support::Misc(1, 470).definition);
}

TEST_CASE(
    "Keys and sigils without import numbers cannot be discarded from loot",
    "[loot-native][loot-policies][native-loot-policy][F02862]") {
  namespace content = VS::Content;
  const bool sigil = GENERATE(false, true);
  const auto catalog = std::make_shared<const content::ItemCatalog>(
      Take(content::ItemCatalog::Create({
          {.id = "key.practice", .kind = content::ItemKind::kKey},
          {.id = "sigil.practice", .kind = content::ItemKind::kSigil},
      })));
  auto model =
      Take(items::InventoryModel::Create(catalog, items::kCarriedPolicy));
  const items::MiscItem item{sigil ? "sigil.practice" : "key.practice", 1};
  const std::array rows{Row(Category::kMisc, Take(model.Add(item)))};
  PromptHost host;
  loot::LeaveConfirmation prompt;
  REQUIRE(loot::InitLeaveConfirmation(
              prompt, {.rows = rows, .count = 1, .claimed = true}, model) ==
          Status::kOk);
  for (int frame = 0; frame < 3; ++frame) {
    REQUIRE(loot::UpdateLeaveConfirmation(prompt, true, {}, host) == 0);
  }
  CHECK(host.shown == std::vector{loot::PromptText::kInvalidDiscard});
  CHECK(host.string_items == std::vector{item.definition});
  CHECK(host.set_rows.empty());
  CHECK(loot::UpdateLeaveConfirmation(prompt, true, {.repeat = 0x1000}, host) ==
        0);
  CHECK(loot::UpdateLeaveConfirmation(prompt, true, {.pressed = 0x20}, host) ==
        -1);
  CHECK(host.calls.back() == "leave");
}

TEST_CASE(
    "Loot organization accepts an ordinary stack without an import number",
    "[loot-native][loot-policies][native-loot-policy]") {
  const auto catalog = std::make_shared<const VS::Content::ItemCatalog>(
      Take(VS::Content::ItemCatalog::Create({
          {.id = "consumable.practice",
           .kind = VS::Content::ItemKind::kConsumable},
      })));
  auto model =
      Take(items::InventoryModel::Create(catalog, items::kCarriedPolicy));
  const auto row =
      Row(Category::kMisc,
          Take(model.Add(items::MiscItem{"consumable.practice", 3})));
  PromptHost host;
  auto menu = OpenOrganize(host, row, model);
  CHECK(host.set_rows == std::vector{30, 31});
  CHECK(loot::UpdateOrganizeMenu(menu, {.pressed = 0x20}, host) == 3);
}

TEST_CASE("Leave confirmation distinguishes yes, no and cancellation",
          "[loot-native][loot-policies][F02862]") {
  PromptHost host;
  auto prompt = OpenLeave(host, true);
  CHECK(host.set_rows == std::vector{30, 31});
  CHECK(host.shown == std::vector{loot::PromptText::kItemsRemaining});
  CHECK(loot::UpdateLeaveConfirmation(prompt, true, {.repeat = 0x1000}, host) ==
        0);
  CHECK(prompt.choice == 0);
  CHECK(loot::UpdateLeaveConfirmation(prompt, true, {.pressed = 0x20}, host) ==
        1);
  CHECK(host.calls.back() == "discard");
  CHECK(loot::UpdateLeaveConfirmation(prompt, true, {.pressed = 0x40}, host) ==
        -1);
  prompt.choice = 2;
  CHECK_FALSE(loot::UpdateLeaveConfirmation(prompt, false, {}, host));
}

TEST_CASE("Unclaimed loot confirmation uses its message and leave result",
          "[loot-native][loot-policies][F02862]") {
  PromptHost host;
  auto prompt = OpenLeave(host, false);
  CHECK(host.shown == std::vector{loot::PromptText::kDiscardAllConfirm});
  CHECK(loot::UpdateLeaveConfirmation(prompt, false, {.repeat = 0x1000},
                                      host) == 0);
  CHECK(prompt.choice == 0);
  CHECK(loot::UpdateLeaveConfirmation(prompt, false, {.pressed = 0x20}, host) ==
        2);
  CHECK(host.calls.back() == "discard");
  CHECK(host.flown == std::vector{30, 31});
}

TEST_CASE("Loot leave prompts reject invalid rows",
          "[loot-native][loot-policies][F02862]") {
  const bool stale = GENERATE(false, true);
  auto model = support::Model();
  const auto item = Take(model.Add(support::Misc()));
  const std::array rows{Row(Category::kMisc, item)};
  if (stale) support::Ok(model.Remove(item));
  loot::LeaveConfirmation prompt{
      .state = 9, .choice = 0, .kept_item = "key.previous"};
  const loot::LeaveContext context{
      .rows = rows, .count = stale ? 1U : 2U, .claimed = true};
  CHECK(loot::InitLeaveConfirmation(prompt, context, model) ==
        Status::kSlotOutOfRange);
  CHECK(prompt.state == 0);
  CHECK(prompt.choice == 1);
  CHECK(prompt.kept_item == "key.previous");
}

TEST_CASE("Loot prompts cancel without accepting actions",
          "[loot-native][loot-policies][F02862][F02863]") {
  const bool organize = GENERATE(false, true);
  PromptHost host;
  std::optional<std::int32_t> result;
  if (organize) {
    auto model = support::Model();
    const auto item = Take(model.Add(support::Misc(1, 458)));
    auto menu = OpenOrganize(host, Row(Category::kMisc, item), model);
    result = loot::UpdateOrganizeMenu(menu, {.pressed = 0x40}, host);
  } else {
    auto prompt = OpenLeave(host, false);
    result =
        loot::UpdateLeaveConfirmation(prompt, false, {.pressed = 0x20}, host);
  }
  CHECK(result == -1);
  CHECK(host.calls.back() == "leave");
  CHECK(host.flown == std::vector{30, 31});
}

TEST_CASE("A kept key requires acknowledgment and never accepts discard",
          "[loot-native][loot-policies][F02862]") {
  PromptHost host;
  const auto sigil = support::Misc(1, 470);
  loot::LeaveConfirmation prompt{.state = 6, .kept_item = sigil.definition};
  CHECK(loot::UpdateLeaveConfirmation(prompt, false, {}, host) == 0);
  CHECK(host.string_items == std::vector{sigil.definition});
  CHECK(host.shown == std::vector{loot::PromptText::kInvalidDiscard});
  CHECK(loot::UpdateLeaveConfirmation(prompt, false, {.pressed = 0x100},
                                      host) == 0);
  CHECK(loot::UpdateLeaveConfirmation(prompt, false, {.pressed = 1}, host) ==
        -1);
}

TEST_CASE("A missing leave label or warning cannot authorize discard",
          "[loot-native][loot-policies][inventory-text]") {
  for (const auto missing :
       {loot::PromptText::kOptionNo, loot::PromptText::kItemsRemaining}) {
    PromptHost host;
    host.refused = missing;
    loot::LeaveConfirmation prompt;
    REQUIRE(loot::UpdateLeaveConfirmation(prompt, true, {}, host) == 0);
    CHECK(loot::UpdateLeaveConfirmation(prompt, true, {.pressed = 0x20},
                                        host) == -1);
    REQUIRE_FALSE(host.flown.empty());
    CHECK(host.flown.front() == 30);
    CHECK(std::ranges::find(host.calls, "discard") == host.calls.end());
  }
}

TEST_CASE("Native shield loot offers disassembly",
          "[loot-native][loot-policies][F02863]") {
  auto model = support::Model();
  const auto shield = Take(loot::StageShield(support::Shield(), model));
  PromptHost host;
  auto menu = OpenOrganize(host, Row(Category::kShield, shield), model);
  CHECK(menu.action == 1);
  CHECK(host.set_texts == std::vector{loot::PromptText::kDisassemble,
                                      loot::PromptText::kOrganizeInventory});
  CHECK(loot::UpdateOrganizeMenu(menu, {}, host) == 0);
  CHECK(host.shown.back() == loot::PromptText::kDisassembleInfo);
  CHECK(loot::UpdateOrganizeMenu(menu, {.pressed = 0x20}, host) == 2);
}

TEST_CASE("Native ordinary loot offers consolidation while keys do not",
          "[loot-native][loot-policies][F02863]") {
  auto model = support::Model();
  const auto ordinary = Take(model.Add(support::Misc(2, 457)));
  const auto key = Take(model.Add(support::Misc(1, 458)));
  PromptHost host;
  auto menu = OpenOrganize(host, Row(Category::kMisc, ordinary), model);
  CHECK(menu.action == 2);
  CHECK(loot::UpdateOrganizeMenu(menu, {.repeat = 0x1000}, host) == 0);
  CHECK(menu.selected_row == 1);
  CHECK(loot::UpdateOrganizeMenu(menu, {.pressed = 0x20}, host) == 1);
  PromptHost keys;
  auto key_menu = OpenOrganize(keys, Row(Category::kMisc, key), model);
  CHECK(key_menu.action == 0);
  CHECK(key_menu.selected_row == 1);
  CHECK(keys.set_rows == std::vector{31});
}

TEST_CASE("Key-only loot organization ignores unavailable actions",
          "[loot-native][loot-policies][F02863]") {
  auto model = support::Model();
  const auto key = Take(model.Add(support::Misc(1, 458)));
  PromptHost host;
  auto menu = OpenOrganize(host, Row(Category::kMisc, key), model);
  CHECK(loot::UpdateOrganizeMenu(menu, {.repeat = 0x1000}, host) == 0);
  CHECK(menu.selected_row == 1);
  CHECK(host.set_rows == std::vector{31});
  CHECK(loot::UpdateOrganizeMenu(menu, {.pressed = 0x40}, host) == -1);
  CHECK(host.calls.back() == "leave");
}

TEST_CASE("Organization refuses foreign handles without opening a prompt",
          "[loot-native][loot-policies][F02863]") {
  auto model = support::Model();
  auto other = support::Model();
  const auto item = Take(other.Add(support::Misc()));
  PromptHost host;
  loot::OrganizeMenu menu{.state = 2, .category = 6};
  CHECK(loot::InitOrganizeMenu(menu, Row(Category::kMisc, item), model, host) ==
        Status::kSlotOutOfRange);
  CHECK(menu.state == 2);
  CHECK(host.calls.empty());
  menu.selected_row = 2;
  CHECK_FALSE(loot::UpdateOrganizeMenu(menu, {}, host));
}

TEST_CASE("Live loot prompts reset both menus",
          "[loot-native][loot-policies-live][F02862][F02863]") {
  LiveFixture fixture;
  CHECK(live::UpdateLeaveConfirmation(1) == 0);
  CHECK(live::UpdateLeaveConfirmation(0) == 1);
  items::BattleLoot chest;
  framework::SetSessionLootEntry(&chest);
  loot::lootListCount = 1;
  CHECK(live::UpdateLeaveConfirmation(1) == 0);
  CHECK(live::UpdateLeaveConfirmation(0) == 2);
  PrimeLiveOrganization(fixture);
  framework::EndProgramState(framework::MenuProgram::kMenuB);
  CheckResetLivePrompts();
}

TEST_CASE("Live loot policy refusals leave both native owners intact",
          "[loot-native][loot-policies-live]") {
  LiveFixture fixture;
  const auto held = Take(items::LiveInventory().Add(support::Blade()));
  const auto staged = Take(fixture.staged.Add(support::Misc()));
  live::ShowLootDescription(-1);
  live::ShowLootDescription(static_cast<int>(fixture.rows.size()));
  loot::lootList = nullptr;
  live::RenderBagCapacities(0);
  live::RenderLootRows(0);
  live::ShowLootDescription(0);
  CHECK(items::LiveInventory().Check(held));
  CHECK(fixture.staged.Check(staged));
  CHECK_FALSE(fixture.backup);
}
