#include "Menu/Score/GazetteStatisticsLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "Battle/StatusEffects.hpp"
#include "Content/StringTables.hpp"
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
#include "Render/SpritesLive.hpp"
#include "Render/UiPacketsLive.hpp"
#include "State/Progress.hpp"

namespace menu9_misc_info = VS::Content::text::menu9_prg::misc_info;

namespace VS::Menu::Score {
namespace {
// The title and statistic lists' cursor animations, MENU9.PRG program state.
struct StatisticsProgramState {
  static constexpr Framework::ProgramSet kPrograms{
      Framework::MenuProgram::kMenu9};
  GazetteRecordAnimation title_animation;
  GazetteRecordAnimation statistic_animation;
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

template <std::size_t Size>
GazetteText Bytes(const std::uint16_t (&table)[Size]) {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  return {reinterpret_cast<const std::uint8_t*>(table), sizeof table};
}

template <std::size_t Size>
GazetteText Label(const std::uint16_t (&table)[Size], std::size_t index) {
  if (index >= Size || table[index] >= Size) return {};
  return Bytes(table).subspan(table[index] * sizeof(std::uint16_t));
}

GazetteText BorrowedText(const std::uint8_t* pointer) {
  const std::array tables{Bytes(titleText), Bytes(titleDescriptions),
                          Bytes(statHeaders), Bytes(statDescriptions),
                          Bytes(miscInfo)};
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  const auto address = reinterpret_cast<std::uintptr_t>(pointer);
  for (const auto table : tables) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    const auto first = reinterpret_cast<std::uintptr_t>(table.data());
    if (address >= first && address - first < table.size()) {
      return table.subspan(address - first);
    }
  }
  return {};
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
                   .title = BorrowedText(original.title),
                   .description = BorrowedText(original.description)};
  }
  return rows;
}

std::uint8_t* OriginalPointer(GazetteText text) {
  // These spans borrow writable module arrays; the policy never changes text.
  return const_cast<std::uint8_t*>(text.data());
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
      original.title = OriginalPointer(row.title);
      original.description = OriginalPointer(row.description);
    }
  }
}

GazetteTitleLabels TitleLabels() {
  GazetteTitleLabels labels;
  for (std::size_t index = 0; index < kGazetteTitleCount; ++index) {
    labels.titles[index] = Label(titleText, index);
    labels.descriptions[index] = Label(titleDescriptions, index);
  }
  labels.locked_title = Label(miscInfo, menu9_misc_info::index::kNoneClear);
  labels.locked_description =
      Label(miscInfo, menu9_misc_info::index::kConditionsNotMet);
  return labels;
}

GazetteStatisticLabels StatisticLabels() {
  GazetteStatisticLabels labels;
  for (std::size_t index = 0; index < kGazetteStatisticCount; ++index) {
    labels.titles[index] = Label(statHeaders, index);
    labels.descriptions[index] = Label(statDescriptions, index);
  }
  return labels;
}

class LiveNumberTarget final : public TitleNumberTarget {
 public:
  bool DrawQuad(const Render::UiTexturedQuad& quad) override {
    auto* entry =
        Render::LiveFrameOrderingEntry(Render::LiveOrderingBase::kOverlay, 0);
    if (entry == nullptr) return false;
    auto* storage =
        Render::ReserveLivePrimitiveWords(Render::kUiTexturedQuadWords);
    if (storage == nullptr) return false;
    Render::UiTexturedQuadPacket previous{};
    std::ranges::copy(std::span(storage, Render::kUiTexturedQuadWords),
                      previous.begin());
    Render::LivePacketQueue queue(entry);
    return queue.Emit(
        Render::BuildUiTexturedQuadPacket(quad, previous, queue.ChainLink()));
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
  void SetInformation(GazetteText description) override {
    Framework::SetInformationMessage(framework_, description);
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
  }
  std::int32_t MeasureText(GazetteText text) override {
    return Render::MeasureEncodedTextLine(
        text, Render::LiveVariableFontGlyphWidths());
  }
  void Refuse(std::string_view reason) override { Score::Refuse(reason); }

 private:
  Framework::Context& framework_;
};
}  // namespace

// decomp: setTitleRows (src/MENU/MENU9.PRG/238.c:1727; was _setTitleRows),
// 801056B8.
void CreateLiveTitleRows() {
  auto rows = Rows();
  if (!CreateTitleRows(rows,
                       static_cast<std::uint32_t>(VS::State::scoreData.titles),
                       TitleLabels())) {
    Refuse("title labels outside their tables or without an end");
    return;
  }
  StoreRows(rows, true);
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
  if (!DrawTitleNumber({x, y, number, dimmed != 0}, target)) {
    Refuse("title number outside 0..99 or no primitive capacity/ordering");
  }
}

// decomp: setStatText (src/MENU/MENU9.PRG/238.c:2206; was _setStatText),
// 80106780.
void CreateLiveStatisticRows() {
  auto rows = Rows();
  if (!CreateStatisticRows(rows, StatisticLabels())) {
    Refuse("statistic labels outside their tables or without an end");
    return;
  }
  StoreRows(std::span(rows).first(kGazetteStatisticCount), true);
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
      .no_clear = Label(miscInfo, menu9_misc_info::index::kNoneClear),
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
