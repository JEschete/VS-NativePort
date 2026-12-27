#include "Menu/Score/GazetteTimesLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>
#include <string>
#include <string_view>

#include "Battle/StatusEffects.hpp"
#include "Core/Log.hpp"
#include "Core/String/GameText.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/Program.hpp"
#include "Menu/Score/GazetteCameraLive.hpp"
#include "Menu/Score/GazetteTimes.hpp"
#include "Menu/Score/Records.hpp"
#include "Render/GameFontLive.hpp"
#include "Render/Render.hpp"
#include "Render/UiPrimitives.hpp"
#include "State/Progress.hpp"

namespace VS::Menu::Score {
namespace {
constexpr std::uint32_t kMissingPackedTime = 0x800000;
constexpr unsigned kMinutesShift = 16;
constexpr unsigned kSecondsShift = 8;
constexpr std::size_t kTextOrderingSlot = 7;

// The time trial list's cursor animation, MENU9.PRG program state.
struct TimesProgramState {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenu9};
  TimeTrialAnimation animation;
};
TimeTrialAnimation& Animation() {
  return Framework::ProgramState<TimesProgramState>().animation;
}
std::uint64_t refusals = 0;

void Refuse(std::string_view reason) {
  if (std::has_single_bit(++refusals)) {
    VS::Core::LogWarn("menu.score", "time trial: {} ({} refusals)", reason,
                      refusals);
  }
}

TimeTrialLabels Labels() {
  TimeTrialLabels labels;
  for (std::size_t index = 0; index < kTimeTrialCount; ++index) {
    const auto& role = Content::kScoreTrials.at(index);
    labels.titles[index] = RecordText(role.name);
    labels.descriptions[index] = RecordText(role.help);
  }
  labels.missing_title = RecordText(Content::kMissingTrial.name);
  labels.missing_description = RecordText(Content::kMissingTrial.help);
  return labels;
}

TimeTrialScores Scores() {
  TimeTrialScores scores;
  for (std::size_t trial = 0; trial < kTimeTrialCount; ++trial) {
    for (std::size_t place = 0; place < kTimeTrialPlaces; ++place) {
      const auto& original =
          VS::State::scoreData.boss_time_trial_scores[trial][place];
      TimeTrialRecord& record = scores[trial][place];
      if (original.time != kMissingPackedTime) {
        record.time = TimeTrialTime{
            static_cast<std::uint8_t>(original.time >> kMinutesShift),
            static_cast<std::uint8_t>(original.time >> kSecondsShift),
            static_cast<std::uint8_t>(original.time)};
      }
      record.round_index = static_cast<std::uint8_t>(original.round);
    }
  }
  return scores;
}

std::array<TimeTrialRow, kTimeTrialCount> Rows() {
  std::array<TimeTrialRow, kTimeTrialCount> rows{};
  for (std::size_t index = 0; index < rows.size(); ++index) {
    const auto& original = ScoreScreen().gazette_rows[index];
    rows[index] = {.selected = original.selected,
                   .enabled_style = original.unlocked,
                   .entrance_delay = original.animation_state,
                   .disabled = original.disabled,
                   .x = original.x,
                   .row_number = original.row_index,
                   .title = RecordText(original.title),
                   .description = RecordText(original.description)};
  }
  return rows;
}

void StoreAnimation(const std::array<TimeTrialRow, kTimeTrialCount>& rows) {
  auto& rows_state = ScoreScreen().gazette_rows;
  for (std::size_t index = 0; index < rows.size(); ++index) {
    rows_state[index].selected = rows[index].selected;
    rows_state[index].animation_state = rows[index].entrance_delay;
  }
}

class LiveTimeTrialHost final : public TimeTrialHost {
 public:
  explicit LiveTimeTrialHost(Framework::Context& framework)
      : framework_(framework) {}

  Framework::MenuRow& Row(TimeTrialId trial) override {
    return Framework::MenuItem(framework_, static_cast<int>(trial));
  }
  Framework::MenuRow* CreateRow(const Framework::RowPlacement& placement,
                                std::string_view title) override {
    return RecordLabel(framework_, placement, title);
  }
  bool SetInformation(std::string_view description) override {
    return RecordHelp(description);
  }
  std::int32_t DrawCursor(std::uint8_t step, int x, int y) override {
    return Framework::DrawCursor(framework_, step, Framework::PackXy(x, y));
  }
  void DrawText(std::string_view text, int x, int y,
                std::uint32_t color) override {
    auto* ordering = static_cast<std::uint32_t*>(
        VS::Render::FrameScratchpad().ordering_table);
    if (ordering == nullptr) {
      Score::Refuse("time trial text without a scene ordering table");
      return;
    }
    const std::string terminated(text);
    Render::DrawLiveCompactTextColor(
        terminated.c_str(),
        std::bit_cast<std::int32_t>(Framework::PackXy(x, y)),
        static_cast<int>(color), ordering + kTextOrderingSlot);
  }
  void DrawPanel(const PanelRect& rect, int gradient) override {
    DrawLiveGradientPanel(rect.x, rect.y, rect.width, rect.height, gradient);
  }
  void Refuse(std::string_view reason) override { Score::Refuse(reason); }

 private:
  Framework::Context& framework_;
};
}  // namespace

// decomp: printFastestClearTime (src/MENU/MENU9.PRG/238.c:2405; was
// _printFastestClearTime), MENU9.PRG 80106DE0.
ClearTimeResult FormatLiveFastestClearTime(std::span<char> destination,
                                           std::int32_t round_index,
                                           std::int32_t completion_minutes) {
  if (ScoreScreen().clear_count == 0) {
    const auto label = RecordText(Content::kLockedTitle.name);
    if (label.empty()) Refuse("missing no-clear label");
    return {.label = label};
  }
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  const std::span bytes(reinterpret_cast<std::uint8_t*>(destination.data()),
                        destination.size());
  const std::size_t written = FormatFastestClearTime(
      bytes, {ScoreScreen().clear_count, round_index, completion_minutes}, {});
  if (written == 0) Refuse("fastest clear text does not fit or has no end");
  return {.bytes = written, .label = {}};
}

// decomp: printBossRushMenuRow (src/MENU/MENU9.PRG/238.c:2466; was
// _printBossRushMenuRow), MENU9.PRG 80106F9C.
void CreateLiveTimeTrialRows() {
  auto rows = Rows();
  if (!CreateTimeTrialRows(rows, Scores(), Labels())) {
    Refuse("missing time trial label or description");
    return;
  }
  for (std::size_t index = 0; index < rows.size(); ++index) {
    auto& original = ScoreScreen().gazette_rows[index];
    const TimeTrialRow& row = rows[index];
    original.x = row.x;
    original.disabled = row.disabled;
    original.unlocked = row.enabled_style;
    original.title = row.title;
    original.description = row.description;
  }
  StoreAnimation(rows);
}

// decomp: leaveBossRushMenu (src/MENU/MENU9.PRG/238.c:2492; was
// _leaveBossRushMenu), MENU9.PRG 80107090.
void LeaveLiveTimeTrialMenu() {
  Framework::WithLiveContext([](Framework::Context& framework) {
    LeaveOwnedTimeTrialMenu(framework);
  });
}

void LeaveOwnedTimeTrialMenu(Framework::Context& framework) {
  auto rows = Rows();
  LiveTimeTrialHost host(framework);
  if (LeaveTimeTrialMenu(rows, host)) StoreAnimation(rows);
}

// decomp: renderBossRushRecords (src/MENU/MENU9.PRG/238.c:2511; was
// _renderBossRushRecords), MENU9.PRG 80107120; cursorAnimStep at 801098A0
// starts at zero on reload.
void RenderLiveTimeTrialRecords(std::int32_t presentation_step) {
  Framework::WithLiveContext(
      [presentation_step](Framework::Context& framework) {
        RenderOwnedTimeTrialRecords(framework, presentation_step);
      });
}

void RenderOwnedTimeTrialRecords(Framework::Context& framework,
                                 std::int32_t presentation_step) {
  auto rows = Rows();
  LiveTimeTrialHost host(framework);
  if (RenderTimeTrialRecords(
          rows, Scores(),
          static_cast<TimeTrialId>(VS::Battle::menu9CursorMemory.gazette_page),
          presentation_step, Animation(), host)) {
    StoreAnimation(rows);
  }
}

std::uint64_t LiveTimeTrialRefusals() noexcept { return refusals; }
}  // namespace VS::Menu::Score
