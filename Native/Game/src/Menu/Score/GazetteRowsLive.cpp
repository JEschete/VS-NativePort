// Hand-maintained (tools/port/owned.csv).
// Live binding for the gazette rows (GazetteRows.hpp): implements the hosts
// over native field geometry, the menu framework's rows and cursor memory, the
// settings and the score screen's strings.
#include "Menu/Score/GazetteRowsLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "Battle/StatusEffects.hpp"
#include "Content/MenuText.hpp"
#include "Core/Log.hpp"
#include "Input/ControllerLive.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Score/GazetteRows.hpp"
#include "Menu/Score/ScoreScreen.hpp"
#include "Menu/VariableText.hpp"
#include "Render/DisplayControlLive.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldText.hpp"
#include "Render/InterfaceArt.hpp"

namespace VS::Menu::Score {
namespace {
constexpr Framework::Layer kRowLayer{
    .base = Framework::LayerBase::kOverlay,
    .slot = 2,
};
static_assert(Content::kScoreChoices.size() == kTopMenuChoiceCount + 1);
// D_800F4EE8.cursorMemories[2] and [3].
constexpr std::size_t kTopMenuCursorRow = 2;
constexpr std::size_t kTopMenuFirstRow = 3;

// The arrow animation and the top menu's step, MENU9.PRG program state (238.c's
// statics are bss).
struct RowsProgramState {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenu9};
  ScrollableRowAnimation animation;
  TopMenuState top_menu;
};
RowsProgramState& RowsState() {
  return Framework::ProgramState<RowsProgramState>();
}
std::uint64_t refusals = 0;

void Refuse(std::string_view what) {
  if (std::has_single_bit(++refusals)) {
    VS::Core::LogWarn("menu.score", "gazette rows: {} ({} refusals)", what,
                      refusals);
  }
}

class LiveScrollableRow final : public ScrollableRowHost {
 public:
  LiveScrollableRow(Framework::Context& framework, Framework::MenuRow& row)
      : framework_(framework), row_(row) {}

  int FrameBufferIndex() override { return Render::LiveFrameIndex(); }
  bool DrawLabel(int pen, std::uint32_t reversed) override {
    return Framework::DrawFeatheredLabel(framework_, row_, pen, reversed);
  }
  std::span<const std::uint8_t> Text(const Framework::MenuRow& row) override {
    return Framework::MenuRowText(framework_.state, row);
  }
  void DrawScrollArrow(const ScrollArrowSprite& arrow) override {
    const auto* field = Render::LiveFieldText();
    if (!field) {
      Refuse("missing score interface");
      return;
    }
    const auto draw = field->Art().Sprite(
        {.palette = Render::InterfacePalette::kStatusAlternate, .uv = arrow.uv},
        {.brightness_transparency = arrow.brightness,
         .packed_position = static_cast<int>(arrow.position),
         .packed_size = static_cast<int>(arrow.size)});
    if (!Render::SubmitFieldOverlay(Render::OverlayLayer::kMenuArrow,
                                    std::span(&draw, 1))) {
      Refuse("field refused score arrow");
    }
  }
  int DrawGlyph(std::uint32_t character, int x) override {
    return Framework::DrawFeatheredRowCharacter(framework_, character, x, row_,
                                                kRowLayer);
  }
  std::uint32_t GradientStopColor(std::uint32_t gradient,
                                  std::uint32_t color_index,
                                  int brightness) override {
    return Framework::GradientStopColor(framework_, gradient, color_index,
                                        brightness);
  }
  void DrawScrollPanel(std::span<const Render::DrawPolygon> draws) override {
    framework_.host.DrawGeometry(kRowLayer, draws);
  }
  void Refuse(const char* reason) override { Score::Refuse(reason); }

 private:
  Framework::Context& framework_;
  Framework::MenuRow& row_;
};

class LiveGazetteMenu final : public GazetteMenuHost {
 public:
  explicit LiveGazetteMenu(Framework::Context& framework,
                           std::span<const std::string_view> choices = {})
      : framework_(framework), choices_(choices) {}

  void ListTopMenuChoices() override {
    choices_ = std::span(Content::kScoreChoices).first(kTopMenuChoiceCount);
  }
  std::uint8_t GazetteRow() override {
    return VS::Battle::menu9CursorMemory.gazette_row;
  }
  void SetTopMenuCursor(TopMenuCursor cursor) override {
    VS::Menu::Framework::SessionMenuMemory()
        .cursor_memories[kTopMenuCursorRow] = cursor.row;
    VS::Menu::Framework::SessionMenuMemory().cursor_memories[kTopMenuFirstRow] =
        cursor.first_row;
  }
  std::uint8_t TopMenuCursorRow() override {
    return VS::Menu::Framework::SessionMenuMemory()
        .cursor_memories[kTopMenuCursorRow];
  }
  std::uint8_t CursorMemorySetting() override {
    return static_cast<std::uint8_t>(VS::Input::LiveSettings().cursor_memory);
  }
  void SetCursorMemorySetting(std::uint8_t setting) override {
    VS::Input::LiveSettings().cursor_memory = static_cast<char>(setting);
  }
  void ShowRows(std::int32_t row_info,
                std::span<const std::int32_t> row_types) override {
    if (choices_.size() != row_types.size()) {
      Score::Refuse("wrong Score choice count");
      return;
    }
    std::vector<Framework::RowText> rows;
    rows.reserve(choices_.size());
    for (const auto id : choices_) {
      rows.push_back({.name = {}, .description = {}, .name_id = id});
    }
    Framework::CreateMenuRows(framework_, static_cast<int>(rows.size()),
                              row_info, rows, row_types);
  }
  std::int32_t SelectedRow() override {
    return Framework::GetSelectedRow(framework_);
  }
  void ClearMenuExcept(std::int32_t row) override {
    Framework::ClearMenuExcept(framework_, row);
  }
  void FlyOutAndHoist(std::int32_t row, std::int32_t offset) override {
    Framework::FlyOutRowsAndHoistSelection(framework_, row, offset);
  }
  std::int32_t MenuRowsIdle() override {
    return Framework::AreMenuRowsIdle(framework_) ? 1 : 0;
  }
  void Refuse(const char* reason) override { Score::Refuse(reason); }

 private:
  Framework::Context& framework_;
  std::span<const std::string_view> choices_;
};
}  // namespace

// decomp: MENU9.PRG renderScrollableMenuItem
// (src/MENU/MENU9.PRG/238.c:61; was _renderScrollableMenuItem), 80102A7C
void RenderLiveScrollableRow(Framework::MenuRow* row) {
  if (row == nullptr) {
    Refuse("missing scrollable row");
    return;
  }
  Framework::WithLiveContext([row](Framework::Context& framework) {
    RenderOwnedScrollableRow(framework, *row);
  });
}

void RenderOwnedScrollableRow(Framework::Context& framework,
                              Framework::MenuRow& row) {
  if (!Render::LiveFieldText() || !Render::RemainingFieldDraws()) {
    Refuse("scrollable row without field capacity");
    return;
  }
  LiveScrollableRow host(framework, row);
  RenderScrollableRow(host, RowsState().animation, row);
}

// decomp: MENU9.PRG setRows (src/MENU/MENU9.PRG/238.c:203; was _setRows),
// 80102E10
void RestoreLiveTopMenuCursor(int row_count, int absolute_row,
                              std::span<const std::string_view> choices) {
  if (row_count < 0 || static_cast<std::size_t>(row_count) != choices.size() ||
      std::ranges::any_of(choices, [](auto id) { return id.empty(); })) {
    Refuse("top menu rows without text");
    return;
  }
  Framework::WithLiveContext([&](Framework::Context& framework) {
    LiveGazetteMenu host(framework, choices);
    RestoreTopMenuCursor(host, row_count, absolute_row);
  });
}

// decomp: MENU9.PRG getSelectedRow (src/MENU/MENU9.PRG/238.c:235; was
// _getSelectedRow), 80102F0C
int LiveSelectedTopMenuRow() {
  return Framework::WithLiveContext([](Framework::Context& framework) {
    LiveGazetteMenu host(framework);
    return GetSelectedTopMenuRow(host);
  });
}

// decomp: MENU9.PRG topMenu (src/MENU/MENU9.PRG/238.c:1435; was _topMenu),
// 80104BD0
int UpdateLiveTopMenu(int initialize) {
  return Framework::WithLiveContext(
      [initialize](Framework::Context& framework) {
        return UpdateOwnedTopMenu(framework, initialize);
      });
}

int UpdateOwnedTopMenu(Framework::Context& framework, int initialize) {
  LiveGazetteMenu host(framework);
  return UpdateTopMenu(host, RowsState().top_menu, initialize);
}

// decomp: MENU9.PRG clearMenuExceptRow8 (src/MENU/MENU9.PRG/238.c:265; was
// _clearMenuExceptRow8), 80102FB8
void ClearLiveMenuExceptRow8() {
  Framework::WithLiveContext([](Framework::Context& framework) {
    LiveGazetteMenu host(framework);
    ClearMenuExceptRow8(host);
  });
}

// decomp: MENU9.PRG menuReady (src/MENU/MENU9.PRG/238.c:271; was _menuReady),
// 80102FD8
void PollLiveMenuReady() {
  Framework::WithLiveContext([](Framework::Context& framework) {
    LiveGazetteMenu host(framework);
    PollMenuReady(host);
  });
}

ScrollableRowAnimation& LiveScrollableRowAnimation() {
  return RowsState().animation;
}

TopMenuState& LiveTopMenuState() { return RowsState().top_menu; }

std::uint64_t LiveGazetteRowsRefusals() noexcept { return refusals; }
}  // namespace VS::Menu::Score
