#include "Menu/Score/GazetteStatisticsLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>

#include "Battle/StatusEffects.hpp"
#include "Core/Log.hpp"
#include "Field/LocationCatalogLive.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Score/GazetteRowsLive.hpp"
#include "Menu/Score/GazetteStatistics.hpp"
#include "Menu/Score/Records.hpp"
#include "Menu/Score/ScoreRankLive.hpp"
#include "Render/EncodedText.hpp"
#include "Render/EncodedTextLive.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/FieldText.hpp"
#include "Render/GameFontLive.hpp"
#include "State/Progress.hpp"

namespace VS::Menu::Score {
bool SubmitGazetteSprite(Render::OverlayLayer layer,
                         const GazetteSprite& sprite) {
  const auto* field = Render::LiveFieldText();
  if (!field) return false;
  constexpr std::uint32_t kGrayScale = 0x010101;
  auto draw = field->Art().Rectangle(
      sprite.sample, sprite.area, sprite.brightness * kGrayScale, !sprite.raw);
  draw.material.raw_texture = sprite.raw;
  return Render::SubmitFieldOverlay(layer, std::span(&draw, 1));
}

namespace {
// The title and statistic lists' cursor animations, MENU9.PRG program state.
struct StatisticsProgramState {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenu9};
  GazetteRecordAnimation title_animation;
  GazetteRecordAnimation statistic_animation;
  // Eight headings and the optional missing-time label share drawing row zero.
  std::array<Framework::RowTextState, kGazetteVisibleRecords + 1> labels;
};
StatisticsProgramState& Statistics() {
  return Framework::ProgramState<StatisticsProgramState>();
}
std::uint64_t refusals = 0;

void Refuse(std::string_view reason) {
  if (std::has_single_bit(++refusals)) {
    VS::Core::LogWarn("menu.score", "gazette statistics: {} ({} refusals)",
                      reason, refusals);
  }
}

std::array<GazetteRecordRow, kGazetteTitleCount> Rows() {
  std::array<GazetteRecordRow, kGazetteTitleCount> rows{};
  for (std::size_t index = 0; index < rows.size(); ++index) {
    const auto& original = ScoreScreen().gazette_rows[index];
    rows[index] = {.selected = original.selected,
                   .unlocked = original.unlocked,
                   .highlight_step = original.animation_state,
                   .disabled = original.disabled,
                   .x = original.x,
                   .number = original.row_index,
                   .title = RecordText(original.title),
                   .description = RecordText(original.description)};
  }
  return rows;
}

void StoreRows(std::span<const GazetteRecordRow> rows, bool labels) {
  for (std::size_t index = 0; index < rows.size(); ++index) {
    const auto& row = rows[index];
    auto& original = ScoreScreen().gazette_rows[index];
    original.selected = row.selected;
    original.animation_state = row.highlight_step;
    if (labels) {
      original.unlocked = row.unlocked;
      original.disabled = row.disabled;
      original.x = row.x;
      original.row_index = row.number;
      original.title = row.title;
      original.description = row.description;
    }
  }
}

GazetteTitleLabels TitleLabels() {
  GazetteTitleLabels labels;
  for (std::size_t index = 0; index < kGazetteTitleCount; ++index) {
    const auto& role = Content::kScoreTitles.at(index);
    labels.titles[index] = RecordText(role.name);
    labels.descriptions[index] = RecordText(role.help);
  }
  labels.locked_title = RecordText(Content::kLockedTitle.name);
  labels.locked_description = RecordText(Content::kLockedTitle.help);
  return labels;
}

GazetteStatisticLabels StatisticLabels() {
  GazetteStatisticLabels labels;
  for (std::size_t index = 0; index < kGazetteStatisticCount; ++index) {
    const auto& role = Content::kScoreStatistics.at(index);
    labels.titles[index] = RecordText(role.name);
    labels.descriptions[index] = RecordText(role.help);
  }
  return labels;
}

class LiveNumberTarget final : public TitleNumberTarget {
 public:
  bool DrawQuad(const GazetteSprite& quad) override {
    return SubmitGazetteSprite(Render::OverlayLayer::kMenuFront, quad);
  }
};

class LiveRecordHost final : public GazetteRecordHost {
 public:
  explicit LiveRecordHost(Framework::Context& framework)
      : framework_(framework) {}

  Framework::MenuRow& CreateRow(const Framework::RowPlacement& placement,
                                GazetteText text) override {
    return Framework::SetMenuItemText(framework_, placement, text);
  }
  Framework::MenuRow& Row() override {
    return Framework::MenuItem(framework_, 0);
  }
  Framework::MenuRow* CreateLabel(const Framework::RowPlacement& placement,
                                  std::string_view id, int width,
                                  int indent) override {
    auto& slots = Statistics().labels;
    if (label_count_ >= slots.size()) {
      Refuse("too many Score labels on a page");
      return nullptr;
    }
    active_ = &slots.at(label_count_++);
    framework_.state.row_text.front() = std::move(*active_);
    return RecordLabel(framework_, placement, id, width, indent);
  }
  int LabelAdvance(std::string_view id) override {
    return RecordAdvance(framework_, id);
  }
  bool SetInformation(std::string_view description) override {
    return RecordHelp(description);
  }
  std::int32_t DrawCursor(std::uint8_t step, int x, int y) override {
    return Framework::DrawCursor(framework_, step, Framework::PackXy(x, y));
  }
  void DrawNumber(const TitleNumber& number) override {
    DrawLiveTitleNumber(number.x, number.y, number.value,
                        number.dimmed ? 1 : 0);
  }
  void DrawRow(bool scrolling) override {
    auto& row = Framework::MenuItem(framework_, 0);
    if (scrolling) {
      RenderOwnedScrollableRow(framework_, row);
    } else {
      Framework::DrawMenuItem(framework_, row);
    }
    if (active_) {
      *active_ = std::move(framework_.state.row_text.front());
      active_ = nullptr;
    }
  }
  std::int32_t MeasureText(GazetteText text) override {
    return Render::MeasureEncodedTextLine(
        text, Render::LiveVariableFontGlyphWidths());
  }
  void Refuse(std::string_view reason) override { Score::Refuse(reason); }

 private:
  Framework::Context& framework_;
  std::size_t label_count_ = 0;
  Framework::RowTextState* active_ = nullptr;
};
}  // namespace

// decomp: setTitleRows (src/MENU/MENU9.PRG/238.c:1727; was _setTitleRows),
// 801056B8.
void CreateLiveTitleRows() {
  auto rows = Rows();
  if (!CreateTitleRows(rows,
                       static_cast<std::uint32_t>(VS::State::scoreData.titles),
                       TitleLabels())) {
    Refuse("missing title label or description");
    return;
  }
  StoreRows(rows, true);
  Statistics().labels = {};
}

// decomp: renderTitleMenu (src/MENU/MENU9.PRG/238.c:1761; was
// _renderTitleMenu), 8010579C.
void RenderLiveTitles(std::int32_t presentation_step) {
  Framework::WithLiveContext(
      [presentation_step](Framework::Context& framework) {
        RenderOwnedTitles(framework, presentation_step);
      });
}

void RenderOwnedTitles(Framework::Context& framework,
                       std::int32_t presentation_step) {
  auto rows = Rows();
  LiveRecordHost host(framework);
  if (RenderTitles(rows,
                   {VS::Battle::menu9CursorMemory.title_page,
                    VS::Battle::menu9CursorMemory.title_row},
                   presentation_step, Statistics().title_animation, host)) {
    StoreRows(rows, false);
  }
}

// decomp: renderTitleNo (src/MENU/MENU9.PRG/238.c:1840; was _renderTitleNo),
// 80105A0C.
void DrawLiveTitleNumber(std::int32_t x, std::int32_t y, std::int32_t number,
                         std::int32_t dimmed) {
  LiveNumberTarget target;
  constexpr std::size_t kTitleDigits = 2;
  if (Render::RemainingFieldDraws() < kTitleDigits ||
      !DrawTitleNumber({x, y, number, dimmed != 0}, target)) {
    Refuse("title number outside 0..99 or unavailable field layer");
  }
}

// decomp: setStatText (src/MENU/MENU9.PRG/238.c:2206; was _setStatText),
// 80106780.
void CreateLiveStatisticRows() {
  auto rows = Rows();
  if (!CreateStatisticRows(rows, StatisticLabels())) {
    Refuse("missing statistic label or description");
    return;
  }
  StoreRows(std::span(rows).first(kGazetteStatisticCount), true);
  Statistics().labels = {};
}

// decomp: renderBossRushDetails (src/MENU/MENU9.PRG/238.c:2231; was
// _renderBossRushDetails), 80106808.
void RenderLiveStatistics(std::int32_t presentation_step) {
  Framework::WithLiveContext(
      [presentation_step](Framework::Context& framework) {
        RenderOwnedStatistics(framework, presentation_step);
      });
}

void RenderOwnedStatistics(Framework::Context& framework,
                           std::int32_t presentation_step) {
  auto rows = Rows();
  const auto& screen = ScoreScreen();
  const GazetteStatisticsValues values{
      .current = {.map_completion = screen.map_completion,
                  .opened_chest_count = screen.opened_chest_count,
                  .clear_count = screen.clear_count,
                  .rank = {}},
      .best = ReadLiveScoreRecord(),
      .best_clear_round = VS::State::scoreData.clear_count,
      .no_clear = RecordText(Content::kLockedTitle.name),
      .countable_rooms = VS::Field::LiveCountableRooms()};
  LiveRecordHost host(framework);
  if (RenderStatistics(rows, values,
                       {VS::Battle::menu9CursorMemory.record_time_page,
                        VS::Battle::menu9CursorMemory.record_time_row},
                       presentation_step, Statistics().statistic_animation,
                       host)) {
    StoreRows(std::span(rows).first(kGazetteStatisticCount), false);
  }
}

std::uint64_t LiveGazetteStatisticsRefusals() noexcept { return refusals; }
}  // namespace VS::Menu::Score
