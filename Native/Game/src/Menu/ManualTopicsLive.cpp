// Hand-maintained (tools/port/owned.csv).
// Live binding for the manual's topic menu and page text (ManualTopics.cpp):
// the topic catalog, the menu framework's rows and cursor memory, the
// loaded help page and text box 0.
#include "Menu/ManualTopicsLive.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/HelpPage.hpp"
#include "Core/Log.hpp"
#include "Field/Manual.hpp"
#include "Input/ControllerLive.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Manual.hpp"
#include "Menu/ManualScreenLive.hpp"
#include "Menu/ManualTopics.hpp"
#include "Menu/TextBoxTextLive.hpp"
#include "Menu/VariableText.hpp"
#include "Render/EncodedTextLive.hpp"
#include "Render/NativeTextLayout.hpp"

namespace VS::Menu::manual {
namespace {
constexpr std::uint32_t kRefusalLogLimit = 16;
constexpr std::uint32_t kRefusalLogInterval = 1024;
// D_800F4EE8.cursorMemories: the manual's list cursor row and first row.
constexpr std::size_t kCursorRowMemory = 4;
constexpr std::size_t kCursorScrollMemory = 5;
constexpr int kTopicMenuCancelled = -2;
std::uint64_t refusals = 0;

void Refuse(std::string_view reason) {
  ++refusals;
  if (refusals <= kRefusalLogLimit || refusals % kRefusalLogInterval == 0) {
    VS::Core::LogWarn("menu.manual", "{} (refusal {})", reason, refusals);
  }
}

class LiveTopicMenuHost final : public TopicMenuHost {
 public:
  explicit LiveTopicMenuHost(Framework::Context& framework)
      : framework_(framework) {}

  void SetTopicCursor(TopicCursor cursor) override {
    VS::Menu::Framework::SessionMenuMemory().cursor_memories[kCursorRowMemory] =
        cursor.row;
    VS::Menu::Framework::SessionMenuMemory()
        .cursor_memories[kCursorScrollMemory] = cursor.scroll;
  }
  [[nodiscard]] std::uint8_t TopicCursorRow() const override {
    return VS::Menu::Framework::SessionMenuMemory()
        .cursor_memories[kCursorRowMemory];
  }
  [[nodiscard]] std::uint8_t CursorMemorySetting() const override {
    return static_cast<std::uint8_t>(VS::Input::LiveSettings().cursor_memory);
  }
  void SetCursorMemorySetting(std::uint8_t value) override {
    VS::Input::LiveSettings().cursor_memory = static_cast<char>(value);
  }
  void CreateRows(std::int32_t row_count, std::int32_t row_info,
                  std::span<const Content::ManualTopicText> texts,
                  std::span<const std::int32_t> row_types) override {
    std::vector<Framework::RowText> rows;
    rows.reserve(texts.size());
    for (const auto& topic : texts) {
      rows.push_back({.name = {},
                      .description = {},
                      .name_id = topic.name,
                      .help_id = topic.description});
    }
    Framework::CreateMenuRows(framework_, row_count, row_info, rows, row_types);
  }
  [[nodiscard]] std::int32_t SelectedRow() override {
    return Framework::GetSelectedRow(framework_);
  }
  void ClearMenuExcept(std::int32_t row) override {
    Framework::ClearMenuExcept(framework_, row);
  }
  void FlyOutAndHoistSelection(std::int32_t row, std::int32_t offset) override {
    Framework::FlyOutRowsAndHoistSelection(framework_, row, offset);
  }

 private:
  Framework::Context& framework_;
};

std::string_view PageRefusal(PageTextError error) {
  switch (error) {
    case PageTextError::kNegativeScroll:
      return "Manual page scroll position is negative";
    case PageTextError::kInvalidLine:
      return "Manual help line has a line break or unbound argument";
  }
  return "Manual page text refused";
}
}  // namespace

// decomp: MENUE.PRG setMenuRows (src/MENU/MENUE.PRG/494.c:82; was
// _setMenuRows).
// LiveTopicMenuHost now creates these rows without a registered char** adapter.

// decomp: MENUE.PRG getSelectedRow (src/MENU/MENUE.PRG/494.c:110; was
// _getSelectedRow).
int LiveGetSelectedTopicRow() {
  return Framework::WithLiveContext([](Framework::Context& framework) {
    LiveTopicMenuHost host(framework);
    return GetSelectedTopicRow(host);
  });
}

// decomp: MENUE.PRG topMenu (src/MENU/MENUE.PRG/494.c:454; was _topMenu).
int LiveUpdateOwnedTopicMenu(Framework::Context& framework,
                             TopicMenuState& state, int init) {
  if (init != 0 || state.step == kTopicStepListRows) {
    const auto* catalog = framework.host.TextCatalog();
    if (!catalog) {
      Refuse("Manual topics need the shared text catalog");
      return kTopicMenuCancelled;
    }
    if (auto valid = Content::ValidateManualTopics(*catalog); !valid) {
      Refuse(valid.error());
      return kTopicMenuCancelled;
    }
  }
  LiveTopicMenuHost host(framework);
  const auto result =
      UpdateTopicMenu(state, init != 0, ManualTopics(),
                      VS::Field::manualDisplayState.current_manual, host);
  if (!result.has_value()) {
    Refuse("Manual topic table cannot be listed");
    return kTopicMenuCancelled;
  }
  return *result;
}

int LiveUpdateTopicMenu(int init) {
  return Framework::WithLiveContext([init](Framework::Context& framework) {
    return LiveUpdateCompatibilityTopicMenu(framework, init);
  });
}

int LiveUpdateCompatibilityTopicMenu(Framework::Context& framework, int init) {
  TopicMenuState state{.step = topMenuState, .selected_row = menuSelectedRow};
  const int result = LiveUpdateOwnedTopicMenu(framework, state, init);
  topMenuState = state.step;
  menuSelectedRow = state.selected_row;
  return result;
}

// decomp: MENUE.PRG copyNextPageText (src/MENU/MENUE.PRG/494.c:535; was
// _copyNextPageText).
void LiveCopyOwnedPageText(LiveResources& resources,
                           std::int32_t scroll_position) {
  if (!resources.help_page.has_value()) {
    Refuse("Manual page text has no help page");
    return;
  }
  auto page = ComposePageText(resources.help_page->lines, scroll_position);
  if (!page.has_value()) {
    Refuse(PageRefusal(page.error()));
    return;
  }
  if (std::ranges::none_of(*page, [](const auto& token) {
        return token.kind == Content::TextTokenKind::kGlyph;
      })) {
    StartLiveManualText({});
    return;
  }
  auto font = VariableTextFont("manual", *page,
                               Render::LiveVariableFontGlyphWidths(), true);
  if (!font) {
    Refuse(font.error());
    return;
  }
  // Text starts at x=13. Diagram positions refer to these ten fixed rows.
  constexpr double kPageWidth = 307;
  const auto rows =
      1 + std::ranges::count(*page, Content::TextTokenKind::kNewline,
                             &Content::TextToken::kind);
  const auto height = static_cast<double>(rows * font->line_height);
  auto layout = Render::LayoutNativeText(*page, *font, {kPageWidth, height, 1});
  if (!layout) {
    Refuse(layout.error());
    return;
  }
  StartLiveManualText(std::move(*layout));
}

std::uint64_t LiveTopicRefusalCount() { return refusals; }
}  // namespace VS::Menu::manual
