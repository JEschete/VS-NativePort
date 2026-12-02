// Hand-maintained (tools/port/owned.csv).
// Live binding for the manual's topic menu and page text (ManualTopics.cpp):
// the topic string table, the menu framework's rows and cursor memory, the
// help text file on the game heap and text box 0.
#include "Menu/ManualTopicsLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "Core/Log.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Field/Manual.hpp"
#include "Input/ControllerLiveState.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Manual.hpp"
#include "Menu/ManualScreenLive.hpp"
#include "Menu/ManualTopics.hpp"
#include "Menu/TextBoxStateLive.hpp"

namespace VS::Menu::manual {
namespace {
constexpr std::uint32_t kRefusalLogLimit = 16;
constexpr std::uint32_t kRefusalLogInterval = 1024;
// D_800F4EE8.cursorMemories: the manual's list cursor row and first row.
constexpr std::size_t kCursorRowMemory = 4;
constexpr std::size_t kCursorScrollMemory = 5;
constexpr int kTopicMenuCancelled = -2;
constexpr int kTextBox = 0;
std::uint64_t refusals = 0;
LiveResources compatibilityResources;

void Refuse(std::string_view reason) {
  ++refusals;
  if (refusals <= kRefusalLogLimit || refusals % kRefusalLogInterval == 0) {
    VS::Core::LogWarn("menu.manual", "{} (refusal {})", reason, refusals);
  }
}

std::span<const std::uint16_t> TopicTable() {
  return std::span<const std::uint16_t>(menuTextTable);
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
    return static_cast<std::uint8_t>(VS::Input::settings.cursor_memory);
  }
  void SetCursorMemorySetting(std::uint8_t value) override {
    VS::Input::settings.cursor_memory = static_cast<char>(value);
  }
  void CreateRows(std::int32_t row_count, std::int32_t row_info,
                  std::span<const std::uint32_t> text_offsets,
                  std::span<const std::int32_t> row_types) override {
    auto* const table = reinterpret_cast<char*>(menuTextTable);
    std::vector<char*> strings;
    strings.reserve(text_offsets.size());
    for (const std::uint32_t offset : text_offsets) {
      // The cores only hand over offsets they checked against the table.
      strings.push_back(
          table + std::min<std::size_t>(offset, TopicTable().size_bytes() - 1));
    }
    const auto count = static_cast<std::size_t>(std::max(row_count, 0));
    Framework::CreateMenuRows(
        framework_, row_count, row_info,
        Framework::LegacyRowTexts(strings.data(), count),
        row_types.first(std::min(count, row_types.size())));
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

// The topic table byte offsets of `strings`, or nothing when one lies
// outside the table.
std::optional<std::vector<std::uint32_t>> TopicStringOffsets(
    char* const* strings, std::size_t count) {
  if (strings == nullptr) {
    return std::nullopt;
  }
  const auto table = std::as_bytes(TopicTable());
  const auto begin = reinterpret_cast<std::uintptr_t>(table.data());
  std::vector<std::uint32_t> offsets;
  offsets.reserve(count);
  for (const char* text : std::span(strings, count)) {
    const auto address = reinterpret_cast<std::uintptr_t>(text);
    if (address < begin || address - begin >= table.size()) {
      return std::nullopt;
    }
    offsets.push_back(static_cast<std::uint32_t>(address - begin));
  }
  return offsets;
}

// The loaded help text file, from its start to the end of its heap payload.
std::optional<std::span<const std::uint8_t>> HelpText(
    const LiveResources& resources) {
  const auto* first = reinterpret_cast<const std::byte*>(resources.help_text);
  if (first == nullptr) {
    return std::nullopt;
  }
  const auto payload = Core::Memory::LivePayloadContaining(first);
  if (!payload.has_value()) {
    return std::nullopt;
  }
  const std::byte* end = payload->data() + payload->size();
  if (first < payload->data() || first >= end) {
    return std::nullopt;
  }
  return std::span(reinterpret_cast<const std::uint8_t*>(first),
                   static_cast<std::size_t>(end - first));
}

std::string_view PageRefusal(PageTextError error) {
  switch (error) {
    case PageTextError::kNegativeScroll:
      return "Manual page scroll position is negative";
    case PageTextError::kShortHelpText:
      return "Manual help text ends before its line count";
    case PageTextError::kLineOutsideText:
      return "Manual help line lies past its help text";
    case PageTextError::kUnterminatedLine:
      return "Manual help line runs past its help text";
    case PageTextError::kPageOverflow:
      return "Manual page text overflows its buffer";
  }
  return "Manual page text refused";
}
}  // namespace

// decomp: MENUE.PRG setMenuRows (src/MENU/MENUE.PRG/494.c:82; was
// _setMenuRows).
void LiveSetTopicRows(int row_count, int highlighted_row, char** strings) {
  if (row_count < 1) {
    Refuse("Manual topic list has no rows");
    return;
  }
  const auto offsets =
      TopicStringOffsets(strings, static_cast<std::size_t>(row_count) * 2);
  if (!offsets.has_value()) {
    Refuse("Manual topic strings lie outside the topic table");
    return;
  }
  Framework::WithLiveContext([&](Framework::Context& framework) {
    LiveTopicMenuHost host(framework);
    if (!SetTopicRows(host, row_count, highlighted_row, *offsets).has_value()) {
      Refuse("Manual topic rows refused");
    }
  });
}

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
  LiveTopicMenuHost host(framework);
  const auto result =
      UpdateTopicMenu(state, init != 0, TopicTable(),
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

// decomp: MENUE.PRG getRoundedLineCount (src/MENU/MENUE.PRG/494.c:518; was
// _getRoundedLineCount).
int LiveLastOwnedPageLineOffset(const LiveResources& resources) {
  const auto help_text = HelpText(resources);
  if (!help_text.has_value()) {
    Refuse("Manual help text is outside the game heap");
    return 0;
  }
  const auto line_count = HelpLineCount(*help_text);
  if (!line_count.has_value()) {
    Refuse(PageRefusal(line_count.error()));
    return 0;
  }
  return LastPageLineOffset(*line_count);
}

int LiveLastPageLineOffset() {
  compatibilityResources.help_text = helpText;
  return LiveLastOwnedPageLineOffset(compatibilityResources);
}

// decomp: MENUE.PRG copyNextPageText (src/MENU/MENUE.PRG/494.c:535; was
// _copyNextPageText).
void LiveCopyOwnedPageText(LiveResources& resources,
                           std::int32_t scroll_position) {
  const auto help_text = HelpText(resources);
  if (!help_text.has_value()) {
    Refuse("Manual help text is outside the game heap");
    return;
  }
  std::array<std::uint8_t, kPageTextCapacity> page{};
  const auto length = ComposePageText(*help_text, scroll_position, page);
  if (!length.has_value()) {
    Refuse(PageRefusal(length.error()));
    return;
  }
  resources.page_text = page;
  SetLiveTextBoxText(kTextBox,
                     reinterpret_cast<char*>(resources.page_text.data()));
}

void LiveCopyPageText() {
  compatibilityResources.help_text = helpText;
  LiveCopyOwnedPageText(compatibilityResources, scrollPosition);
}

std::uint64_t LiveTopicRefusalCount() { return refusals; }
}  // namespace VS::Menu::manual
