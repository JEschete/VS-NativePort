#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Battle/HudRenderingLiveFixture.hpp"
#include "Battle/StatusEffects.hpp"
#include "Content/MenuText.hpp"
#include "Core/Memory/Heap.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Input/ControllerLive.hpp"
#include "Menu/CommandTextFixture.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Score/GazetteRows.hpp"
#include "Menu/Score/GazetteRowsLive.hpp"
#include "Menu/Score/ScoreScreen.hpp"
#include "Render/Display.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/Frame.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/Render.hpp"
#include "TestSupport/CompactFontFixture.hpp"

// Contracts of the gazette's scrolling rows, top menu and unused menu
// wrappers (MENU9.PRG 238.c:54-267, 1430-1471).
namespace {
namespace score = VS::Menu::Score;
namespace fw = VS::Menu::Framework;
namespace r = VS::Render;

constexpr std::uint8_t kEnd = 0xFF;
constexpr std::uint8_t kSpacing = 0xFA;
constexpr std::uint16_t kArrowUv = 0x3000;

constexpr std::uint32_t Xy(std::uint32_t x, std::uint32_t y) {
  return (y << 16) | (x & 0xFFFFU);
}

struct RecordingRowHost final : score::ScrollableRowHost {
  int frame = 1;
  std::vector<score::ScrollArrowSprite> arrows;
  std::vector<std::pair<std::uint32_t, int>> glyphs;
  std::vector<r::DrawPolygon> panel;
  std::vector<std::string> refusals;

  int FrameBufferIndex() override { return frame; }
  std::span<const std::uint8_t> Text(const fw::MenuRow& row) override {
    return row.text;
  }
  void DrawScrollArrow(const score::ScrollArrowSprite& arrow) override {
    arrows.push_back(arrow);
  }
  int DrawGlyph(std::uint32_t character, int x) override {
    glyphs.emplace_back(character, x);
    return x + 7;
  }
  std::uint32_t GradientStopColor(std::uint32_t gradient,
                                  std::uint32_t color_index,
                                  int brightness) override {
    return ((gradient & 0xFFU) << 16) | (color_index << 8) |
           static_cast<std::uint32_t>(brightness);
  }
  void DrawScrollPanel(std::span<const r::DrawPolygon> draws) override {
    panel.assign(draws.begin(), draws.end());
  }
  void Refuse(const char* reason) override { refusals.emplace_back(reason); }
};

fw::MenuRow ScrollRow(int x, int is_scrollable) {
  fw::MenuRow row;
  row.state = fw::RowState::kIdle;
  row.x = static_cast<std::int16_t>(x);
  row.y = 80;
  row.w = 100;
  row.background_width = 3;
  row.gradient_state = 2;
  row.is_scrollable = static_cast<std::uint8_t>(is_scrollable);
  row.text[0] = 10;
  row.text[1] = kSpacing;
  row.text[2] = 5;
  row.text[3] = 11;
  row.text[4] = kEnd;
  return row;
}

TEST_CASE("RenderScrollableRow draws a scrolling-in row with its shadow",
          "[gazette-rows]") {
  RecordingRowHost host;
  score::ScrollableRowAnimation animation{.previous_frame_buffer = 0,
                                          .step = 3};
  fw::MenuRow row = ScrollRow(60, 1);
  score::RenderScrollableRow(host, animation, row);
  CHECK(animation == score::ScrollableRowAnimation{1, 4});
  REQUIRE(host.arrows.size() == 1);
  CHECK(host.arrows[0] ==
        score::ScrollArrowSprite{128, Xy(46, 76), Xy(16, 16), kArrowUv});
  CHECK(host.glyphs ==
        std::vector<std::pair<std::uint32_t, int>>{{10, 66}, {11, 78}});
  REQUIRE(host.panel.size() == 13);
  CHECK(host.panel[0].corners[0] == r::DrawCorner{60, 80, 32, 3, 6});
  CHECK(host.panel[0].corners[1] == r::DrawCorner{159, 80, 32, 3, 2});
  CHECK(host.panel[11].corners[0] == r::DrawCorner{60, 91, 120, 3, 6});
}

TEST_CASE("RenderScrollableRow draws a scrolling-in row's tile and reflection",
          "[gazette-rows]") {
  RecordingRowHost host;
  score::ScrollableRowAnimation animation{.previous_frame_buffer = 0,
                                          .step = 3};
  fw::MenuRow row = ScrollRow(60, 1);
  score::RenderScrollableRow(host, animation, row);
  REQUIRE(host.panel.size() == 13);
  CHECK(host.panel.back().corners.front() == r::DrawCorner{62, 92});
  CHECK(host.panel.back().corners.back() == r::DrawCorner{162, 94});
  CHECK(row.gradient_state == 1);
  CHECK(host.panel.back().underlay ==
        r::UnderlayShade{120, -8, r::ScreenRect{60, 80, 100, 12}, 256});
  CHECK(host.panel[0].material.dither == true);
  CHECK(host.panel[0].material.solid_blend == r::BlendMode::kAdd);
  CHECK(host.panel[0].material.semi_transparent);
}

TEST_CASE("RenderScrollableRow reverses a scrolling-out row past x 128",
          "[gazette-rows]") {
  RecordingRowHost host;
  host.frame = 0;
  score::ScrollableRowAnimation animation;
  fw::MenuRow row = ScrollRow(140, 2);
  row.gradient_state = 0;
  score::RenderScrollableRow(host, animation, row);
  CHECK(host.arrows.empty());
  CHECK(host.glyphs.front() == std::pair<std::uint32_t, int>{0x8000000AU, 146});
  REQUIRE(host.panel.size() == 12);
  CHECK(host.panel[0].corners[0] == r::DrawCorner{140, 80, 120, 3, 8});
  CHECK(host.panel[11].corners[1] == r::DrawCorner{239, 91, 32, 3, 0});
  CHECK(row.gradient_state == 0);
  CHECK(host.panel.back().underlay ==
        r::UnderlayShade{32, 8, r::ScreenRect{140, 80, 100, 12}, 0});
}

TEST_CASE("RenderScrollableRow steps the arrow once per frame and wraps at 12",
          "[gazette-rows]") {
  RecordingRowHost host;
  host.frame = 0;
  score::ScrollableRowAnimation animation{.previous_frame_buffer = 1,
                                          .step = 11};
  fw::MenuRow row = ScrollRow(60, 2);
  row.w = 0;
  score::RenderScrollableRow(host, animation, row);
  CHECK(animation == score::ScrollableRowAnimation{0, 0});
  score::RenderScrollableRow(host, animation, row);
  CHECK(animation == score::ScrollableRowAnimation{0, 0});
  REQUIRE(host.arrows.size() == 2);
  CHECK(host.arrows[0].position == Xy(46, 81));
  CHECK(host.arrows[0].uv == (kArrowUv | 0x10U));
  CHECK(host.panel.empty());
  CHECK(row.gradient_state == 2);
}

TEST_CASE("RenderScrollableRow keeps the unmasked arrow x of a row below 14",
          "[gazette-rows]") {
  RecordingRowHost host;
  score::ScrollableRowAnimation animation{.previous_frame_buffer = 1,
                                          .step = 0};
  fw::MenuRow row = ScrollRow(5, 1);
  score::RenderScrollableRow(host, animation, row);
  REQUIRE(host.arrows.size() == 1);
  CHECK(host.arrows[0].position == 0xFFFFFFF7U);
  row.state = fw::RowState::kSlideX;
  score::RenderScrollableRow(host, animation, row);
  CHECK(host.arrows.size() == 1);
}

TEST_CASE("RenderScrollableRow refuses text without an end and draws the rest",
          "[gazette-rows]") {
  RecordingRowHost host;
  score::ScrollableRowAnimation animation;
  fw::MenuRow row = ScrollRow(60, 1);
  row.text.fill(12);
  score::RenderScrollableRow(host, animation, row);
  CHECK(host.glyphs.size() == fw::kRowTextBytes);
  CHECK(host.refusals.size() == 1);
  CHECK(host.panel.size() == 13);
  row.text.fill(kSpacing);
  host.glyphs.clear();
  score::RenderScrollableRow(host, animation, row);
  CHECK(host.glyphs.empty());
  CHECK(host.refusals.size() == 2);
}

TEST_CASE("TopMenuCursorOf places short, early, late and middle rows",
          "[gazette-rows]") {
  using Cursor = score::TopMenuCursor;
  CHECK(score::TopMenuCursorOf(4, 3) == Cursor{3, 0});
  CHECK(score::TopMenuCursorOf(8, 20) == Cursor{20, 0});
  CHECK(score::TopMenuCursorOf(20, 7) == Cursor{7, 0});
  CHECK(score::TopMenuCursorOf(20, 12) == Cursor{1, 11});
  CHECK(score::TopMenuCursorOf(20, 19) == Cursor{8, 11});
  CHECK(score::TopMenuCursorOf(20, 11) == Cursor{4, 7});
  CHECK(score::TopMenuCursorOf(300, 299) == Cursor{8, 35});
  CHECK(score::TopMenuCursorOf(4, -3) == Cursor{253, 0});
}

struct RecordingMenuHost final : score::GazetteMenuHost {
  std::uint8_t gazette_row = 0;
  std::uint8_t cursor_row = 0;
  std::uint8_t setting = 0;
  std::int32_t selected = -1;
  std::int32_t idle_result = 0;
  std::vector<std::string> events;

  void ListTopMenuChoices() override { events.emplace_back("list"); }
  std::uint8_t GazetteRow() override { return gazette_row; }
  void SetTopMenuCursor(score::TopMenuCursor cursor) override {
    events.push_back(std::format("cursor {} {}", cursor.row, cursor.first_row));
  }
  std::uint8_t TopMenuCursorRow() override { return cursor_row; }
  std::uint8_t CursorMemorySetting() override { return setting; }
  void SetCursorMemorySetting(std::uint8_t value) override {
    events.push_back(std::format("setting {}", value));
  }
  void ShowRows(std::int32_t row_info,
                std::span<const std::int32_t> row_types) override {
    const bool plain = std::ranges::all_of(
        row_types, [](std::int32_t type) { return type == 0; });
    events.push_back(std::format("rows {:#x} {} {}", row_info, row_types.size(),
                                 plain ? "plain" : "typed"));
  }
  std::int32_t SelectedRow() override { return selected; }
  void ClearMenuExcept(std::int32_t row) override {
    events.push_back(std::format("clear {}", row));
  }
  void FlyOutAndHoist(std::int32_t row, std::int32_t offset) override {
    events.push_back(std::format("hoist {} {}", row, offset));
  }
  std::int32_t MenuRowsIdle() override {
    events.emplace_back("idle");
    return idle_result;
  }
  void Refuse(const char* reason) override {
    events.push_back(std::format("refuse {}", reason));
  }
};

TEST_CASE("RestoreTopMenuCursor forces the cursor memory around the rows",
          "[gazette-rows]") {
  RecordingMenuHost host;
  host.setting = 0;
  score::RestoreTopMenuCursor(host, 20, 15);
  CHECK(host.events == std::vector<std::string>{"cursor 4 11", "setting 1",
                                                "rows 0x101 20 plain",
                                                "setting 0"});
  host.events.clear();
  host.setting = 7;
  score::RestoreTopMenuCursor(host, 0, 0);
  CHECK(host.events == std::vector<std::string>{"cursor 0 0", "setting 1",
                                                "rows 0x101 0 plain",
                                                "setting 7"});
}

TEST_CASE("RestoreTopMenuCursor refuses counts outside 0-256",
          "[gazette-rows]") {
  RecordingMenuHost host;
  score::RestoreTopMenuCursor(host, -1, 0);
  score::RestoreTopMenuCursor(host, score::kMaxTopMenuRows + 1, 0);
  REQUIRE(host.events.size() == 2);
  CHECK(host.events[0].starts_with("refuse"));
  CHECK(host.events[1].starts_with("refuse"));
  host.events.clear();
  score::RestoreTopMenuCursor(host, score::kMaxTopMenuRows, 300);
  CHECK(host.events[0] == "cursor 53 247");
}

TEST_CASE("GetSelectedTopMenuRow clears on cancel and hoists a choice",
          "[gazette-rows]") {
  RecordingMenuHost host;
  host.cursor_row = 200;
  host.selected = -2;
  CHECK(score::GetSelectedTopMenuRow(host) == -2);
  host.selected = -1;
  CHECK(score::GetSelectedTopMenuRow(host) == -1);
  host.selected = 0;
  CHECK(score::GetSelectedTopMenuRow(host) == 0);
  CHECK(host.events == std::vector<std::string>{"clear 5", "hoist 200 1"});
}

TEST_CASE("UpdateTopMenu shows the choices then polls until one is chosen",
          "[gazette-rows]") {
  RecordingMenuHost host;
  host.gazette_row = 2;
  score::TopMenuState state{.step = 1, .selected = 9};
  CHECK(score::UpdateTopMenu(host, state, 1) == score::kTopMenuPending);
  CHECK(state == score::TopMenuState{1, 0});
  CHECK(host.events ==
        std::vector<std::string>{"list", "cursor 2 0", "setting 1",
                                 "rows 0x101 4 plain", "setting 0"});
  host.events.clear();
  CHECK(score::UpdateTopMenu(host, state, 0) == score::kTopMenuPending);
  CHECK(state == score::TopMenuState{1, -1});
  host.selected = 3;
  host.cursor_row = 3;
  CHECK(score::UpdateTopMenu(host, state, 0) == 3);
  CHECK(state == score::TopMenuState{1, 3});
  CHECK(host.events == std::vector<std::string>{"hoist 3 1"});
}

TEST_CASE("UpdateTopMenu stays pending past its steps and returns a cancel",
          "[gazette-rows]") {
  RecordingMenuHost host;
  score::TopMenuState state{.step = 2, .selected = 4};
  CHECK(score::UpdateTopMenu(host, state, 0) == score::kTopMenuPending);
  CHECK(host.events.empty());
  CHECK(state == score::TopMenuState{2, 4});
  state.step = 1;
  host.selected = -2;
  CHECK(score::UpdateTopMenu(host, state, 0) == -2);
  CHECK(host.events == std::vector<std::string>{"clear 5"});
}

TEST_CASE("ClearMenuExceptRow8 and PollMenuReady reach their menu helpers",
          "[gazette-rows]") {
  RecordingMenuHost host;
  score::ClearMenuExceptRow8(host);
  score::PollMenuReady(host);
  CHECK(host.events == std::vector<std::string>{"clear 8", "idle"});
}

TEST_CASE("GetSelectedTopMenuRow hoists the cursor row, not the chosen row",
          "[gazette-rows]") {
  RecordingMenuHost host;
  host.cursor_row = 1;
  host.selected = 3;
  CHECK(score::GetSelectedTopMenuRow(host) == 3);
  host.selected = -3;
  CHECK(score::GetSelectedTopMenuRow(host) == -3);
  CHECK(host.events == std::vector<std::string>{"hoist 1 1", "clear 5"});
}

TEST_CASE("PollMenuReady polls once and drops a busy or idle answer",
          "[gazette-rows]") {
  RecordingMenuHost host;
  host.idle_result = GENERATE(0, 1);
  score::PollMenuReady(host);
  CHECK(host.events == std::vector<std::string>{"idle"});
}

struct LiveRowFixture {
  hud_rendering_fixture::InterfaceScene scene;
  VS::Render::FrameScratch saved_frame = VS::Render::FrameScratchpad();
  void* saved_buffer = VS::Render::legacyPrimitiveBuffers[0];
  void* saved_table = VS::Render::legacyOrderingTables[0];
  int saved_framebuffer = VS::Render::frameBuf;
  score::ScrollableRowAnimation saved_animation =
      score::LiveScrollableRowAnimation();
  std::vector<std::uint32_t> storage = std::vector<std::uint32_t>(
      (0x20000 / sizeof(std::uint32_t)) + 2, 0xDEADBEEF);
  std::array<std::uint32_t, 8> ordering{};

  LiveRowFixture() {
    VS::Render::frameBuf = 0;
    VS::Render::legacyPrimitiveBuffers[0] = storage.data() + 1;
    VS::Render::legacyOrderingTables[0] = ordering.data();
    VS::Render::FrameScratchpad().overlay_ordering_table = ordering.data();
    scene.Open(ordering);
    VS::Render::FrameScratchpad().primitive_cursor = storage.data() + 1;
  }
  ~LiveRowFixture() {
    VS::Render::FrameScratchpad() = saved_frame;
    VS::Render::legacyPrimitiveBuffers[0] = saved_buffer;
    VS::Render::legacyOrderingTables[0] = saved_table;
    VS::Render::frameBuf = saved_framebuffer;
    score::LiveScrollableRowAnimation() = saved_animation;
  }
  LiveRowFixture(const LiveRowFixture&) = delete;
  LiveRowFixture& operator=(const LiveRowFixture&) = delete;
};

TEST_CASE("RenderLiveScrollableRow paints the arrow ahead of its shaded panel",
          "[gazette-rows-live]") {
  LiveRowFixture fixture;
  score::LiveScrollableRowAnimation() = {};
  fw::MenuRow row{};
  row.state = fw::RowState::kIdle;
  row.x = 60;
  row.y = 80;
  row.w = 100;
  row.is_scrollable = 1;
  row.gradient_state = 3;
  row.text[0] = kEnd;
  const std::uint64_t refused = score::LiveGazetteRowsRefusals();
  score::RenderLiveScrollableRow(&row);
  const auto items = render_tests::ListedItems();
  REQUIRE(items.size() == 14);
  const std::array layers{items.front().slot, items.back().slot};
  CHECK(layers == std::array<std::size_t, 2>{3, 4});
  CHECK(items.front().polygon.corners[0] ==
        r::DrawCorner{46, 75, 128, 128, 128, 0, 48});
  CHECK(items.back().polygon.underlay ==
        r::UnderlayShade{120, -8, r::ScreenRect{60, 80, 100, 12}, 256});
  CHECK(row.gradient_state == 2);
  CHECK(score::LiveScrollableRowAnimation() ==
        score::ScrollableRowAnimation{0, 0});
  CHECK(score::LiveGazetteRowsRefusals() == refused);
  CHECK(r::FrameScratchpad().primitive_cursor == fixture.storage.data() + 1);
}

TEST_CASE("RenderLiveScrollableRow refuses a null row or closed field",
          "[gazette-rows-live]") {
  LiveRowFixture fixture;
  fw::MenuRow row{};
  row.w = 10;
  row.text[0] = kEnd;
  const std::uint64_t refused = score::LiveGazetteRowsRefusals();
  score::RenderLiveScrollableRow(nullptr);
  static_cast<void>(r::GameFrameDrawList().Abandon());
  score::RenderLiveScrollableRow(&row);
  CHECK(score::LiveGazetteRowsRefusals() == refused + 2);
  CHECK(VS::Render::FrameScratchpad().primitive_cursor ==
        fixture.storage.data() + 1);
}

// The menu rows, cursor memory, settings, gazette row and top menu strings,
// with a game heap for the rows' text.
struct LiveMenuFixture {
  std::span<VS::Menu::Framework::MenuRow> saved_rows =
      VS::Menu::Framework::SessionWorkspace().rows;
  VS::Menu::Framework::MenuMemory saved_memory =
      VS::Menu::Framework::SessionMenuMemory();
  VS::Input::Settings saved_settings = VS::Input::LiveSettings();
  score::CursorMemory saved_cursor = VS::Battle::menu9CursorMemory;
  VS::test_support::CommandTextFixture catalog;
  VS::Render::ScopedLiveVariableFont font{
      VS::test_support::StockFonts().advances};
  score::TopMenuState saved_top_menu = score::LiveTopMenuState();
  alignas(VS::Core::Memory::kHeapUnitBytes)
      std::array<std::byte, VS::Core::Memory::kHeapUnitBytes * 256> arena{};
  VS::Core::Memory::ScopedLiveGameHeap heap{arena};
  std::array<fw::MenuRow, 40> rows{};
  const std::span<const std::string_view> text =
      std::span(VS::Content::kScoreChoices).first(score::kTopMenuChoiceCount);

  LiveMenuFixture() {
    VS::Menu::Framework::SessionWorkspace().rows = rows;
    VS::Input::LiveSettings().cursor_memory = 0;
    for (const auto id : text) {
      catalog.text["strings"][id] = "Choice";
    }
    catalog.Publish();
    score::LiveScrollableRowAnimation() = {};
    score::LiveTopMenuState() = {};
  }
  ~LiveMenuFixture() {
    if (fw::LiveSelectedRow() == -1) fw::CloseLiveRowsAndRememberCursor();
    VS::Menu::Framework::SessionWorkspace().rows = saved_rows;
    VS::Menu::Framework::SessionMenuMemory() = saved_memory;
    VS::Input::LiveSettings() = saved_settings;
    VS::Battle::menu9CursorMemory = saved_cursor;
    score::LiveTopMenuState() = saved_top_menu;
  }
  LiveMenuFixture(const LiveMenuFixture&) = delete;
  LiveMenuFixture& operator=(const LiveMenuFixture&) = delete;
};

TEST_CASE("RestoreLiveTopMenuCursor recalls the row and restores the setting",
          "[gazette-rows-live]") {
  LiveMenuFixture fixture;
  score::RestoreLiveTopMenuCursor(4, 2, fixture.text);
  CHECK(VS::Menu::Framework::SessionMenuMemory().cursor_memories[2] == 2);
  CHECK(VS::Menu::Framework::SessionMenuMemory().cursor_memories[3] == 0);
  CHECK(VS::Input::LiveSettings().cursor_memory == 0);
  CHECK(fw::LiveSelectedRow() == -1);
  CHECK(fw::LiveHighlightedRow() == 2);
}

TEST_CASE("RestoreLiveTopMenuCursor refuses missing text and bad counts",
          "[gazette-rows-live]") {
  LiveMenuFixture fixture;
  VS::Menu::Framework::SessionMenuMemory().cursor_memories[2] = 6;
  const std::uint64_t refused = score::LiveGazetteRowsRefusals();
  score::RestoreLiveTopMenuCursor(2, 1, {});
  score::RestoreLiveTopMenuCursor(-1, 1, fixture.text);
  CHECK(score::LiveGazetteRowsRefusals() == refused + 2);
  CHECK(VS::Menu::Framework::SessionMenuMemory().cursor_memories[2] == 6);
  CHECK(fixture.rows[10].state == fw::RowState::kInactive);
}

TEST_CASE("UpdateLiveTopMenu shows the choices and returns the chosen row",
          "[gazette-rows-live]") {
  LiveMenuFixture fixture;
  VS::Battle::menu9CursorMemory.gazette_row = 3;
  CHECK(score::UpdateLiveTopMenu(1) == score::kTopMenuPending);
  CHECK(score::LiveTopMenuState() == score::TopMenuState{1, 0});
  CHECK(VS::Menu::Framework::SessionMenuMemory().cursor_memories[2] == 3);
  CHECK(fw::LiveHighlightedRow() == 3);
  CHECK(fw::LiveSelectedRow() == -1);
  CHECK(score::UpdateLiveTopMenu(0) == score::kTopMenuPending);
  fw::CloseLiveRowsAndRememberCursor();
  CHECK(score::UpdateLiveTopMenu(0) == 3);
  CHECK(fixture.rows[13].state == fw::RowState::kSlideXy);
  CHECK(score::LiveTopMenuState().selected == 3);
}

TEST_CASE(
    "Score list owns four catalog roles until close and replaces them on "
    "reentry",
    "[gazette-rows-live]") {
  LiveMenuFixture fixture;
  const auto& labels = fw::SessionState().main_menu.list_text;
  REQUIRE(score::UpdateLiveTopMenu(1) == score::kTopMenuPending);
  REQUIRE(labels.size() == fixture.text.size());
  CHECK(labels.back().name == "text.menu.score.choice.encyclopedia");
  fw::CloseLiveRowsAndRememberCursor();
  CHECK(labels.empty());
  REQUIRE(score::UpdateLiveTopMenu(1) == score::kTopMenuPending);
  REQUIRE(labels.size() == fixture.text.size());
  CHECK(labels.front().name == "text.menu.score.choice.titles");
}

TEST_CASE("LiveSelectedTopMenuRow hoists the remembered cursor row",
          "[gazette-rows-live]") {
  LiveMenuFixture fixture;
  score::RestoreLiveTopMenuCursor(4, 1, fixture.text);
  CHECK(score::LiveSelectedTopMenuRow() == -1);
  fw::CloseLiveRowsAndRememberCursor();
  CHECK(score::LiveSelectedTopMenuRow() == 1);
  CHECK(fixture.rows[11].state == fw::RowState::kSlideXy);
  CHECK(fixture.rows[11].target0 == 180);
}

TEST_CASE("ClearLiveMenuExceptRow8 flies out every row but row 8",
          "[gazette-rows-live]") {
  LiveMenuFixture fixture;
  fixture.rows[7].state = fw::RowState::kIdle;
  fixture.rows[8].state = fw::RowState::kIdle;
  score::ClearLiveMenuExceptRow8();
  CHECK(fixture.rows[7].state == fw::RowState::kSlideX);
  CHECK(fixture.rows[7].target0 == 320);
  CHECK(fixture.rows[8].state == fw::RowState::kIdle);
}

TEST_CASE("ClearLiveMenuExceptRow8 flies out rows 0-31 but not action rows",
          "[gazette-rows-live]") {
  LiveMenuFixture fixture;
  fixture.rows[0].state = fw::RowState::kIdle;
  fixture.rows[31].state = fw::RowState::kIdle;
  fixture.rows[fw::kActionRowBase].state = fw::RowState::kIdle;
  score::ClearLiveMenuExceptRow8();
  CHECK(fixture.rows[0].state == fw::RowState::kSlideX);
  CHECK(fixture.rows[31].state == fw::RowState::kSlideX);
  CHECK(fixture.rows[fw::kActionRowBase].state == fw::RowState::kIdle);
  CHECK(fixture.rows[20].state == fw::RowState::kInactive);
}

TEST_CASE("PollLiveMenuReady only reads the rows", "[gazette-rows-live]") {
  LiveMenuFixture fixture;
  fixture.rows[3].state = fw::RowState::kSlideX;
  const auto before = fixture.rows;
  const std::uint64_t refused = score::LiveGazetteRowsRefusals();
  score::PollLiveMenuReady();
  CHECK(std::ranges::equal(std::as_bytes(std::span(before)),
                           std::as_bytes(std::span(fixture.rows))));
  CHECK(score::LiveGazetteRowsRefusals() == refused);
}
}  // namespace
