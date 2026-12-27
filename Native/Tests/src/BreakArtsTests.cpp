#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/LearningCatalog.hpp"
#include "Menu/BreakArts.hpp"

namespace {
namespace break_arts = VS::Menu::break_arts;

struct CostText {
  int index = 0;
  std::string text;
  int x = 0;
  int disabled = 0;
};

struct CreatedRows {
  int row_info = 0;
  std::vector<break_arts::Row> rows;
  std::uint8_t cursor_memory = 0;
};

class FakeHost final : public break_arts::Host {
 public:
  std::vector<std::uint16_t> menu_strings =
      std::vector<std::uint16_t>(break_arts::kMenuStringHalfwords);
  std::map<int, std::uint32_t> costs;
  std::map<int, std::uint32_t> restrictions;
  std::map<int, bool> unlocked;
  std::array<std::array<int, 4>, 10> break_art_actions{};
  std::array<int, 12> learned{};
  std::array<int, 10> kills{};
  std::array<std::array<int, 4>, 15> requirements{};
  std::array<std::uint8_t, 11> animation_indices{};
  std::array<std::uint8_t, 36> row_animation_steps{};
  std::optional<int> equipped = 1;
  std::uint16_t art_description_index = 40;
  std::uint16_t view_name_offset = 400;
  std::uint16_t view_description_offset = 401;
  std::uint8_t cursor_memory = 3;
  bool rows_idle = true;
  bool menu_item_succeeds = true;
  bool rows_succeed = true;
  int selected_row = -1;
  int highlighted_row = 0;
  int display_action_cost = 1;
  int information_initializations = 0;
  std::vector<std::string> refusals;
  std::vector<std::pair<break_arts::RowPlacement, break_arts::TextRef>>
      menu_items;
  std::vector<CreatedRows> created_rows;
  std::vector<CostText> cost_text;
  std::vector<std::pair<std::string, std::uint32_t>> drawings;
  std::vector<int> cleared_rows;
  std::vector<VS::Menu::Framework::MenuCommand> command_labels;
  int information_dismissals = 0;

  FakeHost() {
    for (std::size_t index = 0; index < menu_strings.size(); ++index) {
      menu_strings[index] = static_cast<std::uint16_t>(500 + index);
    }
    for (std::size_t category = 0; category < break_arts::kCategoryCount;
         ++category) {
      for (std::size_t tier = 0; tier < break_arts::kArtCount; ++tier) {
        break_art_actions[category][tier] = VS::Content::BreakArtLearningAction(
            static_cast<int>(category), static_cast<int>(tier) + 1);
      }
      for (std::size_t part = 0; part < 3; ++part) {
        menu_strings[category * 3 + part] =
            static_cast<std::uint16_t>(100 + category * 3 + part);
      }
    }
    for (std::size_t index = 0; index < 40; ++index) {
      menu_strings[art_description_index + index] =
          static_cast<std::uint16_t>(200 + index);
    }
    for (std::size_t index = 0; index < animation_indices.size(); ++index) {
      animation_indices[index] = static_cast<std::uint8_t>(index);
    }
  }

  void Refuse(std::string_view reason) override {
    refusals.emplace_back(reason);
  }
  std::span<const std::uint16_t> MenuStrings() override { return menu_strings; }
  std::uint16_t DaggerArtDescriptionIndex() const override {
    return art_description_index;
  }
  std::uint16_t ViewArtsNameOffset() const override { return view_name_offset; }
  std::uint16_t ViewArtsDescriptionOffset() const override {
    return view_description_offset;
  }
  std::optional<int> BreakArtActionId(int category, int tier) override {
    if (category < 0 ||
        category >= static_cast<int>(break_art_actions.size()) || tier < 1 ||
        tier > static_cast<int>(break_art_actions[0].size())) {
      return std::nullopt;
    }
    return break_art_actions[static_cast<std::size_t>(category)]
                            [static_cast<std::size_t>(tier - 1)];
  }
  std::optional<std::uint32_t> ActionCost(int action_id) override {
    return action_id >= 0 ? std::optional{costs[action_id]} : std::nullopt;
  }
  std::optional<std::uint32_t> ActionRestrictionFlags(int action_id) override {
    return action_id >= 0 ? std::optional{restrictions[action_id]}
                          : std::nullopt;
  }
  std::optional<bool> ActionUnlocked(int action_id) override {
    return action_id >= 0 ? std::optional{unlocked[action_id]} : std::nullopt;
  }
  bool ActionNameAvailable(int action_id) override { return action_id >= 0; }
  std::optional<int> EquippedWeaponMenuType() override { return equipped; }
  std::optional<int> ArtsLearned(int category) override {
    if (category < 0 || category >= static_cast<int>(learned.size())) {
      return std::nullopt;
    }
    return learned[static_cast<std::size_t>(category)];
  }
  std::optional<int> CategoryKills(int category) override {
    if (category < 0 || category >= static_cast<int>(kills.size())) {
      return std::nullopt;
    }
    return kills[static_cast<std::size_t>(category)];
  }
  std::optional<int> PointRequirement(int category, int art_index) override {
    if (category < 0 || category >= static_cast<int>(requirements.size()) ||
        art_index < 0 ||
        art_index >= static_cast<int>(requirements[0].size())) {
      return std::nullopt;
    }
    return requirements[static_cast<std::size_t>(category)]
                       [static_cast<std::size_t>(art_index)];
  }
  std::uint8_t CursorMemory() override { return cursor_memory; }
  void SetCursorMemory(std::uint8_t value) override { cursor_memory = value; }
  bool RowsIdle() override { return rows_idle; }
  int SelectedRow() override { return selected_row; }
  int HighlightedRow() override { return highlighted_row; }
  std::span<const std::uint8_t> AnimationIndices() override {
    return animation_indices;
  }
  std::span<const std::uint8_t> RowAnimationSteps() override {
    return row_animation_steps;
  }
  bool SetMenuItem(const break_arts::RowPlacement& placement,
                   break_arts::TextRef text) override {
    menu_items.emplace_back(placement, text);
    return menu_item_succeeds;
  }
  bool CreateRows(int row_info,
                  std::span<const break_arts::Row> rows) override {
    created_rows.push_back({.row_info = row_info,
                            .rows = {rows.begin(), rows.end()},
                            .cursor_memory = cursor_memory});
    return rows_succeed;
  }
  void SetActionCostText(int index, std::string_view text, int x,
                         int disabled) override {
    cost_text.push_back({.index = index,
                         .text = std::string(text),
                         .x = x,
                         .disabled = disabled});
  }
  void DrawCompactText(std::string_view text, std::uint32_t position) override {
    drawings.emplace_back(text, position);
  }
  void SetDisplayActionCost(int enabled) override {
    display_action_cost = enabled;
  }
  void ClearRowsExcept(int row) override { cleared_rows.push_back(row); }
  void DismissInformationBox() override { ++information_dismissals; }
  void InitializeInformationBox() override { ++information_initializations; }
  void SetCommandLabel(VS::Menu::Framework::MenuCommand command) override {
    command_labels.push_back(command);
  }
};

}  // namespace

TEST_CASE("Break Arts SetHpCost formats costs and restrictions",
          "[menu-break-arts]") {
  FakeHost host;
  host.costs[184] = 10;
  host.restrictions[184] = 2;
  break_arts::SetHpCost(184, host);
  REQUIRE(host.cost_text.size() == 2);
  CHECK(host.cost_text[0].text == "HP");
  CHECK(host.cost_text[0].x == 8);
  CHECK(host.cost_text[0].disabled == 1);
  CHECK(host.cost_text[1].text == "#10");
  CHECK(host.cost_text[1].x == 72);
  CHECK(host.cost_text[1].disabled == 1);
  host.cost_text.clear();
  host.costs[184] = 70000;
  break_arts::SetHpCost(184, host);
  CHECK(host.cost_text.at(1).text == "#70000");
  break_arts::SetHpCost(-1, host);
  CHECK(host.refusals.size() == 1);
}

TEST_CASE("Break Arts DrawNextUnlockPoints uses category progress",
          "[menu-break-arts]") {
  FakeHost host;
  host.learned[0] = 2;
  host.kills[0] = 17;
  host.requirements[0][2] = 25;
  break_arts::DrawNextUnlockPoints(10, 10, 2, host);
  REQUIRE(host.drawings.size() == 2);
  CHECK((host.drawings[0] ==
         std::pair<std::string, std::uint32_t>{"NEXT", 0x005200D8}));
  CHECK((host.drawings[1] ==
         std::pair<std::string, std::uint32_t>{"#8PT", 0x00520138}));
  host.drawings.clear();
  host.learned[0] = 4;
  break_arts::DrawNextUnlockPoints(10, 10, 2, host);
  CHECK(host.drawings.empty());
  break_arts::DrawNextUnlockPoints(10, 11, 2, host);
  CHECK(host.refusals.size() == 1);
}
TEST_CASE(
    "Break Arts display supports native thresholds beyond halfwords and packed "
    "decimals",
    "[menu-break-arts][learning-catalog]") {
  FakeHost host;
  host.kills[0] = 65535;
  host.requirements[0][0] = 2147483647;
  break_arts::DrawNextUnlockPoints(0, 10, 0, host);
  REQUIRE(host.drawings.size() == 1);
  CHECK(host.drawings[0].first == "#NEXT 2147418112PT");
  CHECK(host.refusals.empty());
}

TEST_CASE("Break Arts UpdateArtList initializes its title",
          "[menu-break-arts]") {
  FakeHost host;
  break_arts::State state{};
  break_arts::Context context{.state = state, .host = host};
  CHECK(break_arts::UpdateArtList(0x11, context) == 0);
  REQUIRE(host.menu_items.size() == 1);
  CHECK(host.menu_items[0].first.row == 10);
  CHECK(host.menu_items[0].second.value == 100);
  CHECK(state.art_list.force_cursor_memory == 1);
}

TEST_CASE("Break Arts UpdateArtList creates action and view rows",
          "[menu-break-arts]") {
  FakeHost host;
  host.unlocked[184] = true;
  host.unlocked[185] = true;
  break_arts::State state{};
  state.art_list.step = break_arts::ArtListStep::kInit;
  state.art_list.weapon_type = 1;
  state.art_list.force_cursor_memory = 1;
  break_arts::Context context{.state = state, .host = host};
  host.cursor_memory = 3;
  CHECK(break_arts::UpdateArtList(0, context) == 0);
  REQUIRE(host.created_rows.size() == 1);
  CHECK(host.created_rows[0].row_info == 0x20D);
  CHECK(host.created_rows[0].rows.size() == 3);
  CHECK((host.created_rows[0].rows[0].name ==
         break_arts::TextRef{break_arts::TextKind::kActionName, 184}));
  CHECK(host.created_rows[0].rows[2].name.value == 400);
  CHECK(host.created_rows[0].cursor_memory == 1);
  CHECK(host.cursor_memory == 3);
}

TEST_CASE("Break Arts rows retain native action runtime identities",
          "[menu-break-arts][action-catalog]") {
  FakeHost host;
  constexpr int action = 70000;
  host.break_art_actions[3][0] = action;
  host.unlocked[action] = true;
  break_arts::State state{};
  state.art_list.step = break_arts::ArtListStep::kInit;
  state.art_list.weapon_type = 3;
  break_arts::Context context{.state = state, .host = host};

  CHECK(break_arts::UpdateArtList(0, context) == 0);
  CHECK(break_arts::UpdateArtList(0, context) == 0);

  REQUIRE(host.created_rows.size() == 1);
  REQUIRE(host.created_rows[0].rows.size() == 2);
  CHECK(host.created_rows[0].rows[0].name ==
        break_arts::TextRef{break_arts::TextKind::kActionName, action});
  CHECK(state.art_list.action_ids[0] == action);
}

TEST_CASE("Break Arts maps equipped categories to menu weapon types",
          "[menu-break-arts]") {
  for (int weapon = 1; weapon <= 10; ++weapon) {
    CAPTURE(weapon);
    FakeHost host;
    host.equipped = break_arts::MenuWeaponTypeFromEquippedCategory(weapon);
    if (!host.equipped) FAIL("weapon missing from the menu");
    break_arts::State state{};
    break_arts::Context context{.state = state, .host = host};
    const int first = 184 + (weapon - 1) * 4;
    for (int tier = 0; tier < 4; ++tier) host.unlocked[first + tier] = true;
    REQUIRE(break_arts::UpdateArtList(*host.equipped, context) == 0);
    REQUIRE(break_arts::UpdateArtList(0, context) == 0);
    REQUIRE(host.menu_items.at(0).first.icon == weapon);
    const auto& list = host.created_rows.at(0);
    CHECK(list.row_info == (0x20C + weapon % 10));
    for (int tier = 0; tier < 4; ++tier) {
      const auto& row = list.rows.at(tier);
      CHECK(row.name.value == first + tier);
      CHECK(row.type == 0);
      CHECK(row.description.value == 200 + (weapon - 1) * 4 + tier);
    }
  }
  CHECK_FALSE(break_arts::MenuWeaponTypeFromEquippedCategory(0));
  CHECK_FALSE(break_arts::MenuWeaponTypeFromEquippedCategory(11));
}

TEST_CASE("Break Arts UpdateArtList confirms and returns a row",
          "[menu-break-arts]") {
  FakeHost host;
  host.costs[184] = 7;
  break_arts::State state{};
  state.art_list.step = break_arts::ArtListStep::kWaitForSelection;
  state.art_list.weapon_type = 1;
  state.art_list.row_count = 2;
  state.art_list.remaining_rows = 1;
  state.art_list.action_ids[0] = 184;
  state.art_list.action_ids[1] = -3;
  break_arts::Context context{.state = state, .host = host};
  host.selected_row = -1;
  CHECK(break_arts::UpdateArtList(0, context) == 0);
  CHECK(host.cost_text[1].text == "#7");
  host.selected_row = 1;
  CHECK(break_arts::UpdateArtList(0, context) == 0);
  CHECK(host.cleared_rows.back() == 1);
  CHECK(break_arts::UpdateArtList(0, context) == -3);
}

// Issue #462: the slide steps are unsigned bytes. Step 10 is 128 on the disc,
// which places the unlock progress at x 334, past the right edge, while the
// row slides in.
TEST_CASE("Break Arts UpdateArtList slides the unlock progress unsigned",
          "[menu-break-arts]") {
  FakeHost host;
  host.kills[3] = 3;
  host.requirements[3][0] = 10;
  host.row_animation_steps[10] = 128;
  break_arts::State state{};
  state.art_list.step = break_arts::ArtListStep::kWaitForSelection;
  state.art_list.weapon_type = 3;
  state.art_list.row_count = 2;
  state.art_list.remaining_rows = 2;
  state.art_list.animation_index = 10;
  state.art_list.action_ids[0] = 184;
  break_arts::Context context{.state = state, .host = host};
  CHECK(break_arts::UpdateArtList(0, context) == 0);
  CHECK(host.refusals.empty());
  REQUIRE(host.drawings.size() == 2);
  CHECK((host.drawings[0] ==
         std::pair<std::string, std::uint32_t>{"NEXT", 0x0052014E}));
  CHECK((host.drawings[1] ==
         std::pair<std::string, std::uint32_t>{"#7PT", 0x005201AE}));
}

TEST_CASE("Break Arts UpdateWeaponCategories initializes its title",
          "[menu-break-arts]") {
  FakeHost host;
  break_arts::State state{};
  break_arts::Context context{.state = state, .host = host};
  CHECK(break_arts::UpdateWeaponCategories(1, context) == 0);
  REQUIRE(host.menu_items.size() == 1);
  CHECK(host.menu_items[0].second.value == host.view_name_offset);
  CHECK(state.categories.step == break_arts::CategoryStep::kInit);
}

TEST_CASE("Break Arts UpdateWeaponCategories builds locked and equipped rows",
          "[menu-break-arts]") {
  FakeHost host;
  host.unlocked[184] = true;
  break_arts::State state{};
  break_arts::Context context{.state = state, .host = host};
  CHECK(break_arts::UpdateWeaponCategories(0, context) == 0);
  REQUIRE(host.created_rows.size() == 1);
  CHECK(host.created_rows[0].rows.size() == 10);
  CHECK(host.created_rows[0].row_info == 0x216);
  CHECK(host.created_rows[0].rows[0].type == 0x04000004);
  CHECK(host.created_rows[0].rows[1].type == 0x08000001);
  CHECK(host.created_rows[0].rows[1].description.value == 105);
}

TEST_CASE("Break Arts CreateHeader creates the title and information box",
          "[menu-break-arts]") {
  FakeHost host;
  break_arts::CreateHeader(host);
  REQUIRE(host.menu_items.size() == 1);
  CHECK(host.menu_items[0].first.row == 1);
  CHECK(host.menu_items[0].first.x == 320);
  CHECK(host.menu_items[0].first.y == 18);
  CHECK((host.menu_items[0].second ==
         break_arts::TextRef{break_arts::TextKind::kBreakArtsTitle}));
  CHECK(host.command_labels ==
        std::vector{VS::Menu::Framework::MenuCommand::kMenu});
  CHECK(host.information_initializations == 1);
}

TEST_CASE("Break Arts Update transitions into art execution",
          "[menu-break-arts]") {
  using VS::Menu::Framework::ScreenOutcome;
  FakeHost host;
  break_arts::State state{};
  break_arts::Context context{.state = state, .host = host};
  auto step = break_arts::ScreenStep::kInit;
  CHECK(break_arts::Update(context, step) == ScreenOutcome::kRunning);
  CHECK(step == break_arts::ScreenStep::kArtsMenu);
  CHECK(state.update_weapon_type == 1);
  state.selected_action = 184;
  step = break_arts::ScreenStep::kExecuteArt;
  host.rows_idle = false;
  CHECK(break_arts::Update(context, step) == ScreenOutcome::kRunning);
  host.rows_idle = true;
  CHECK(break_arts::Update(context, step) == ScreenOutcome::kExecuteAction);
  CHECK(step == break_arts::ScreenStep::kNone);
  CHECK(host.information_dismissals == 0);
}

namespace {
using VS::Menu::Framework::ScreenOutcome;

// Runs frames until the screen leaves `step` or reports an outcome.
ScreenOutcome RunUntilLeaving(break_arts::Screen& screen, FakeHost& host,
                              break_arts::ScreenStep step) {
  constexpr int kFrameLimit = 16;
  for (int frame = 0; frame < kFrameLimit; ++frame) {
    const ScreenOutcome outcome = screen.Update(host);
    if (outcome != ScreenOutcome::kRunning || screen.Step() != step) {
      return outcome;
    }
  }
  FAIL("the screen stayed at its step");
  return ScreenOutcome::kRunning;
}

// Opens the art list: the title, then the rows.
void OpenArtList(break_arts::Screen& screen, FakeHost& host) {
  REQUIRE(screen.Update(host) == ScreenOutcome::kRunning);
  REQUIRE(screen.Step() == break_arts::ScreenStep::kArtsMenu);
  const std::size_t created = host.created_rows.size();
  REQUIRE(screen.Update(host) == ScreenOutcome::kRunning);
  REQUIRE(host.created_rows.size() == created + 1);
}

// Chooses created row `row` (zero-based; -2 cancels, -3 quits) and runs
// until the list returns it.
ScreenOutcome ChooseRow(break_arts::Screen& screen, FakeHost& host, int row) {
  host.selected_row = row;
  REQUIRE(screen.Update(host) == ScreenOutcome::kRunning);
  host.selected_row = -1;
  return RunUntilLeaving(screen, host, screen.Step());
}

// A screen showing the equipped category's arts, with `arts` unlocked.
struct OpenScreen {
  FakeHost host;
  break_arts::Screen screen;

  OpenScreen(std::initializer_list<int> arts, break_arts::EntryFacts entry = {})
      : screen(entry) {
    for (const int art : arts) {
      host.unlocked[static_cast<std::size_t>(art)] = true;
    }
    OpenArtList(screen, host);
  }

  [[nodiscard]] const std::vector<break_arts::Row>& Rows() const {
    return host.created_rows.back().rows;
  }
  ScreenOutcome Choose(int row) { return ChooseRow(screen, host, row); }
};

constexpr int kCancelRow = -2;
constexpr int kQuitRow = -3;
}  // namespace

TEST_CASE("Break Arts screen lists View Arts when opened from the menu",
          "[menu-break-arts][menu-screen]") {
  const OpenScreen open({184, 185});
  REQUIRE(open.Rows().size() == 3);
  CHECK(open.Rows()[0].type == 0);
  CHECK(open.Rows()[2].name.value == open.host.view_name_offset);
  CHECK_FALSE(open.screen.Model().entry.shortcut);
}

TEST_CASE(
    "Break Arts screen keeps the shortcut and restrictions it entered "
    "with",
    "[menu-break-arts][menu-screen]") {
  OpenScreen open({184, 185}, {.shortcut = true, .action_restrictions = 0x100});
  REQUIRE(open.Rows().size() == 2);
  CHECK(open.Rows()[0].type == 1);
  CHECK(open.Rows()[1].type == 1);
  // Cancel from the shortcut quits the menu instead of returning to it.
  CHECK(open.Choose(kCancelRow) == ScreenOutcome::kRunning);
  CHECK(open.screen.Step() == break_arts::ScreenStep::kExit);
  CHECK(open.screen.Update(open.host) == ScreenOutcome::kClose);
}

TEST_CASE("Break Arts screen opens another category's arts",
          "[menu-break-arts][menu-screen]") {
  OpenScreen open({184, 189});
  // View Arts (the last row) opens the categories.
  CHECK(open.Choose(1) == ScreenOutcome::kRunning);
  CHECK(open.screen.Step() == break_arts::ScreenStep::kWeaponCategoryMenu);
  REQUIRE(open.screen.Update(open.host) == ScreenOutcome::kRunning);
  REQUIRE(open.Rows().size() == break_arts::kCategoryCount);
  CHECK(open.Choose(1) == ScreenOutcome::kRunning);
  CHECK(open.screen.Step() == break_arts::ScreenStep::kArtsInit);
  OpenArtList(open.screen, open.host);
  CHECK(open.host.created_rows.back().row_info == 0x20E);
  CHECK((open.Rows()[0].name ==
         break_arts::TextRef{break_arts::TextKind::kActionName, 189}));
}

TEST_CASE("Break Arts screen cancels its categories back to the arts list",
          "[menu-break-arts][menu-screen]") {
  OpenScreen open({184});
  CHECK(open.Choose(1) == ScreenOutcome::kRunning);
  REQUIRE(open.screen.Update(open.host) == ScreenOutcome::kRunning);
  CHECK(open.Choose(kCancelRow) == ScreenOutcome::kRunning);
  CHECK(open.screen.Step() == break_arts::ScreenStep::kArtsInit);
  CHECK(open.screen.Model().update_weapon_type == 1);
  CHECK(open.host.cleared_rows.back() == 1);
  CHECK(open.host.refusals.empty());
}

TEST_CASE("Break Arts screen suspends while its art runs",
          "[menu-break-arts][menu-screen]") {
  OpenScreen open({184});
  CHECK_FALSE(open.screen.Resume());
  CHECK(open.Choose(0) == ScreenOutcome::kRunning);
  CHECK(open.screen.SelectedAction() == 184);
  CHECK(open.screen.Update(open.host) == ScreenOutcome::kExecuteAction);
  CHECK(open.screen.Suspended());
  // A suspended screen does nothing until the framework resumes it.
  const std::size_t items = open.host.menu_items.size();
  CHECK(open.screen.Update(open.host) == ScreenOutcome::kRunning);
  CHECK(open.host.menu_items.size() == items);
}

TEST_CASE("Break Arts screen resumes at the art it used",
          "[menu-break-arts][menu-screen]") {
  OpenScreen open({184});
  CHECK(open.Choose(0) == ScreenOutcome::kRunning);
  REQUIRE(open.screen.Update(open.host) == ScreenOutcome::kExecuteAction);
  REQUIRE(open.screen.Resume());
  CHECK(open.screen.Step() == break_arts::ScreenStep::kArtsInitWithTitle);
  const std::size_t items = open.host.menu_items.size();
  open.host.cursor_memory = 0;
  REQUIRE(open.screen.Update(open.host) == ScreenOutcome::kRunning);
  // The header and the art title come back, then the rows at the used art.
  CHECK(open.host.menu_items.size() == items + 2);
  REQUIRE(open.screen.Update(open.host) == ScreenOutcome::kRunning);
  CHECK(open.host.created_rows.back().cursor_memory == 1);
}

TEST_CASE("Break Arts screen returns to the main menu once its rows settle",
          "[menu-break-arts][menu-screen]") {
  OpenScreen open({184});
  CHECK(open.Choose(kCancelRow) == ScreenOutcome::kRunning);
  CHECK(open.screen.Step() == break_arts::ScreenStep::kExitToMainMenu);
  open.host.rows_idle = false;
  CHECK(open.screen.Update(open.host) == ScreenOutcome::kRunning);
  open.host.rows_idle = true;
  CHECK(open.screen.Update(open.host) == ScreenOutcome::kReturn);
  CHECK(open.screen.Step() == break_arts::ScreenStep::kNone);
}

TEST_CASE("Break Arts screen closes the menu when quit",
          "[menu-break-arts][menu-screen]") {
  OpenScreen open({184});
  CHECK(open.Choose(kQuitRow) == ScreenOutcome::kRunning);
  CHECK(open.screen.Step() == break_arts::ScreenStep::kExit);
  const int dismissals = open.host.information_dismissals;
  CHECK(open.screen.Update(open.host) == ScreenOutcome::kClose);
  CHECK(open.host.information_dismissals == dismissals + 1);
  CHECK_FALSE(open.screen.Suspended());
}

TEST_CASE("Break Arts screen waits for busy rows while it starts",
          "[menu-break-arts][menu-screen]") {
  FakeHost host;
  host.unlocked[184] = true;
  host.rows_idle = false;
  break_arts::Screen screen({});
  for (int frame = 0; frame < 3; ++frame) {
    CHECK(screen.Update(host) == ScreenOutcome::kRunning);
    CHECK(screen.Step() == break_arts::ScreenStep::kInit);
  }
  CHECK(host.information_initializations == 0);
  CHECK(host.menu_items.empty());
  host.rows_idle = true;
  OpenArtList(screen, host);
  CHECK(host.information_initializations == 1);
}

namespace {
class Counted {
 public:
  Counted(int& destroyed, int value) : destroyed_(&destroyed), value_(value) {}
  Counted(const Counted&) = delete;
  Counted& operator=(const Counted&) = delete;
  Counted(Counted&&) = delete;
  Counted& operator=(Counted&&) = delete;
  ~Counted() { ++*destroyed_; }

  [[nodiscard]] int Value() const { return value_; }

 private:
  int* destroyed_;
  int value_;
};
}  // namespace

TEST_CASE("Owned screens replace their instance on entry",
          "[menu-break-arts][menu-screen]") {
  int destroyed = 0;
  VS::Menu::Framework::OwnedScreen<Counted> owned{
      VS::Menu::Framework::MenuProgram::kMenu1};
  CHECK_FALSE(owned.Active());
  CHECK(owned.Enter(destroyed, 1).Value() == 1);
  CHECK(owned.Enter(destroyed, 2).Value() == 2);
  CHECK(destroyed == 1);
  const Counted* current = owned.Get();
  REQUIRE(current != nullptr);
  CHECK(current->Value() == 2);
}

TEST_CASE("Owned screens are destroyed once",
          "[menu-break-arts][menu-screen]") {
  int destroyed = 0;
  {
    VS::Menu::Framework::OwnedScreen<Counted> owned{
        VS::Menu::Framework::MenuProgram::kMenu1};
    CHECK_FALSE(owned.Destroy());
    owned.Enter(destroyed, 1);
    CHECK(owned.Destroy());
    CHECK_FALSE(owned.Destroy());
    CHECK(destroyed == 1);
    CHECK(owned.Get() == nullptr);
    owned.Enter(destroyed, 2);
  }
  CHECK(destroyed == 2);
}

namespace {
std::vector<int> releasedValues;

void RecordRelease(Counted& screen) {
  releasedValues.push_back(screen.Value());
}
}  // namespace

TEST_CASE("Owned screens run their release contract before every end",
          "[menu-break-arts][menu-screen]") {
  releasedValues.clear();
  int destroyed = 0;
  VS::Menu::Framework::OwnedScreen<Counted> owned{
      VS::Menu::Framework::MenuProgram::kMenu7, RecordRelease};
  CHECK(owned.Program() == VS::Menu::Framework::MenuProgram::kMenu7);
  owned.Enter(destroyed, 1);
  owned.Enter(destroyed, 2);
  CHECK(releasedValues == std::vector{1});
  CHECK(owned.Destroy());
  CHECK(releasedValues == std::vector{1, 2});
  CHECK_FALSE(owned.Destroy());
  CHECK(destroyed == 2);
}

TEST_CASE("Owned screens ended with a named release skip their contract",
          "[menu-break-arts][menu-screen]") {
  releasedValues.clear();
  int destroyed = 0;
  VS::Menu::Framework::OwnedScreen<Counted> owned{
      VS::Menu::Framework::MenuProgram::kMenu7, RecordRelease};
  owned.Enter(destroyed, 3);
  int named = 0;
  CHECK(owned.DestroyWith([&](Counted& screen) { named = screen.Value(); }));
  CHECK(named == 3);
  CHECK(releasedValues.empty());
  CHECK_FALSE(owned.DestroyWith([&](Counted&) { named = 0; }));
  CHECK(named == 3);
  CHECK(destroyed == 1);
}

TEST_CASE("Break Arts screen re-enters with an empty model",
          "[menu-break-arts][menu-screen]") {
  FakeHost host;
  host.unlocked[184] = true;
  VS::Menu::Framework::OwnedScreen<break_arts::Screen> screens{
      VS::Menu::Framework::MenuProgram::kMenu1};
  OpenArtList(screens.Enter(break_arts::EntryFacts{}), host);
  const break_arts::Screen* opened = screens.Get();
  REQUIRE(opened != nullptr);
  CHECK(opened->Model().art_list.row_count == 2);
  const break_arts::Screen& again = screens.Enter(break_arts::EntryFacts{});
  CHECK(again.Step() == break_arts::ScreenStep::kInit);
  CHECK(again.Model().art_list.row_count == 0);
  CHECK(again.Model().update_weapon_type == 0);
}
