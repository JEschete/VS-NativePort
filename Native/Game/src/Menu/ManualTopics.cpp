// Hand-maintained (tools/port/owned.csv).
// The manual's topic menu and page text (MENUE.PRG 494.c:76-118, 450-575).
#include "Menu/ManualTopics.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <span>
#include <vector>

#include "Core/Math/ScalarMath.hpp"

namespace VS::Menu::manual {
namespace {
using Core::Math::WrappingSubtract;

// The rows above which the highlighted row keeps the list at its top.
constexpr std::int32_t kTopRows = kVisibleTopicRows - 1;

}  // namespace

// decomp: MENUE.PRG setMenuRows (src/MENU/MENUE.PRG/494.c:82; was
// _setMenuRows), cursorMemories[4] and [5].
TopicCursor TopicCursorFor(std::int32_t row_count,
                           std::int32_t highlighted_row) noexcept {
  if (row_count < kVisibleTopicRows || highlighted_row < kTopRows) {
    return {.row = static_cast<std::uint8_t>(highlighted_row), .scroll = 0};
  }
  const std::int32_t last_scroll =
      WrappingSubtract(row_count, kVisibleTopicRows);
  if (highlighted_row >= WrappingSubtract(row_count, kTopRows)) {
    return {.row = static_cast<std::uint8_t>(
                WrappingSubtract(highlighted_row, last_scroll)),
            .scroll = static_cast<std::uint8_t>(last_scroll)};
  }
  return {.row = static_cast<std::uint8_t>(kMiddleTopicRow),
          .scroll = static_cast<std::uint8_t>(
              WrappingSubtract(highlighted_row, kMiddleTopicRow))};
}

// decomp: MENUE.PRG setMenuRows (src/MENU/MENUE.PRG/494.c:82; was
// _setMenuRows).
std::expected<void, TopicError> SetTopicRows(
    TopicMenuHost& host, std::int32_t row_count, std::int32_t highlighted_row,
    std::span<const Content::ManualTopicText> texts) {
  if (row_count < 1) {
    return std::unexpected(TopicError::kNoRows);
  }
  const auto rows = static_cast<std::size_t>(row_count);
  if (texts.size() < rows) {
    return std::unexpected(TopicError::kTooFewStrings);
  }
  for (const auto& topic : texts.first(rows)) {
    if (topic.name.empty() || topic.description.empty()) {
      return std::unexpected(TopicError::kInvalidTopic);
    }
  }
  std::vector<std::int32_t> row_types(rows, 0);
  row_types.back() |= kLastRowType;
  host.SetTopicCursor(TopicCursorFor(row_count, highlighted_row));
  const std::uint8_t saved = host.CursorMemorySetting();
  host.SetCursorMemorySetting(1);
  host.CreateRows(row_count, kTopicRowInfo, texts.first(rows), row_types);
  host.SetCursorMemorySetting(saved);
  return {};
}

// decomp: MENUE.PRG getSelectedRow (src/MENU/MENUE.PRG/494.c:110; was
// _getSelectedRow).
std::int32_t GetSelectedTopicRow(TopicMenuHost& host) {
  const std::int32_t row = host.SelectedRow();
  if (row < kNoTopicSelected) {
    host.ClearMenuExcept(kTopicClearKeptRow);
    return row;
  }
  if (row >= 0) {
    host.FlyOutAndHoistSelection(host.TopicCursorRow(), 1);
  }
  return row;
}

// decomp: MENUE.PRG topMenu (src/MENU/MENUE.PRG/494.c:454; was _topMenu), the
// strings loop.
const TopicRows& ManualTopics() {
  static const auto topics = [] {
    TopicRows rows;
    for (std::uint32_t i = 0; i < rows.size(); ++i) {
      rows.at(i) = Content::ManualTopicIds(i + 1);
    }
    return rows;
  }();
  return topics;
}

// decomp: MENUE.PRG topMenu (src/MENU/MENUE.PRG/494.c:454; was _topMenu).
std::expected<std::int32_t, TopicError> UpdateTopicMenu(
    TopicMenuState& state, bool reset,
    std::span<const Content::ManualTopicText> topics,
    std::int32_t current_topic, TopicMenuHost& host) {
  if (reset) {
    state.step = kTopicStepListRows;
    state.selected_row = 0;
  }
  if (state.step == kTopicStepListRows) {
    const auto listed = SetTopicRows(host, kTopicCount, current_topic, topics);
    if (!listed.has_value()) {
      return std::unexpected(listed.error());
    }
    ++state.step;
  } else if (state.step == kTopicStepSelectRow) {
    state.selected_row = GetSelectedTopicRow(host);
    if (state.selected_row != kNoTopicSelected) {
      return state.selected_row;
    }
  }
  return kNoTopicSelected;
}

// decomp: MENUE.PRG getRoundedLineCount (src/MENU/MENUE.PRG/494.c:518; was
// _getRoundedLineCount).
std::int32_t LastPageLineOffset(std::size_t line_count) noexcept {
  constexpr auto kPage = static_cast<std::size_t>(kLinesPerPage);
  constexpr auto kLargest =
      static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max());
  const std::size_t pages =
      (std::min(line_count, kLargest - kPage) + kPage - 1) / kPage;
  return pages == 0 ? 0 : static_cast<std::int32_t>((pages - 1) * kPage);
}

// decomp: MENUE.PRG vsStrcpy (src/MENU/MENUE.PRG/494.c:565; was _vsStrcpy).
std::expected<void, PageTextError> AppendPageLine(
    std::span<const Content::TextToken> source, Content::NativeText& page) {
  for (const auto& token : source) {
    if (token.kind == Content::TextTokenKind::kNewline ||
        token.kind == Content::TextTokenKind::kArgument) {
      return std::unexpected(PageTextError::kInvalidLine);
    }
  }
  page.insert(page.end(), source.begin(), source.end());
  page.push_back({.kind = Content::TextTokenKind::kNewline, .identity = {}});
  return {};
}

// decomp: MENUE.PRG copyNextPageText (src/MENU/MENUE.PRG/494.c:535; was
// _copyNextPageText).
std::expected<Content::NativeText, PageTextError> ComposePageText(
    std::span<const Content::NativeText> lines, std::int32_t scroll_position) {
  if (scroll_position < 0) {
    return std::unexpected(PageTextError::kNegativeScroll);
  }
  Content::NativeText page;
  const auto first = static_cast<std::size_t>(scroll_position);
  const std::size_t end =
      std::min(lines.size(), first + static_cast<std::size_t>(kLinesPerPage));
  for (std::size_t line = first; line < end; ++line) {
    const auto copied = AppendPageLine(lines[line], page);
    if (!copied.has_value()) {
      return std::unexpected(copied.error());
    }
  }
  if (!page.empty()) page.pop_back();
  return page;
}
}  // namespace VS::Menu::manual
