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

constexpr unsigned kBitsPerByte = 8;
constexpr std::uint8_t kByteMask = 0xFF;
// The rows above which the highlighted row keeps the list at its top.
constexpr std::int32_t kTopRows = kVisibleTopicRows - 1;

// Byte `index` of a little-endian halfword table.
std::uint8_t TableByte(std::span<const std::uint16_t> table,
                       std::size_t index) {
  const unsigned shift = static_cast<unsigned>(index % 2) * kBitsPerByte;
  return static_cast<std::uint8_t>((table[index / 2] >> shift) & kByteMask);
}

// The byte offset of the topic string at halfword index `entry`.
std::expected<std::uint32_t, TopicError> TopicTextOffset(
    std::span<const std::uint16_t> table, std::size_t entry) {
  const std::size_t table_bytes = table.size() * 2;
  const std::size_t start = std::size_t{table[entry]} * 2;
  if (start >= table_bytes) {
    return std::unexpected(TopicError::kTopicTextOutsideTable);
  }
  for (std::size_t index = start; index < table_bytes; ++index) {
    if (TableByte(table, index) == kTextTerminator) {
      return static_cast<std::uint32_t>(start);
    }
  }
  return std::unexpected(TopicError::kUnterminatedTopicText);
}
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
    std::span<const std::uint32_t> text_offsets) {
  if (row_count < 1) {
    return std::unexpected(TopicError::kNoRows);
  }
  const auto rows = static_cast<std::size_t>(row_count);
  if (text_offsets.size() / 2 < rows) {
    return std::unexpected(TopicError::kTooFewStrings);
  }
  std::vector<std::int32_t> row_types(rows, 0);
  row_types.back() |= kLastRowType;
  host.SetTopicCursor(TopicCursorFor(row_count, highlighted_row));
  const std::uint8_t saved = host.CursorMemorySetting();
  host.SetCursorMemorySetting(1);
  host.CreateRows(row_count, kTopicRowInfo, text_offsets.first(rows * 2),
                  row_types);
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
std::expected<TopicTextOffsetArray, TopicError> TopicTextOffsets(
    std::span<const std::uint16_t> topic_table) {
  if (topic_table.size() < kTopicStrings) {
    return std::unexpected(TopicError::kShortTopicTable);
  }
  TopicTextOffsetArray offsets{};
  for (std::size_t topic = 0; topic < std::size_t{kTopicCount}; ++topic) {
    const auto name = TopicTextOffset(topic_table, topic);
    if (!name.has_value()) {
      return std::unexpected(name.error());
    }
    const auto description = TopicTextOffset(topic_table, kTopicCount + topic);
    if (!description.has_value()) {
      return std::unexpected(description.error());
    }
    offsets[topic * 2] = *name;
    offsets[(topic * 2) + 1] = *description;
  }
  return offsets;
}

// decomp: MENUE.PRG topMenu (src/MENU/MENUE.PRG/494.c:454; was _topMenu).
std::expected<std::int32_t, TopicError> UpdateTopicMenu(
    TopicMenuState& state, bool reset,
    std::span<const std::uint16_t> topic_table, std::int32_t current_topic,
    TopicMenuHost& host) {
  if (reset) {
    state.step = kTopicStepListRows;
    state.selected_row = 0;
  }
  if (state.step == kTopicStepListRows) {
    const auto offsets = TopicTextOffsets(topic_table);
    if (!offsets.has_value()) {
      return std::unexpected(offsets.error());
    }
    const auto listed =
        SetTopicRows(host, kTopicCount, current_topic, *offsets);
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
std::expected<void, PageTextError> CopyEncodedLine(
    std::span<const std::byte> source, std::vector<std::uint8_t>& page) {
  std::size_t read = 0;
  while (true) {
    if (read >= source.size()) {
      return std::unexpected(PageTextError::kUnterminatedLine);
    }
    const auto code = std::to_integer<std::uint8_t>(source[read]);
    if (code == kTextTerminator) {
      break;
    }
    const std::size_t width = code >= kTextControl ? 2 : 1;
    if (source.size() - read < width) {
      return std::unexpected(PageTextError::kUnterminatedLine);
    }
    for (std::size_t byte = 0; byte < width; ++byte) {
      page.push_back(std::to_integer<std::uint8_t>(source[read++]));
    }
  }
  page.push_back(kTextNewline);
  return {};
}

// decomp: MENUE.PRG copyNextPageText (src/MENU/MENUE.PRG/494.c:535; was
// _copyNextPageText).
std::expected<std::vector<std::uint8_t>, PageTextError> ComposePageText(
    std::span<const std::vector<std::byte>> lines,
    std::int32_t scroll_position) {
  if (scroll_position < 0) {
    return std::unexpected(PageTextError::kNegativeScroll);
  }
  std::vector<std::uint8_t> page{kTextChunkSize, kTextNoChunking,
                                 kTextFontTable, kTextFontTableZero};
  const auto first = static_cast<std::size_t>(scroll_position);
  const std::size_t end =
      std::min(lines.size(), first + static_cast<std::size_t>(kLinesPerPage));
  for (std::size_t line = first; line < end; ++line) {
    const auto copied = CopyEncodedLine(lines[line], page);
    if (!copied.has_value()) {
      return std::unexpected(copied.error());
    }
  }
  page.back() = kTextTerminator;
  return page;
}
}  // namespace VS::Menu::manual
