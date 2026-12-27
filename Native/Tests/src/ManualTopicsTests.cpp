#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/DataStore.hpp"
#include "Content/EventScript.hpp"
#include "Content/GameTextCodec.hpp"
#include "Content/HelpPage.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Extract/HelpPageConversion.hpp"
#include "Field/Manual.hpp"
#include "Input/ControllerLive.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Manual.hpp"
#include "Menu/ManualScreenLive.hpp"
#include "Menu/ManualTopics.hpp"
#include "Menu/ManualTopicsLive.hpp"
#include "Menu/MenuSessionRestore.hpp"
#include "Menu/TextBoxStateLive.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "Render/EncodedText.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/NativeTextLayout.hpp"
#include "TestSupport/CompactFontFixture.hpp"

// Contracts of the manual's topic menu and page text (MENUE.PRG 494.c:76-118,
// 450-475, 514-575): the topic rows and their remembered cursor, the
// selection poll, and the ten-line help pages handed to text box 0.
namespace {
namespace manual = VS::Menu::manual;
using manual::PageTextError;
using manual::TopicCursor;
using manual::TopicError;

class FakeTopicHost final : public manual::TopicMenuHost {
 public:
  std::vector<TopicCursor> cursors;
  std::uint8_t cursor_row = 0;
  std::uint8_t setting = 7;
  std::uint8_t setting_while_creating = 0;
  int creations = 0;
  std::int32_t created_count = 0;
  std::int32_t created_info = 0;
  std::vector<VS::Content::ManualTopicText> created_texts;
  std::vector<std::int32_t> created_types;
  std::int32_t next_row = -1;
  std::vector<std::int32_t> cleared;
  std::vector<std::array<std::int32_t, 2>> fly_outs;

  void SetTopicCursor(TopicCursor cursor) override {
    cursors.push_back(cursor);
    cursor_row = cursor.row;
  }
  [[nodiscard]] std::uint8_t TopicCursorRow() const override {
    return cursor_row;
  }
  [[nodiscard]] std::uint8_t CursorMemorySetting() const override {
    return setting;
  }
  void SetCursorMemorySetting(std::uint8_t value) override { setting = value; }
  void CreateRows(std::int32_t row_count, std::int32_t row_info,
                  std::span<const VS::Content::ManualTopicText> texts,
                  std::span<const std::int32_t> row_types) override {
    ++creations;
    setting_while_creating = setting;
    created_count = row_count;
    created_info = row_info;
    created_texts.assign(texts.begin(), texts.end());
    created_types.assign(row_types.begin(), row_types.end());
  }
  [[nodiscard]] std::int32_t SelectedRow() override { return next_row; }
  void ClearMenuExcept(std::int32_t row) override { cleared.push_back(row); }
  void FlyOutAndHoistSelection(std::int32_t row, std::int32_t offset) override {
    fly_outs.push_back({row, offset});
  }
};

auto TopicTable() { return manual::ManualTopics(); }

std::vector<std::byte> OriginalTopics() {
  auto strings = VS::Content::JsonDocument::object();
  for (const auto& topic : manual::ManualTopics()) {
    strings[topic.name] = "Name";
    strings[topic.description] = "Help";
  }
  auto bytes = VS::Extract::EncodeManualTopics(strings);
  if (!bytes) FAIL(bytes.error());
  return std::move(*bytes);
}

using Line = VS::Content::NativeText;
using Kind = VS::Content::TextTokenKind;

// `count` lines, each with a unique first letter.
std::vector<Line> Lines(int count) {
  std::vector<Line> lines;
  for (int line = 0; line < count; ++line) {
    lines.push_back(
        {{.identity = std::string(1, static_cast<char>('A' + line))},
         {.identity = "!"}});
  }
  return lines;
}

Line ExpectedPage(int first, int end) {
  std::string page;
  for (int line = first; line < end; ++line) {
    if (line != first) page += '\n';
    page += static_cast<char>('A' + line);
    page += '!';
  }
  auto parsed = VS::Content::ParseNativeText(page, "expected");
  if (!parsed) FAIL(parsed.error());
  return std::move(*parsed);
}

Line Composed(std::span<const Line> lines, std::int32_t scroll) {
  auto page = manual::ComposePageText(lines, scroll);
  if (!page) FAIL("Page refused");
  return std::move(*page);
}
}  // namespace

// --- Topic menu --------------------------------------------------------------

TEST_CASE("Topic cursor keeps short lists and top rows at the list top",
          "[manual-topics]") {
  CHECK(manual::TopicCursorFor(8, 7) == TopicCursor{.row = 7, .scroll = 0});
  CHECK(manual::TopicCursorFor(14, 7) == TopicCursor{.row = 7, .scroll = 0});
  CHECK(manual::TopicCursorFor(3, 200) == TopicCursor{.row = 200, .scroll = 0});
}

TEST_CASE("Topic cursor shows the last nine rows for rows in the last eight",
          "[manual-topics]") {
  CHECK(manual::TopicCursorFor(14, 8) == TopicCursor{.row = 3, .scroll = 5});
  CHECK(manual::TopicCursorFor(14, 13) == TopicCursor{.row = 8, .scroll = 5});
  CHECK(manual::TopicCursorFor(20, 12) == TopicCursor{.row = 1, .scroll = 11});
}

TEST_CASE("Topic cursor centres a middle row of a long list on row four",
          "[manual-topics]") {
  CHECK(manual::TopicCursorFor(20, 8) == TopicCursor{.row = 4, .scroll = 4});
  CHECK(manual::TopicCursorFor(20, 11) == TopicCursor{.row = 4, .scroll = 7});
}

TEST_CASE("Topic rows flag the last row and force cursor memory on",
          "[manual-topics]") {
  FakeTopicHost host;
  const auto topics = TopicTable();
  REQUIRE(manual::SetTopicRows(host, 3, 1, topics).has_value());
  CHECK(host.cursors == std::vector<TopicCursor>{{.row = 1, .scroll = 0}});
  CHECK(host.created_info == manual::kTopicRowInfo);
  CHECK(std::ranges::equal(host.created_texts, std::span(topics).first(3)));
  CHECK(host.created_types == std::vector<std::int32_t>{0, 0, 4});
  CHECK(host.setting_while_creating == 1);
  CHECK(host.setting == 7);
}

TEST_CASE("Topic rows refuse an empty list and missing strings untouched",
          "[manual-topics]") {
  FakeTopicHost host;
  const auto topics = TopicTable();
  const auto empty = manual::SetTopicRows(host, 0, 0, topics);
  REQUIRE_FALSE(empty.has_value());
  CHECK(empty.error() == TopicError::kNoRows);
  const auto short_strings =
      manual::SetTopicRows(host, 2, 0, std::span(topics).first(1));
  REQUIRE_FALSE(short_strings.has_value());
  CHECK(short_strings.error() == TopicError::kTooFewStrings);
  CHECK(host.cursors.empty());
  CHECK(host.creations == 0);
}

TEST_CASE("Topic selection leaves an undecided menu alone", "[manual-topics]") {
  FakeTopicHost host;
  host.next_row = -1;
  CHECK(manual::GetSelectedTopicRow(host) == -1);
  CHECK(host.cleared.empty());
  CHECK(host.fly_outs.empty());
}

TEST_CASE("Topic selection flies out a chosen row and clears a cancel",
          "[manual-topics]") {
  FakeTopicHost host;
  host.cursor_row = 6;
  host.next_row = 0;
  CHECK(manual::GetSelectedTopicRow(host) == 0);
  CHECK(host.fly_outs == std::vector<std::array<std::int32_t, 2>>{{6, 1}});
  host.next_row = -2;
  CHECK(manual::GetSelectedTopicRow(host) == -2);
  CHECK(host.cleared == std::vector<std::int32_t>{5});
  CHECK(host.fly_outs.size() == 1);
}

TEST_CASE("Topic strings pair each name with its description",
          "[manual-topics]") {
  const auto topics = VS::Extract::DecodeManualTopics(OriginalTopics());
  if (!topics) FAIL(topics.error());
  CHECK(topics->at("text.menu.manual.basic-controls.name") == "Name");
  CHECK(topics->at("text.menu.manual.basic-controls.description") == "Help");
  CHECK(topics->at("text.menu.manual.read-me.description") == "Help");
}

TEST_CASE("Topic strings refuse a short table and strings past it",
          "[manual-topics]") {
  auto table = OriginalTopics();
  CHECK_FALSE(VS::Extract::DecodeManualTopics(std::span(table).first(54)));
  table.at(41) = std::byte{0xFF};
  CHECK_FALSE(VS::Extract::DecodeManualTopics(table));
}

TEST_CASE("Topic strings refuse a string without a terminator",
          "[manual-topics]") {
  auto table = OriginalTopics();
  table.at(60) = std::byte{0x10};
  const auto unterminated = VS::Extract::DecodeManualTopics(table);
  REQUIRE_FALSE(unterminated);
  CHECK(unterminated.error().contains("basic-controls.name"));
}

TEST_CASE("Topic menu lists the rows once then polls the selection",
          "[manual-topics]") {
  FakeTopicHost host;
  manual::TopicMenuState state{.step = 9, .selected_row = 3};
  CHECK(manual::UpdateTopicMenu(state, true, TopicTable(), 13, host) == -1);
  CHECK(state.step == manual::kTopicStepSelectRow);
  CHECK(host.created_count == manual::kTopicCount);
  CHECK(std::ranges::equal(host.created_texts, manual::ManualTopics()));
  CHECK(host.cursors.back() == TopicCursor{.row = 8, .scroll = 5});
  CHECK(manual::UpdateTopicMenu(state, false, TopicTable(), 13, host) == -1);
  host.next_row = 4;
  CHECK(manual::UpdateTopicMenu(state, false, TopicTable(), 13, host) == 4);
  CHECK(state.selected_row == 4);
}

TEST_CASE("Topic menu returns a cancel and restarts on reentry",
          "[manual-topics]") {
  FakeTopicHost host;
  manual::TopicMenuState state{.step = manual::kTopicStepSelectRow};
  host.next_row = -2;
  CHECK(manual::UpdateTopicMenu(state, false, TopicTable(), 0, host) == -2);
  CHECK(host.cleared == std::vector<std::int32_t>{5});
  CHECK(manual::UpdateTopicMenu(state, true, TopicTable(), 0, host) == -1);
  CHECK(state.selected_row == 0);
  CHECK(host.creations == 1);
}

TEST_CASE("Topic menu does nothing past its selection step",
          "[manual-topics]") {
  FakeTopicHost host;
  manual::TopicMenuState state{.step = 2, .selected_row = 6};
  host.next_row = 1;
  CHECK(manual::UpdateTopicMenu(state, false, TopicTable(), 0, host) == -1);
  CHECK(state.step == 2);
  CHECK(state.selected_row == 6);
  CHECK(host.creations == 0);
}

TEST_CASE("Topic menu refuses an unlistable table before advancing",
          "[manual-topics]") {
  FakeTopicHost host;
  manual::TopicMenuState state;
  auto table = TopicTable();
  table[3].name.clear();
  const auto result = manual::UpdateTopicMenu(state, true, table, 0, host);
  REQUIRE_FALSE(result.has_value());
  CHECK(result.error() == TopicError::kInvalidTopic);
  CHECK(state.step == manual::kTopicStepListRows);
  CHECK(host.creations == 0);
}

// --- Page text ---------------------------------------------------------------

TEST_CASE("Last page offset rounds the line count up to whole pages",
          "[manual-topics]") {
  CHECK(manual::LastPageLineOffset(0) == 0);
  CHECK(manual::LastPageLineOffset(5) == 0);
  CHECK(manual::LastPageLineOffset(10) == 0);
  CHECK(manual::LastPageLineOffset(11) == 10);
  CHECK(manual::LastPageLineOffset(20) == 10);
  CHECK(manual::LastPageLineOffset(23) == 20);
  CHECK(manual::LastPageLineOffset(0xFFFF) == 65530);
  CHECK(manual::LastPageLineOffset(std::numeric_limits<std::size_t>::max()) ==
        2147483630);
}

TEST_CASE("A blank manual line still advances beside its illustration",
          "[manual-topics]") {
  Line page{{.identity = "A"}};
  REQUIRE(manual::AppendPageLine({}, page));
  CHECK(page.at(0).identity == "A");
  CHECK(page.at(1).kind == Kind::kNewline);
}

namespace {
// Original byte controls are now an offline oracle for the typed page.
std::vector<std::byte> RebuildPage(const Line& page) {
  const auto markup = VS::Content::FormatNativeText(page, "manual");
  if (!markup) FAIL(markup.error());
  const auto bytes = VS::Content::EncodeGameText(*markup, "manual");
  if (!bytes) FAIL(bytes.error());
  return *bytes;
}
}  // namespace

TEST_CASE("Encoded lines copy to the terminator and end with a newline",
          "[manual-topics]") {
  const std::array source{std::byte{0x10}, std::byte{0x11}, std::byte{0xE7},
                          std::byte{0x20}, std::byte{0x21}, std::byte{0x22}};
  const auto decoded = VS::Content::DecodeGameText(source, "manual");
  if (!decoded) FAIL(decoded.error());
  CHECK(decoded->consumed == 3);
  const auto tokens = VS::Content::ParseNativeText(decoded->markup, "manual");
  if (!tokens) FAIL(tokens.error());
  Line page;
  REQUIRE(manual::AppendPageLine(*tokens, page));
  CHECK(RebuildPage(page) ==
        std::vector<std::byte>{std::byte{0x10}, std::byte{0x11},
                               std::byte{0xE8}, std::byte{0xE7}});
}

TEST_CASE("Encoded lines copy a control code's operand even a terminator",
          "[manual-topics]") {
  const std::vector raw{std::byte{0xEC}, std::byte{0xE7}, std::byte{0xEB},
                        std::byte{0x05}, std::byte{0xE7}};
  const auto preserved = VS::Content::DecodeEventText(raw, "raw operand");
  if (!preserved) FAIL(preserved.error());
  CHECK(VS::Content::EncodeEventText(*preserved, "raw operand") == raw);
  const std::array spacing{std::byte{0xFA}, std::byte{0xE7}, std::byte{0xE7}};
  const auto decoded = VS::Content::DecodeGameText(spacing, "manual");
  if (!decoded) FAIL(decoded.error());
  const auto tokens = VS::Content::ParseNativeText(decoded->markup, "manual");
  if (!tokens) FAIL(tokens.error());
  Line page;
  REQUIRE(manual::AppendPageLine(*tokens, page));
  CHECK(RebuildPage(page) ==
        std::vector<std::byte>{std::byte{0xFA}, std::byte{0xE7},
                               std::byte{0xE8}, std::byte{0xE7}});
}

TEST_CASE("Encoded lines refuse an unterminated line and a split code",
          "[manual-topics]") {
  const std::array missing{std::byte{0x10}, std::byte{0x11}};
  const std::array split{std::byte{0x10}, std::byte{0xF0}};
  CHECK_FALSE(VS::Content::DecodeGameText(missing, "manual"));
  CHECK_FALSE(VS::Content::DecodeGameText(split, "manual"));
  CHECK_FALSE(VS::Content::DecodeEventText(split, "raw operand"));
}

TEST_CASE("Manual lines keep spacing and palette as distinct tokens",
          "[manual-topics]") {
  const Line source{{.kind = Kind::kSpacing, .identity = {}, .advance = 256},
                    {.kind = Kind::kPalette, .identity = {}, .palette = 2}};
  Line page;
  REQUIRE(manual::AppendPageLine(source, page));
  CHECK(page.at(0).advance == 256);
  CHECK(page.at(1).palette == 2);
  CHECK(page.at(2).kind == Kind::kNewline);
}

TEST_CASE("Unbound manual lines cannot partially overwrite a page",
          "[manual-topics]") {
  Line page;
  const Line line{{.identity = "A"},
                  {.kind = Kind::kArgument, .identity = "name"}};
  const auto result = manual::AppendPageLine(line, page);
  REQUIRE_FALSE(result);
  CHECK(result.error() == PageTextError::kInvalidLine);
  CHECK(page.empty());
}

TEST_CASE("Page text composes ten lines from the scroll position",
          "[manual-topics]") {
  const std::vector<Line> lines = Lines(12);
  CHECK(Composed(lines, 0) == ExpectedPage(0, 10));
  CHECK(Composed(lines, 1) == ExpectedPage(1, 11));
}

TEST_CASE("Page text stops a short final page at the last line",
          "[manual-topics]") {
  const std::vector<Line> lines = Lines(12);
  CHECK(Composed(lines, 10) == ExpectedPage(10, 12));
  CHECK(Composed(lines, 11) == ExpectedPage(11, 12));
}

TEST_CASE("Page text past the last line is an empty native page",
          "[manual-topics]") {
  const std::vector<Line> lines = Lines(3);
  for (const std::int32_t scroll :
       {3, 40, std::numeric_limits<std::int32_t>::max()}) {
    CHECK(Composed(lines, scroll).empty());
  }
  CHECK(Composed({}, 0).empty());
}

TEST_CASE("Page text past the last line is an empty terminated page",
          "[manual-topics]") {
  const auto lines = Lines(3);
  const std::vector expected{std::byte{0xE7}};
  for (const auto start : {3, 40, std::numeric_limits<std::int32_t>::max()}) {
    CHECK(RebuildPage(Composed(lines, start)) == expected);
  }
  CHECK(RebuildPage(Composed({}, 0)) == expected);
}

TEST_CASE("Page text refuses a negative scroll and an unterminated line",
          "[manual-topics]") {
  const auto lines = Lines(2);
  CHECK_FALSE(manual::ComposePageText(lines, -1));
  auto bytes = RebuildPage(Composed(lines, 1));
  bytes.pop_back();
  CHECK_FALSE(VS::Content::DecodeGameText(bytes, "manual"));
  CHECK(RebuildPage(Composed(lines, 2)) == std::vector{std::byte{0xE7}});
}
TEST_CASE("Page text refuses a negative scroll and embedded row breaks",
          "[manual-topics]") {
  std::vector<Line> lines = Lines(2);
  const auto negative = manual::ComposePageText(lines, -1);
  REQUIRE_FALSE(negative.has_value());
  CHECK(negative.error() == PageTextError::kNegativeScroll);
  lines[1].push_back({.kind = Kind::kNewline, .identity = {}});
  const auto invalid = manual::ComposePageText(lines, 0);
  REQUIRE_FALSE(invalid);
  CHECK(invalid.error() == PageTextError::kInvalidLine);
  CHECK(Composed(lines, 2).empty());
}

TEST_CASE("Page text composes pages past the original's 1024-byte buffer",
          "[manual-topics]") {
  Line long_line(150, VS::Content::TextToken{.identity = "A"});
  const std::vector<Line> lines(10, long_line);
  const auto page = Composed(lines, 0);
  REQUIRE(page.size() == 1509);
  CHECK(page.at(150).kind == Kind::kNewline);
  CHECK(page.back().identity == "A");
}

// --- Live bindings ----------------------------------------------------------

namespace {
struct LiveTopicFixture {
  VS::Input::Settings saved_settings = VS::Input::LiveSettings();
  VS::Menu::Framework::MenuMemory saved_memory =
      VS::Menu::Framework::SessionMenuMemory();
  menu_session_tests::SavedWorkspace saved_workspace;
  VS::Menu::Framework::TrackedItems saved_text =
      VS::Menu::Framework::SessionItemRows();
  int saved_selected =
      VS::Menu::Framework::SessionState().main_menu.selected_row;
  std::uint16_t saved_count =
      VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count;
  decltype(VS::Menu::Framework::SessionState().main_menu.list_text)
      saved_labels = VS::Menu::Framework::SessionState().main_menu.list_text;
  int saved_step = manual::topMenuState;
  int saved_row = manual::menuSelectedRow;
  std::uint16_t saved_manual = VS::Field::manualDisplayState.current_manual;
  alignas(VS::Core::Memory::kHeapUnitBytes)
      std::array<std::byte, VS::Core::Memory::kHeapUnitBytes * 768> arena{};
  VS::Core::Memory::ScopedLiveGameHeap heap{arena};
  struct {
    std::array<VS::Menu::Framework::MenuRow, 40> rows{};
    std::array<std::byte, 0x124> scratch{};
  } workspace;

  LiveTopicFixture() {
    VS::Menu::Framework::SessionWorkspace().rows = workspace.rows;
    VS::Menu::Framework::SessionItemRows() = {};
    VS::Menu::Framework::SessionMenuMemory() = {};
    VS::Input::LiveSettings().menu_flags = 0x3FF;
  }
  LiveTopicFixture(const LiveTopicFixture&) = delete;
  LiveTopicFixture& operator=(const LiveTopicFixture&) = delete;
  LiveTopicFixture(LiveTopicFixture&&) = delete;
  LiveTopicFixture& operator=(LiveTopicFixture&&) = delete;
  ~LiveTopicFixture() {
    ReleaseRows();
    VS::Input::LiveSettings() = saved_settings;
    VS::Menu::Framework::SessionMenuMemory() = saved_memory;
    VS::Menu::Framework::SessionItemRows() = saved_text;
    VS::Menu::Framework::SessionState().main_menu.selected_row = saved_selected;
    VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count =
        saved_count;
    VS::Menu::Framework::SessionState().main_menu.list_text =
        std::move(saved_labels);
    manual::topMenuState = saved_step;
    manual::menuSelectedRow = saved_row;
    VS::Field::manualDisplayState.current_manual = saved_manual;
  }

  static void ReleaseRows() {
    if (VS::Menu::Framework::SessionItemRows().items != nullptr) {
      VS::Core::Memory::FreeLiveFromHighEnd(
          VS::Menu::Framework::SessionItemRows().items);
      VS::Menu::Framework::SessionItemRows() = {};
    }
  }
};

struct LivePageFixture {
  VS::Render::ScopedLiveVariableFont variable{
      VS::test_support::StockFonts().advances};
  VS::Menu::TextBoxState saved_box = *VS::Menu::LiveTextBox(0);
  manual::LiveResources resources;

  LivePageFixture() { VS::Menu::LiveTextBox(0)->flags.speaker_texture = 32; }
  LivePageFixture(const LivePageFixture&) = delete;
  LivePageFixture& operator=(const LivePageFixture&) = delete;
  LivePageFixture(LivePageFixture&&) = delete;
  LivePageFixture& operator=(LivePageFixture&&) = delete;
  ~LivePageFixture() {
    VS::Menu::ClearLiveManualText();
    *VS::Menu::LiveTextBox(0) = saved_box;
  }

  void Load(std::vector<Line> lines) {
    resources.help_page = VS::Content::HelpPage{
        .lines = std::move(lines), .illustrations = {}, .diagram_lines = {}};
  }
};
}  // namespace

TEST_CASE("Live topic menu lists the module's topic rows then polls",
          "[manual-topics-live][extract]") {
  VS::Content::DataStore::ScopedOverride restore;
  const auto opened = VS::Content::DataStore::OpenShared("Native\\data");
  if (!opened) FAIL(opened.error());
  LiveTopicFixture fixture;
  VS::Field::manualDisplayState.current_manual = 10;
  CHECK(manual::LiveUpdateTopicMenu(1) == -1);
  CHECK(manual::topMenuState == 1);
  CHECK(VS::Menu::Framework::SessionMenuMemory().cursor_memories[4] == 5);
  CHECK(VS::Menu::Framework::SessionMenuMemory().cursor_memories[5] == 5);
  CHECK(VS::Input::LiveSettings().cursor_memory ==
        fixture.saved_settings.cursor_memory);
  REQUIRE(VS::Menu::Framework::SessionItemRows().items != nullptr);
  CHECK(manual::LiveUpdateTopicMenu(0) == -1);
  CHECK(manual::topMenuState == 1);
}

TEST_CASE("Live topic selection returns chosen and cancelled rows",
          "[manual-topics-live]") {
  LiveTopicFixture fixture;
  VS::Menu::Framework::SessionMenuMemory().cursor_memories[4] = 3;
  VS::Menu::Framework::SessionState().main_menu.selected_row = 2;
  manual::topMenuState = 1;
  CHECK(manual::LiveUpdateTopicMenu(0) == 2);
  CHECK(manual::menuSelectedRow == 2);
  VS::Menu::Framework::SessionState().main_menu.selected_row = -2;
  CHECK(manual::LiveGetSelectedTopicRow() == -2);
}

TEST_CASE("Live topic menu refuses an unterminated table as a cancel",
          "[manual-topics-live]") {
  LiveTopicFixture fixture;
  VS::Content::DataStore::ScopedOverride restore;
  auto table = OriginalTopics();
  table.resize(table.size() - 2);
  CHECK_FALSE(VS::Extract::DecodeManualTopics(table));
  manual::topMenuState = 0;
  const auto refusals = manual::LiveTopicRefusalCount();
  CHECK(manual::LiveUpdateTopicMenu(1) == -2);
  CHECK(manual::LiveTopicRefusalCount() == refusals + 1);
  CHECK(manual::topMenuState == 0);
  CHECK(VS::Menu::Framework::SessionItemRows().items == nullptr);
}

TEST_CASE("Live topic rows refuse strings outside the topic table",
          "[manual-topics-live]") {
  VS::Content::NativeTextCatalog catalog;
  catalog.strings["text.other.name"] = {{.identity = "X"}};
  const auto result = VS::Content::ValidateManualTopics(catalog);
  REQUIRE_FALSE(result);
  CHECK(result.error().contains("text.menu.manual.basic-controls.name"));
}

TEST_CASE("Live topic rows list strings inside the topic table",
          "[manual-topics-live][extract]") {
  VS::Content::DataStore::ScopedOverride restore;
  const auto opened = VS::Content::DataStore::OpenShared("Native\\data");
  if (!opened) FAIL(opened.error());
  LiveTopicFixture fixture;
  VS::Field::manualDisplayState.current_manual = 0;
  CHECK(manual::LiveUpdateTopicMenu(1) == -1);
  const auto& labels = VS::Menu::Framework::SessionState().main_menu.list_text;
  REQUIRE(labels.size() == 14);
  CHECK(labels.front().name == "text.menu.manual.basic-controls.name");
  CHECK(labels.back().help == "text.menu.manual.read-me.description");
  CHECK(VS::Menu::Framework::SessionItemRows().items != nullptr);
  CHECK(VS::Menu::Framework::SessionMenuMemory().cursor_memories[4] == 0);
}

TEST_CASE("Live page text hands the composed page to text box zero",
          "[manual-topics-live]") {
  LivePageFixture fixture;
  fixture.Load(Lines(12));
  manual::LiveCopyOwnedPageText(fixture.resources, 10);
  const auto* layout = VS::Menu::LiveManualText();
  if (!layout) FAIL("No manual layout");
  REQUIRE(layout->glyphs.size() == 4);
  CHECK(VS::Render::VariableLayoutCell(layout->glyphs.front()) ==
        VS::Content::VariableFontCell("K"));
  CHECK(VS::Menu::LiveTextBox(0)->text == nullptr);
  CHECK(VS::Menu::LiveTextBox(0)->speed == 1);
}

TEST_CASE("Live page text refuses a missing help page untouched",
          "[manual-topics-live]") {
  LivePageFixture fixture;
  const char* before = VS::Menu::LiveTextBox(0)->text;
  const auto refusals = manual::LiveTopicRefusalCount();
  manual::LiveCopyOwnedPageText(fixture.resources, 0);
  CHECK(manual::LiveTopicRefusalCount() == refusals + 1);
  CHECK(VS::Menu::LiveTextBox(0)->text == before);
  CHECK(VS::Menu::LiveManualText() == nullptr);
}

TEST_CASE(
    "Manual layout keeps wide spacing and blank rows without moving diagrams",
    "[manual-topics-live][manual-native-text]") {
  LivePageFixture fixture;
  const Line wide{{.kind = Kind::kSpacing, .identity = {}, .advance = 256},
                  {.kind = Kind::kPalette, .identity = {}, .palette = 2},
                  {.identity = "A"}};
  fixture.Load({wide, {}, {{.identity = "B"}}});
  manual::LiveCopyOwnedPageText(fixture.resources, 0);
  const auto* layout = VS::Menu::LiveManualText();
  if (!layout) FAIL("No manual layout");
  REQUIRE(layout->glyphs.size() == 2);
  CHECK(layout->glyphs.front().x == 256);
  CHECK(layout->glyphs.back().y == 26);
  CHECK(layout->glyphs.back().palette == 2);
  fixture.Load({Line(60, VS::Content::TextToken{.identity = "B"})});
  const auto refused = manual::LiveTopicRefusalCount();
  manual::LiveCopyOwnedPageText(fixture.resources, 0);
  CHECK(manual::LiveTopicRefusalCount() == refused + 1);
  CHECK(VS::Menu::LiveManualText() == layout);
  std::array<char, 1> other{static_cast<char>(VS::Render::kTextTerminator)};
  VS::Menu::SetLiveTextBoxText(0, other.data());
  CHECK(VS::Menu::LiveManualText() == nullptr);
}

TEST_CASE("Live page text refuses a negative scroll position untouched",
          "[manual-topics-live]") {
  LivePageFixture fixture;
  fixture.Load(Lines(23));
  const char* before = VS::Menu::LiveTextBox(0)->text;
  const auto refusals = manual::LiveTopicRefusalCount();
  manual::LiveCopyOwnedPageText(fixture.resources, -10);
  CHECK(manual::LiveTopicRefusalCount() == refusals + 1);
  CHECK(VS::Menu::LiveTextBox(0)->text == before);
  CHECK(VS::Menu::LiveManualText() == nullptr);
}
