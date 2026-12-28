#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Menu/MagicMenusLive.hpp"
#include "Menu/MagicMenusTestWorld.hpp"
#include "Menu/MagicTerminal.hpp"
#include "Menu/MagicTerminalLive.hpp"

namespace {
namespace magic = VS::Menu::Magic;
namespace render = VS::Render;
using magic::SpellMenuState;
using magic::SpellMenuStep;
using magic::test::World;
using Entry = std::optional<int> (*)(unsigned int, SpellMenuState&,
                                     magic::MenuHost&);
constexpr std::array<Entry, 4> kEntries = {
    magic::UpdateWarlockMenu,
    magic::UpdateShamanMenu,
    magic::UpdateSorcererMenu,
    magic::UpdateEnchanterMenu,
};

SpellMenuState InputState(std::uint8_t action = 140) {
  SpellMenuState state;
  state.step = SpellMenuStep::kInput;
  state.available.count = 1;
  state.available.spells[0] = {0, action};
  return state;
}
SpellMenuState RankState() {
  SpellMenuState state;
  state.step = SpellMenuStep::kRanks;
  state.selection = 106;
  return state;
}
}  // namespace

TEST_CASE("F02604 reinitialization preserves unmodified school statics",
          "[magic-terminal][F02604]") {
  World world;
  auto state = RankState();
  state.blink = 15;
  CHECK(magic::UpdateWarlockMenu(2, state, world) == 0);
  CHECK(state.step == SpellMenuStep::kInit);
  CHECK(state.remember_cursor);
  CHECK(state.selection == 106);
  CHECK(state.blink == 15);
  CHECK((world.calls == std::vector<std::vector<std::int64_t>>{{1, 0, 1}}));
}

TEST_CASE("F02604 restricted partial rows keep original text and action order",
          "[magic-terminal][F02604]") {
  World world;
  SpellMenuState state;
  world.unlocked.fill(false);
  world.unlocked[world.ids[1]] = true;
  world.unlocked[world.ids[17]] = true;
  world.action_restrictions = 0x80;
  CHECK(magic::UpdateWarlockMenu(0, state, world) == 0);
  REQUIRE(world.rows.size() == 2);
  CHECK(world.rows[0].name_id == "text.magic.warlock.lightning-bolt");
  CHECK(world.rows[1].help_id == "text.magic.warlock.drain-mind.help");
  CHECK(world.rows[0].type == 1);
  CHECK(world.rows[1].type == 1);
  CHECK(state.available.spells[1].action_id == world.ids[17]);
}

TEST_CASE(
    "F02605 partial Shaman rows use action names and populated restrictions",
    "[magic-terminal][F02605]") {
  World world;
  SpellMenuState state;
  world.unlocked.fill(false);
  world.unlocked[world.ids[5]] = true;
  world.action_restrictions = 0xB7;
  CHECK(magic::UpdateShamanMenu(0, state, world) == 0);
  REQUIRE(world.rows.size() == 1);
  CHECK(world.style == 0x208);
  CHECK(world.rows[0].name_id.empty());
  CHECK(world.rows[0].action == world.ids[5]);
  CHECK(world.rows[0].help_id == "text.magic.shaman.surging-balm.help");
  CHECK(world.rows[0].type == 1);
}

TEST_CASE(
    "F02606 Sorcerer rows combine action flags without reserved global bits",
    "[magic-terminal][F02606]") {
  World world;
  SpellMenuState state;
  world.action_restrictions = 0x48;
  world.restrictions[world.ids[17]] = 0x80000000U;
  CHECK(magic::UpdateSorcererMenu(0, state, world) == 0);
  REQUIRE(world.rows.size() == 18);
  CHECK(world.style == 0x209);
  CHECK(world.rows.front().type == 0);
  CHECK(world.rows.back().type == 1);
  CHECK(world.rows.back().help_id == "text.magic.sorcerer.analyze.help");
}

TEST_CASE(
    "F02606 partial Sorcerer population applies global restrictions only to "
    "visible rows",
    "[magic-terminal][F02606]") {
  World world;
  SpellMenuState state;
  world.unlocked.fill(false);
  world.unlocked[world.ids[17]] = true;
  world.action_restrictions = 0xB7;
  CHECK(magic::UpdateSorcererMenu(0, state, world) == 0);
  REQUIRE(world.rows.size() == 1);
  CHECK(world.rows.front().type == 1);
  CHECK(world.rows.front().help_id == "text.magic.sorcerer.analyze.help");
  CHECK(state.available.count == 1);
  CHECK(state.available.spells.front().action_id == world.ids[17]);
}

TEST_CASE(
    "F02607 restricted Enchanter lists handle partial and empty populations",
    "[magic-terminal][F02607]") {
  World world;
  SpellMenuState state;
  world.unlocked.fill(false);
  const bool any = GENERATE(false, true);
  world.unlocked[world.ids[7]] = any;
  world.action_restrictions = 0xB7;
  CHECK(magic::UpdateEnchanterMenu(0, state, world) == 0);
  CHECK(world.rows.size() == (any ? 1U : 0U));
  CHECK(world.style == 0x20A);
  if (any) {
    CHECK(world.rows.front().type == 1);
    CHECK(world.rows.front().help_id == "text.magic.enchanter.aqua-guard.help");
  } else {
    CHECK_FALSE(magic::UpdateEnchanterMenu(0, state, world));
    CHECK(world.refusals.size() == 1);
  }
}

TEST_CASE("Magic schools gate animation and restore an unsigned cursor setting",
          "[magic-terminal][F02604][F02605][F02606][F02607]") {
  const auto index = GENERATE(0U, 1U, 2U, 3U);
  World world;
  SpellMenuState state;
  world.idle = false;
  world.cursor_setting = 255;
  CHECK(kEntries[index](2, state, world) == 0);
  CHECK(kEntries[index](0, state, world) == 0);
  CHECK(state.step == SpellMenuStep::kInit);
  world.shortcut = 255;
  CHECK(kEntries[index](0, state, world) == 0);
  CHECK(world.rows.size() == magic::kSpellCounts[index]);
  CHECK(world.cursor_at_create == 1);
  CHECK(world.cursor_setting == 255);
}

TEST_CASE("Magic schools refuse missing sources without publishing a list",
          "[magic-terminal][F02604][F02605][F02606][F02607]") {
  const auto index = GENERATE(0U, 1U, 2U, 3U);
  const auto failure = GENERATE(0, 1, 2, 3);
  World world;
  SpellMenuState state;
  world.id_count = failure == 0 ? 0 : world.ids.size();
  world.refuse_rows = failure == 1;
  world.refuse_action = failure == 2;
  world.refuse_flags = failure == 3;
  CHECK_FALSE(kEntries[index](0, state, world));
  CHECK(state.step == SpellMenuStep::kInit);
  CHECK(world.rows.empty());
  CHECK(world.refusals.size() == 1);
}

TEST_CASE("Magic schools restore cursor on a refused row publication",
          "[magic-terminal][F02604][F02605][F02606][F02607]") {
  const auto index = GENERATE(0U, 1U, 2U, 3U);
  World world;
  SpellMenuState state;
  state.remember_cursor = true;
  world.cursor_setting = 254;
  world.refuse_rows = true;
  CHECK_FALSE(kEntries[index](0, state, world));
  CHECK(world.cursor_setting == 254);
  CHECK(state.step == SpellMenuStep::kInit);
  CHECK(state.available.count == 0);
}

TEST_CASE(
    "Magic schools select unsigned high action IDs and wait before returning",
    "[magic-terminal][F02604][F02605][F02606][F02607]") {
  const auto index = GENERATE(0U, 1U, 2U, 3U);
  World world;
  auto state = InputState(255);
  world.selected_row = 0;
  CHECK(kEntries[index](0, state, world) == 0);
  CHECK(state.selection == 255);
  CHECK_FALSE(world.display_cost);
  world.idle = false;
  CHECK(kEntries[index](0, state, world) == 0);
  world.idle = true;
  CHECK(kEntries[index](0, state, world) == 255);
}

TEST_CASE("Magic schools preserve back and shortcut quit sentinels",
          "[magic-terminal][F02604][F02605][F02606][F02607]") {
  const auto index = GENERATE(0U, 1U, 2U, 3U);
  const bool shortcut = GENERATE(false, true);
  World world;
  auto state = InputState();
  world.selected_row = -2;
  world.shortcut = shortcut ? 255 : 0;
  CHECK(kEntries[index](0, state, world) == 0);
  CHECK(state.selection == (shortcut ? -2 : -1));
  CHECK(state.step == SpellMenuStep::kReturn);
  CHECK((world.calls[1] == std::vector<std::int64_t>{7, shortcut ? 40 : 0}));
  CHECK(world.calls.size() == (shortcut ? 4U : 2U));
}

TEST_CASE("Magic schools wrap selected-row addition before the signed branch",
          "[magic-terminal][F02604][F02605][F02606][F02607]") {
  const auto index = GENERATE(0U, 1U, 2U, 3U);
  World world;
  auto state = InputState();
  world.selected_row = std::numeric_limits<int>::max();
  CHECK(kEntries[index](0, state, world) == 0);
  CHECK(state.selection == std::numeric_limits<int>::min());
  CHECK(state.step == SpellMenuStep::kReturn);
  CHECK(kEntries[index](0, state, world) == std::numeric_limits<int>::min());
}

TEST_CASE(
    "Magic schools refuse stale selections and highlights outside populated "
    "rows",
    "[magic-terminal][F02604][F02605][F02606][F02607]") {
  const auto index = GENERATE(0U, 1U, 2U, 3U);
  const bool highlight = GENERATE(false, true);
  World world;
  auto state = InputState();
  world.selected_row = highlight ? -1 : 1;
  world.highlighted_row = -1;
  CHECK_FALSE(kEntries[index](0, state, world));
  CHECK(state.step == SpellMenuStep::kInput);
  CHECK(world.display_cost);
  CHECK(world.refusals.size() == 1);
}

TEST_CASE(
    "F02604 ranked spell preview and selection preserve variable cost flow",
    "[magic-terminal][F02604]") {
  World world;
  auto state = InputState(130);
  CHECK(magic::UpdateWarlockMenu(0, state, world) == 0);
  CHECK((world.calls.back() == std::vector<std::int64_t>{6, -130}));
  world.cursor.scroll = 255;
  world.selected_row = 0;
  CHECK(magic::UpdateWarlockMenu(0, state, world) == 0);
  CHECK(state.selection == 130);
  CHECK(state.step == SpellMenuStep::kInitRanks);
  CHECK(world.display_cost);
  CHECK((world.calls.back() == std::vector<std::int64_t>{1, 255, 2}));
}

TEST_CASE(
    "F02604 rank initialization clamps unsigned cursor to contiguous learned "
    "ranks",
    "[magic-terminal][F02604]") {
  const int count = GENERATE(2, 3, 4);
  World world;
  auto state = RankState();
  state.step = SpellMenuStep::kInitRanks;
  state.blink = 15;
  world.cursor.selected = 255;
  world.unlocked[108] = count >= 3;
  world.unlocked[109] = count != 3;
  CHECK(magic::UpdateWarlockMenu(0, state, world) == 0);
  CHECK(world.cursor.count == count);
  CHECK(world.cursor.selected == count - 1);
  CHECK(state.blink == 0);
  CHECK(state.step == SpellMenuStep::kRanks);
}

namespace {
void CheckRankLabels(const magic::RankPanel& panel) {
  REQUIRE(panel.labels.size() == 10);
  const auto& glyph = panel.labels.front();
  if (!glyph.material.native_texture) FAIL("unbound rank glyph");
  CHECK(glyph.material.native_texture->palette_row == 13);
  CHECK(glyph.material.native_texture->blend == render::BlendMode::kAdd);
  CHECK(glyph.material.semi_transparent);
  CHECK(glyph.corners[3].x - glyph.corners[0].x == 5);
  CHECK(glyph.corners[3].y - glyph.corners[0].y == 10);
}
}  // namespace

TEST_CASE(
    "F02604 ranks draw styled glyphs and complete arrow geometry without "
    "backpatches",
    "[magic-terminal][F02604]") {
  World world;
  auto state = RankState();
  state.blink = 15;
  CHECK(magic::UpdateWarlockMenu(0, state, world) == 0);
  CHECK(state.blink == 0);
  CheckRankLabels(world.panel);
  const auto& icons = world.panel.icons;
  REQUIRE(icons.size() == 6);
  CHECK(icons[2].corners[0] ==
        render::DrawCorner{160, 100, 0, 32, 96, 192, 112});
  CHECK(icons[2].corners[3] ==
        render::DrawCorner{192, 116, 0, 32, 96, 224, 128});
  CHECK(icons.back().corners[0] ==
        render::DrawCorner{224, 100, 128, 128, 128, 95, 48});
  CHECK(icons.back().corners[3] ==
        render::DrawCorner{240, 116, 128, 128, 128, 79, 64});
}

TEST_CASE(
    "F02604 rank confirm denial still permits bounded repeated navigation",
    "[magic-terminal][F02604]") {
  World world;
  auto state = RankState();
  world.input = {.confirm = true, .right = true, .left = true};
  world.restrictions[106] = 1;
  CHECK(magic::UpdateWarlockMenu(0, state, world) == 0);
  CHECK(world.cursor.selected == 0);
  CHECK(state.step == SpellMenuStep::kRanks);
  CHECK((world.calls[1] == std::vector<std::int64_t>{10, 2}));
  CHECK((world.calls.back() == std::vector<std::int64_t>{6, 106}));
}

TEST_CASE("F02604 rank quit has priority and clears the cost before returning",
          "[magic-terminal][F02604]") {
  World world;
  auto state = RankState();
  world.input = {.quit = true, .back = true, .confirm = true};
  CHECK(magic::UpdateWarlockMenu(0, state, world) == 0);
  CHECK(state.selection == -2);
  CHECK(state.step == SpellMenuStep::kReturn);
  CHECK_FALSE(world.display_cost);
  CHECK(world.panel.icons.empty());
}

TEST_CASE(
    "F02604 rank back flies out exactly the ten rank rows before rebuilding",
    "[magic-terminal][F02604]") {
  World world;
  auto state = RankState();
  world.input.back = true;
  CHECK(magic::UpdateWarlockMenu(0, state, world) == 0);
  CHECK(state.step == SpellMenuStep::kInit);
  REQUIRE(world.calls.size() == 11);
  CHECK((world.calls[1] == std::vector<std::int64_t>{11, 20}));
  CHECK((world.calls.back() == std::vector<std::int64_t>{11, 29}));
}

TEST_CASE("F02604 rank confirmation returns each actual learned action",
          "[magic-terminal][F02604]") {
  const auto rank = GENERATE(0U, 1U, 2U, 3U);
  World world;
  auto state = RankState();
  world.cursor = {static_cast<std::uint8_t>(rank), 4, 0};
  world.input.confirm = true;
  CHECK(magic::UpdateWarlockMenu(0, state, world) == 0);
  CHECK(state.selection == 106 + rank);
  CHECK(state.step == SpellMenuStep::kReturn);
  CHECK(magic::UpdateWarlockMenu(0, state, world) == 106 + rank);
}

TEST_CASE(
    "F02604 ranks explicitly refuse invalid state and unavailable rendering",
    "[magic-terminal][F02604]") {
  const int failure = GENERATE(0, 1, 2, 3, 4, 5);
  World world;
  auto state = RankState();
  world.cursor.selected = failure == 0 ? 255 : 0;
  world.cursor.count = failure == 1 ? 0 : 2;
  state.blink = failure == 2 ? 16 : 0;
  world.refuse_drawing = failure == 3;
  world.missing_font = failure == 4;
  world.rank_capacity = failure == 5 ? 1 : 256;
  CHECK_FALSE(magic::UpdateWarlockMenu(0, state, world));
  CHECK(world.refusals.size() == 1);
  CHECK(state.step == SpellMenuStep::kRanks);
  CHECK(world.panel.icons.empty());
  CHECK(world.panel.labels.empty());
  CHECK(state.blink == (failure == 2 ? 16 : 0));
}

TEST_CASE("F02600 inactive and unknown state bytes do not dispatch",
          "[magic-terminal][F02600]") {
  magic::ScreenState state{
      .step = static_cast<std::uint8_t>(GENERATE(0, 1, 2, 18, 255))};
  World world;
  const auto original = state.step;
  CHECK(magic::Update(state, world) ==
        VS::Menu::Framework::ScreenOutcome::kRunning);
  CHECK(state.step == original);
  CHECK(world.calls.empty());
}

TEST_CASE(
    "F02600 submenu uses locked descriptions and teleport save-point "
    "restrictions",
    "[magic-terminal][F02600]") {
  magic::ScreenState state{.step = 4};
  World world;
  world.schools[2] = false;
  world.teleport_availability = GENERATE(1, 2, 255);
  world.save_points[47] = 255;
  world.cursor_setting = 255;
  CHECK(magic::Update(state, world) ==
        VS::Menu::Framework::ScreenOutcome::kRunning);
  REQUIRE(world.rows.size() == 5);
  CHECK(world.rows[2].help_id == "text.magic.sorcerer.locked");
  CHECK(world.rows[2].type == 1);
  CHECK(world.rows[4].type == (world.teleport_availability == 2 ? 1 : 0));
  CHECK(world.rows[4].help_id == (world.teleport_availability == 2
                                      ? "text.teleport.disabled.help"
                                      : "text.teleport.help"));
  CHECK(world.cursor_setting == 255);
  CHECK(state.step == 5);
}

TEST_CASE("F02600 teleport description preserves repeated live-query ordering",
          "[magic-terminal][F02600]") {
  magic::ScreenState state{.step = 3};
  World world;
  world.teleport_availability = 2;
  world.at_save_point = {false, true, false};
  CHECK(magic::Update(state, world) ==
        VS::Menu::Framework::ScreenOutcome::kRunning);
  REQUIRE(world.rows.size() == 5);
  CHECK(world.rows.back().help_id == "text.teleport.disabled.help");
  CHECK(world.save_point_query == 2);
  CHECK(world.cursor_at_create == 0);
}

TEST_CASE("F02600 shortcuts publish their state before nested school calls",
          "[magic-terminal][F02600]") {
  const auto school = GENERATE(0U, 1U, 2U, 3U);
  magic::ScreenState state{.step = 3};
  World world;
  world.shortcut = static_cast<std::uint8_t>(school + 1);
  world.caller_state = &state.step;
  world.callback = [&](int code) {
    if (code == 17) {
      state.step = 200;
    }
  };
  CHECK(magic::Update(state, world) ==
        VS::Menu::Framework::ScreenOutcome::kRunning);
  CHECK(state.step == 200);
  CHECK(world.title == std::array{"text.magic.warlock", "text.magic.shaman",
                                  "text.magic.sorcerer", "text.magic.enchanter"}
                           .at(school));
  CHECK((world.calls.back() ==
         std::vector<std::int64_t>{17, school, 1, 7 + school * 2}));
}

TEST_CASE(
    "F02600 resumed schools publish the return state after their init call",
    "[magic-terminal][F02600]") {
  const auto school = GENERATE(0U, 1U, 2U, 3U);
  magic::ScreenState state{.step = static_cast<std::uint8_t>(6 + school * 2)};
  World world;
  world.caller_state = &state.step;
  world.callback = [&](int code) {
    if (code == 17) {
      state.step = 200;
    }
  };
  CHECK(magic::Update(state, world) ==
        VS::Menu::Framework::ScreenOutcome::kRunning);
  CHECK(state.step == 7 + school * 2);
  CHECK(world.title == std::array{"text.magic.warlock", "text.magic.shaman",
                                  "text.magic.sorcerer", "text.magic.enchanter"}
                           .at(school));
  CHECK((world.calls.back() ==
         std::vector<std::int64_t>{17, school, 2, 6 + school * 2}));
}

TEST_CASE("F02600 submenu selection routes all schools and teleport",
          "[magic-terminal][F02600]") {
  const auto row = GENERATE(0, 1, 2, 3, 4);
  magic::ScreenState state{.step = 5};
  World world;
  world.selected_row = row;
  world.caller_state = &state.step;
  CHECK(magic::Update(state, world) ==
        VS::Menu::Framework::ScreenOutcome::kRunning);
  CHECK(state.step == (row == 4 ? 14 : 7 + row * 2));
  CHECK(world.calls.back()[0] == (row == 4 ? 18 : 17));
}

TEST_CASE(
    "F02600 cancellation and wrapped selections preserve distinct exit flows",
    "[magic-terminal][F02600]") {
  const int selected = GENERATE(-1, -2, -3, std::numeric_limits<int>::max());
  magic::ScreenState state{.step = 5};
  World world;
  world.selected_row = selected;
  CHECK(magic::Update(state, world) ==
        VS::Menu::Framework::ScreenOutcome::kRunning);
  CHECK(state.step == (selected == -1 ? 5 : (selected == -3 ? 17 : 15)));
}

TEST_CASE(
    "F02600 confirmed spells keep nested writes and publish the school ability "
    "type",
    "[magic-terminal][F02600]") {
  const auto school = GENERATE(0U, 1U, 2U, 3U);
  magic::ScreenState state{.step = static_cast<std::uint8_t>(7 + school * 2)};
  World world;
  world.child_result = 255;
  CHECK(magic::Update(state, world) ==
        VS::Menu::Framework::ScreenOutcome::kRunning);
  CHECK(state.action == 255);
  CHECK(state.selection_kind == 7);
  CHECK(state.resume_step == 6 + school * 2);
  CHECK(state.step == 16);
}

TEST_CASE("F02600 school pending back and quit results do not execute actions",
          "[magic-terminal][F02600]") {
  magic::ScreenState state{
      .step = static_cast<std::uint8_t>(GENERATE(7, 9, 11, 13))};
  const auto before = state.step;
  World world;
  world.child_result = GENERATE(0, -1, -2, std::numeric_limits<int>::min());
  CHECK(magic::Update(state, world) ==
        VS::Menu::Framework::ScreenOutcome::kRunning);
  CHECK(
      state.step ==
      (world.child_result == 0 ? before : (world.child_result == -2 ? 17 : 4)));
}

TEST_CASE("F02600 execute outcome retains its resume state after readiness",
          "[magic-terminal][F02600]") {
  magic::ScreenState state{
      .step = 16, .action = 106, .selection_kind = 7, .resume_step = 6};
  World world;
  CHECK(magic::Update(state, world) ==
        VS::Menu::Framework::ScreenOutcome::kExecuteAction);
  CHECK(state.step == 0);
  CHECK(state.action == 106);
  CHECK(state.selection_kind == 7);
  CHECK(state.resume_step == 6);
}

TEST_CASE(
    "F02600 teleport keeps packed return bits and distinct selection kind",
    "[magic-terminal][F02600]") {
  magic::ScreenState state{.step = 14};
  World world;
  world.teleport_result = {
      .selection = 1,
      .destination = magic::TeleportDestination{.save_point = 0,
                                                .location = 0x1FF,
                                                .tile_x = 31,
                                                .tile_z = 31,
                                                .mp_cost = 0x1FFF}};
  CHECK(magic::Update(state, world) ==
        VS::Menu::Framework::ScreenOutcome::kRunning);
  CHECK(state.action ==
        magic::PackTeleportDestination(*world.teleport_result.destination));
  CHECK(state.selection_kind == 10);
  CHECK(state.step == 17);
}

TEST_CASE("F02600 exit gates retain state until rows are idle",
          "[magic-terminal][F02600]") {
  magic::ScreenState state{.step =
                               static_cast<std::uint8_t>(GENERATE(15, 16, 17))};
  const auto before = state.step;
  World world;
  world.idle = false;
  CHECK(magic::Update(state, world) ==
        VS::Menu::Framework::ScreenOutcome::kRunning);
  CHECK(state.step == before);
  world.idle = true;
  const auto outcome = magic::Update(state, world);
  REQUIRE(outcome);
  CHECK(
      *outcome ==
      (before == 15
           ? VS::Menu::Framework::ScreenOutcome::kReturn
           : (before == 16 ? VS::Menu::Framework::ScreenOutcome::kExecuteAction
                           : VS::Menu::Framework::ScreenOutcome::kClose)));
  CHECK(state.step == 0);
}

TEST_CASE("F02600 refuses malformed sources and does not mask child failures",
          "[magic-terminal][F02600]") {
  const int failure = GENERATE(0, 1, 2, 3, 4, 5);
  magic::ScreenState state{.step = static_cast<std::uint8_t>(
                               failure == 0 ? 3 : (failure < 3 ? 4 : 6))};
  World world;
  world.shortcut = failure == 0 ? 255 : 0;
  world.refuse_rows = failure == 1;
  world.teleport_availability = failure == 2 ? 1 : 0;
  world.save_point_count = failure == 2 ? 0 : world.save_points.size();
  world.refuse_header = failure == 3;
  world.refuse_title = failure == 4;
  world.refuse_child = failure == 5;
  const auto original = state.step;
  CHECK_FALSE(magic::Update(state, world));
  CHECK(state.step == original);
  CHECK(world.refusals.size() == 1);
}

TEST_CASE("Magic terminal keeps school state per owned screen",
          "[magic-terminal][menu-screen]") {
  magic::ScreenState first{.step = 3};
  magic::ScreenState second{.step = 3};
  World world;
  world.shortcut = 1;
  world.school_step_after_run = SpellMenuStep::kRanks;

  CHECK(magic::Update(first, world) ==
        VS::Menu::Framework::ScreenOutcome::kRunning);
  CHECK(first.step == 7);
  CHECK(first.schools[0].step == SpellMenuStep::kRanks);
  CHECK(second.schools[0].step == SpellMenuStep::kInit);
}

TEST_CASE("Magic terminal keeps teleport state per owned screen",
          "[magic-terminal][menu-screen]") {
  magic::ScreenState first{.step = 5};
  magic::ScreenState second{.step = 14};
  World first_world;
  first_world.selected_row = 4;
  first_world.teleport_step_after_run = magic::TeleportStep::kHandleInput;
  World second_world;

  CHECK(magic::Update(first, first_world) ==
        VS::Menu::Framework::ScreenOutcome::kRunning);
  CHECK(magic::Update(second, second_world) ==
        VS::Menu::Framework::ScreenOutcome::kRunning);
  CHECK(first.teleport.step == magic::TeleportStep::kHandleInput);
  CHECK(second.teleport.step == magic::TeleportStep::kInit);
}
