// Hand-maintained (tools/port/owned.csv).
#include "Menu/Score/GazetteRows.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "Menu/Framework/Framework.hpp"

namespace VS::Menu::Score {
namespace {
constexpr unsigned kHalfwordShift = 16;

// The arrow: shown left of this x, 16 pixels square, 14 left of the row,
// bobbing one pixel per four frames; the rising arrow starts 5 higher.
constexpr int kArrowMaxX = 128;
constexpr int kArrowBrightness = 128;
constexpr int kArrowIndent = 14;
constexpr std::uint32_t kArrowSize = (16U << kHalfwordShift) | 16U;
constexpr unsigned kArrowPhaseShift = 2;
constexpr int kArrowRise = 5;
constexpr unsigned kArrowFlipShift = 4;
constexpr std::uint16_t kArrowUv = 0x3000;

// The glyphs start 6 right of the row; each carries the reversed feather
// flag in bit 31.
constexpr int kTextIndent = 6;
constexpr unsigned kReversedShift = 31;
constexpr std::uint8_t kTextEnd = 0xFF;
constexpr std::uint8_t kTextSpacing = 0xFA;

[[nodiscard]] std::uint32_t Word(int value) {
  return static_cast<std::uint32_t>(value);
}

void AdvanceArrowAnimation(ScrollableRowAnimation& animation, int frame) {
  if (frame == animation.previous_frame_buffer) return;
  ++animation.step;
  animation.previous_frame_buffer = static_cast<std::uint8_t>(frame);
  if (animation.step >= kScrollArrowSteps) animation.step = 0;
}

void DrawArrow(ScrollableRowHost& host, const ScrollableRowAnimation& animation,
               const Framework::MenuRow& row, int scroll) {
  if (row.state != Framework::RowState::kIdle || row.x < 0 ||
      row.x >= kArrowMaxX) {
    return;
  }
  const int phase = animation.step >> kArrowPhaseShift;
  const int bob = scroll == 0 ? phase - kArrowRise : 1 - phase;
  // The original ORs the unmasked x - 14, so x below 14 fills the high
  // halfword (kept).
  host.DrawScrollArrow({.brightness = kArrowBrightness,
                        .position = Word(row.x - kArrowIndent) |
                                    (Word(row.y + bob) << kHalfwordShift),
                        .size = kArrowSize,
                        .uv = static_cast<std::uint16_t>(
                            (Word(scroll) << kArrowFlipShift) | kArrowUv)});
}

void DrawGlyphs(ScrollableRowHost& host, const Framework::MenuRow& row,
                int scroll) {
  const std::uint32_t reversed = Word(scroll) << kReversedShift;
  int pen = row.x + kTextIndent;
  if (host.DrawLabel(pen, reversed)) return;
  const auto text = host.Text(row);
  std::size_t i = 0;
  while (true) {
    if (i >= text.size()) {
      host.Refuse("scrollable row text without an end");
      return;
    }
    const std::uint8_t c = text[i++];
    if (c == kTextEnd) return;
    if (c == kTextSpacing) {
      if (i >= text.size()) {
        host.Refuse("scrollable row text without an end");
        return;
      }
      pen += text[i++];
    } else {
      pen = host.DrawGlyph(c | reversed, pen);
    }
  }
}

std::vector<std::int32_t> PlainRowTypes(std::int32_t row_count) {
  return std::vector<std::int32_t>(static_cast<std::size_t>(row_count), 0);
}
}  // namespace

// decomp: MENU9.PRG renderScrollableMenuItem
// (src/MENU/MENU9.PRG/238.c:61; was _renderScrollableMenuItem), 80102A7C
void RenderScrollableRow(ScrollableRowHost& host,
                         ScrollableRowAnimation& animation,
                         Framework::MenuRow& row) {
  const int frame = host.FrameBufferIndex();
  const int scroll = row.is_scrollable - 1;
  AdvanceArrowAnimation(animation, frame);
  DrawArrow(host, animation, row, scroll);
  DrawGlyphs(host, row, scroll);
  if (row.w == 0) return;
  host.DrawScrollPanel(
      Framework::ScrollPanel(row, [&host](auto step, auto color, int level) {
        return host.GradientStopColor(step, color, level);
      }));
}

TopMenuCursor TopMenuCursorOf(std::int32_t row_count,
                              std::int32_t absolute_row) {
  if (row_count <= kTopMenuVisibleRows || absolute_row < kTopMenuVisibleRows) {
    return {.row = static_cast<std::uint8_t>(absolute_row), .first_row = 0};
  }
  const std::int32_t last_first_row = row_count - (kTopMenuVisibleRows + 1);
  if (absolute_row >= row_count - kTopMenuVisibleRows) {
    return {.row = static_cast<std::uint8_t>(absolute_row - last_first_row),
            .first_row = static_cast<std::uint8_t>(last_first_row)};
  }
  return {
      .row = static_cast<std::uint8_t>(kTopMenuMiddleRow),
      .first_row = static_cast<std::uint8_t>(absolute_row - kTopMenuMiddleRow)};
}

// decomp: MENU9.PRG setRows (src/MENU/MENU9.PRG/238.c:203; was _setRows),
// 80102E10
void RestoreTopMenuCursor(GazetteMenuHost& host, std::int32_t row_count,
                          std::int32_t absolute_row) {
  if (row_count < 0 || row_count > kMaxTopMenuRows) {
    host.Refuse("top menu row count outside 0-256");
    return;
  }
  const std::vector<std::int32_t> row_types = PlainRowTypes(row_count);
  host.SetTopMenuCursor(TopMenuCursorOf(row_count, absolute_row));
  const std::uint8_t setting = host.CursorMemorySetting();
  host.SetCursorMemorySetting(1);
  host.ShowRows(kTopMenuRowInfo, row_types);
  host.SetCursorMemorySetting(setting);
}

// decomp: MENU9.PRG getSelectedRow (src/MENU/MENU9.PRG/238.c:235; was
// _getSelectedRow), 80102F0C
std::int32_t GetSelectedTopMenuRow(GazetteMenuHost& host) {
  const std::int32_t row = host.SelectedRow();
  if (row < kTopMenuPending) {
    host.ClearMenuExcept(kTopMenuKeptRow);
  } else if (row >= 0) {
    host.FlyOutAndHoist(host.TopMenuCursorRow(), 1);
  }
  return row;
}

// decomp: MENU9.PRG topMenu (src/MENU/MENU9.PRG/238.c:1435; was _topMenu),
// 80104BD0
std::int32_t UpdateTopMenu(GazetteMenuHost& host, TopMenuState& state,
                           std::int32_t initialize) {
  if (initialize != 0) state = {};
  switch (state.step) {
    case 0:
      host.ListTopMenuChoices();
      RestoreTopMenuCursor(host, kTopMenuChoiceCount, host.GazetteRow());
      ++state.step;
      break;
    case 1:
      state.selected = GetSelectedTopMenuRow(host);
      if (state.selected != kTopMenuPending) return state.selected;
      break;
    default:
      break;
  }
  return kTopMenuPending;
}

// decomp: MENU9.PRG clearMenuExceptRow8 (src/MENU/MENU9.PRG/238.c:265; was
// _clearMenuExceptRow8), 80102FB8
void ClearMenuExceptRow8(GazetteMenuHost& host) {
  host.ClearMenuExcept(kUnusedKeptRow);
}

// decomp: MENU9.PRG menuReady (src/MENU/MENU9.PRG/238.c:271; was _menuReady),
// 80102FD8
void PollMenuReady(GazetteMenuHost& host) {
  static_cast<void>(host.MenuRowsIdle());
}
}  // namespace VS::Menu::Score
