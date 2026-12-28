#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Audio/SoundPlaybackLive.hpp"
#include "Battle/HudRenderingLiveFixture.hpp"
#include "Core/RandomLive.hpp"
#include "Core/Text/TextCode.hpp"
#include "Input/Actions.hpp"
#include "Input/ControllerLive.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/FilesLive.hpp"
#include "Menu/FilesLiveState.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/GazetteTerminalLiveFixture.hpp"
#include "Menu/Score/Encyclopedia.hpp"
#include "Menu/Score/GazetteCameraLive.hpp"
#include "Menu/Score/GazetteRowsLive.hpp"
#include "Menu/Score/GazetteStatisticsLive.hpp"
#include "Menu/Score/GazetteTerminalLive.hpp"
#include "Menu/Score/Records.hpp"
#include "Render/Display.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/Frame.hpp"
#include "Render/Render.hpp"
#include "Render/UiPrimitives.hpp"
#include "Save/MemoryCard/GameFilesLive.hpp"
#include "Save/MemoryCard/SaveImage.hpp"
#include "State/PlayTime.hpp"
#include "TestSupport/CompactFontFixture.hpp"
#include "Title/SaveFiles.hpp"

using VS::Legacy::ClearOTagR;
using VS::Legacy::getaddr;
using VS::Legacy::getClut;
using VS::Legacy::getTPage;
using VS::Legacy::GpuHandle;
using VS::Legacy::isendprim;
using VS::Legacy::LINE_G2;
using VS::Legacy::nextPrim;
using VS::Legacy::P_TAG;
using VS::Legacy::POLY_F4;
using VS::Legacy::POLY_FT4;

namespace {
namespace files = VS::Menu::Files;

files::Context LiveFiles() {
  return {.state = files::LiveFilesState(), .host = files::LiveFilesHost()};
}

struct EmptySlotsFixture {
  decltype(VS::Input::LiveControllerState().buttons.pressed) saved_pressed =
      VS::Input::LiveControllerState().buttons.pressed;
  decltype(VS::Input::LiveControllerState().buttons.repeat) saved_repeat =
      VS::Input::LiveControllerState().buttons.repeat;
  const VS::Content::CardMessages* saved_table = files::dataMessages;
  decltype(files::memoryCardMessage) saved_message = files::memoryCardMessage;
  int saved_cursor = VS::Menu::Files::selectCursorXy;
  std::array<files::Element, files::kElementCount> saved_elements =
      files::LiveFilesState().elements;
  static constexpr std::size_t kSummarySlots = 5;
  VS::Content::CardMessages text{};
  std::array<std::uint32_t, 0x180> sfx_offsets{};
  std::array<std::uint16_t, 0x180> sfx_selectors{};
  VS::Audio::Playback::ScopedLiveEffectTables sfx_tables{
      {.program_offsets = sfx_offsets,
       .bank_selectors = sfx_selectors,
       .program_data = {}}};

  EmptySlotsFixture() {
    VS::Save::MemoryCard::ResetLiveCardWorkspace();
    for (int slot = 0; slot < static_cast<int>(kSummarySlots); ++slot) {
      VS::Save::MemoryCard::LiveCardSummary(slot)->summary.base.slot_state =
          VS::Save::CardFileSlotStatus::kAvailable;
    }
    files::dataMessages = &text;
    // Input feedback needs a bound bank, even when no sound programs exist.
    sfx_offsets.fill(UINT32_MAX);
    VS::Input::LiveControllerState().buttons.pressed = 0;
    VS::Input::LiveControllerState().buttons.repeat = 0;
  }

  ~EmptySlotsFixture() {
    files::LiveFilesState().elements = saved_elements;
    VS::Save::MemoryCard::CloseLiveCardWorkspace();
    files::dataMessages = saved_table;
    VS::Menu::Files::memoryCardMessage = saved_message;
    VS::Menu::Files::selectCursorXy = saved_cursor;
    VS::Input::LiveControllerState().buttons.pressed = saved_pressed;
    VS::Input::LiveControllerState().buttons.repeat = saved_repeat;
  }

  void CheckEmptySlotInput() const {
    files::Context context = LiveFiles();
    for (size_t index = 0; index < kSummarySlots; ++index) {
      VS::Input::LiveControllerState().buttons.pressed = VS::Input::Circle;
      CHECK(files::UpdateLoadFiles(context, 0) == 0);
      CHECK(VS::Menu::Files::selectCursorXy != 0);
      VS::Input::LiveControllerState().buttons.pressed = 0;
      VS::Input::LiveControllerState().buttons.repeat = VS::Input::Down;
      CHECK(files::UpdateLoadFiles(context, 0) == 0);
      VS::Input::LiveControllerState().buttons.repeat = 0;
    }
  }
};

struct ClockFixture {
  VS::Render::FrameScratch saved_frame = VS::Render::FrameScratchpad();
  void* saved_buffer = VS::Render::legacyPrimitiveBuffers[0];
  void* saved_table = VS::Render::legacyOrderingTables[0];
  int saved_framebuffer = VS::Render::frameBuf;
  VS::State::PlayTime saved_time = VS::State::playTime;
  std::uint32_t saved_random = VS::Core::interfaceRandomState;
  VS::test_support::CompactFontFixture compact;
  std::vector<std::uint32_t> storage = std::vector<std::uint32_t>(
      0x20000 / sizeof(std::uint32_t) + 2, 0xDEADBEEF);
  std::array<std::uint32_t, 32> ordering{};

  ClockFixture() {
    VS::Render::frameBuf = 0;
    VS::Render::legacyPrimitiveBuffers[0] = storage.data() + 1;
    // The live chain lookups only accept the frame's own ordering table.
    VS::Render::legacyOrderingTables[0] = ordering.data();
    VS::Render::FrameScratchpad().ordering_table = ordering.data() + 18;
    VS::Render::FrameScratchpad().overlay_ordering_table = ordering.data() + 2;
    VS::Core::interfaceRandomState = 0;
    ResetPackets();
  }

  ~ClockFixture() {
    VS::Render::FrameScratchpad() = saved_frame;
    VS::Render::legacyPrimitiveBuffers[0] = saved_buffer;
    VS::Render::legacyOrderingTables[0] = saved_table;
    VS::Render::frameBuf = saved_framebuffer;
    VS::State::playTime = saved_time;
    VS::Core::interfaceRandomState = saved_random;
  }

  void ResetPackets() {
    ClearOTagR(ordering.data(), static_cast<int>(ordering.size()));
    VS::Render::FrameScratchpad().primitive_cursor = storage.data() + 1;
  }

  std::string Clock(int y = 200) const {
    std::vector<std::pair<int16_t, char>> glyphs;
    const void* packet = &ordering.back();
    for (size_t count = 0; packet != nullptr && count < 4096; ++count) {
      const auto* tag = static_cast<const P_TAG*>(packet);
      if (tag->len == 4) {
        const auto* words = static_cast<const std::uint32_t*>(packet);
        if ((words[2] >> 16) == static_cast<unsigned>(y)) {
          const unsigned uv = words[3];
          const unsigned index = (uv & 0xFE) + (((uv >> 8) & 0xFF) == 86);
          glyphs.emplace_back(static_cast<int16_t>(words[2] & 0xFFFF),
                              static_cast<char>(index + ' '));
        }
      }
      packet = isendprim(packet) ? nullptr : nextPrim(packet);
    }
    REQUIRE(packet == nullptr);
    std::sort(glyphs.begin(), glyphs.end());
    std::string result;
    for (const auto& [position, character] : glyphs) {
      (void)position;
      result += character;
    }
    return result;
  }
};
}  // namespace

TEST_CASE("Data play time uses mutable digits and retains overflow formatting",
          "[render][menu][data][clock]") {
  ClockFixture fixture;
  const unsigned hours = GENERATE(0u, 12u, 99u, 100u);
  VS::State::playTime = {.frames = 0,
                         .seconds = 56,
                         .minutes = 34,
                         .hours = static_cast<std::int8_t>(hours)};
  const auto saved = VS::State::playTime;
  const auto expected =
      hours >= 100 ? "100:00:00:00" : std::format("{:02}:34:56:00", hours);
  files::Context context = LiveFiles();
  files::DataMenuScreen screen;
  files::DrawPlayTime(context, screen);
  CHECK(fixture.Clock() == expected);
  CHECK(VS::State::playTime == saved);
  CHECK(fixture.storage.front() == 0xDEADBEEF);
  CHECK(fixture.storage.back() == 0xDEADBEEF);
  files::ResetLiveFilesStatics();
  fixture.ResetPackets();
  files::DrawPlayTime(context, screen);
  CHECK(fixture.Clock() == expected);
  CHECK(VS::State::playTime == saved);
}

TEST_CASE("Data menu clock text belongs to its screen instance",
          "[render][menu][data][ownership]") {
  ClockFixture fixture;
  files::Context context = LiveFiles();
  files::DataMenuScreen screen;
  files::DataMenuScreen other_screen;
  other_screen.play_time[0] = 'X';

  files::DrawPlayTime(context, screen);
  const auto first_text = screen.play_time;
  CHECK(other_screen.play_time[0] == 'X');
  CHECK(other_screen.play_time != first_text);

  fixture.ResetPackets();
  files::DrawPlayTime(context, other_screen);
  CHECK(screen.play_time == first_text);
  CHECK(other_screen.play_time == first_text);
}

TEST_CASE("Game Over fade links packets through native handles",
          "[render][menu][game-over]") {
  ClockFixture render;
  EmptySlotsFixture input;
  files::Context context = LiveFiles();
  files::GameOverScreen screen;
  files::GameOverScreen other_screen;
  files::UpdateGameOverChoices(context, screen, true);
  files::UpdateGameOverChoices(context, other_screen, true);
  for (int frame = 0; frame < 16; ++frame) {
    VS::Input::LiveControllerState().buttons.pressed = 0;
    CHECK(files::UpdateGameOverChoices(context, screen, false) == 0);
  }
  CHECK(screen.choices.color1 != other_screen.choices.color1);

  VS::Input::LiveControllerState().buttons.pressed = VS::Input::Start;
  CHECK(files::UpdateGameOverChoices(context, screen, false) == 0);
  CHECK(other_screen.choices.color1 == 0);
  VS::Input::LiveControllerState().buttons.pressed = 0;
  const auto* fade_packet = VS::Render::FrameScratchpad().primitive_cursor;
  CHECK(files::UpdateGameOverChoices(context, screen, false) == 0);
  CHECK(nextPrim(render.ordering.data() + 2) == fade_packet);
  CHECK(getaddr(render.ordering.data() + 2) == GpuHandle(fade_packet));
  files::UpdateGameOverChoices(context, screen, true);
  (void)input;
}

TEST_CASE("Empty Load summaries remain unavailable and can be cancelled",
          "[menu][data][empty]") {
  EmptySlotsFixture fixture;
  const int port = GENERATE(1, 2);
  files::Context context = LiveFiles();
  CHECK(files::UpdateLoadFiles(context, port) == 0);
  CHECK(files::UpdateLoadFiles(context, 0) == 0);
  for (size_t index = 0; index < EmptySlotsFixture::kSummarySlots; ++index) {
    CHECK(files::LiveFilesState().elements[index + 5].slot_unavailable != 0);
  }
  fixture.CheckEmptySlotInput();
  VS::Input::LiveControllerState().buttons.pressed = VS::Input::Cross;
  CHECK(files::UpdateLoadFiles(context, 0) == -1);
  CHECK(VS::Menu::Files::selectCursorXy == 0);
}

TEST_CASE("Score list numbers retain every original digit and native link",
          "[render][menu][score][digits]") {
  const bool enemy = GENERATE(false, true);
  const bool dimmed = GENERATE(false, true);
  ClockFixture fixture;
  const int digits = enemy ? 3 : 2;
  const int rows = enemy ? 78 : 32;
  for (int number = 1; number <= rows; ++number) {
    fixture.ResetPackets();
    const auto* first = static_cast<const POLY_FT4*>(
        VS::Render::FrameScratchpad().primitive_cursor);
    const void* initial_next = nextPrim(fixture.ordering.data() + 2);
    if (enemy) {
      VS::Menu::Score::DrawLiveEnemyNumber(100, 50, number, dimmed);
    } else {
      VS::Menu::Score::DrawLiveTitleNumber(100, 50, number, dimmed);
    }
    CHECK(VS::Render::FrameScratchpad().primitive_cursor == first + digits);
    CHECK(nextPrim(fixture.ordering.data() + 2) == first + digits - 1);
    const auto text =
        enemy ? std::format("{:03}", number) : std::format("{:02}", number);
    for (int index = 0; index < digits; ++index) {
      const auto& packet = first[index];
      const int u = (text[digits - index - 1] - '0') * 6;
      const int x = 100 + (enemy ? 24 : 19) - index * 5;
      const int shade = dimmed ? 32 : 128;
      CHECK((std::array<int, 14>{packet.code, packet.r0, packet.g0, packet.b0,
                                 packet.x0, packet.y0, packet.x3, packet.y3,
                                 packet.u0, packet.v0, packet.u3, packet.v3,
                                 packet.clut, packet.tpage} ==
             std::array<int, 14>{0x2E, shade, shade, shade, x, 46, x + 6, 56, u,
                                 0, u + 6, 10, getClut(dimmed ? 880 : 832, 223),
                                 getTPage(0, dimmed ? 1 : 0, 768, 0)}));
      CHECK(nextPrim(&packet) ==
            (index == 0 ? initial_next : first + index - 1));
    }
  }
  CHECK(fixture.storage.front() == 0xDEADBEEF);
  CHECK(fixture.storage.back() == 0xDEADBEEF);
}

namespace {
void CheckScoreLine(const render_tests::ListedItem& item, int y) {
  const auto& draw = item.polygon;
  CHECK(item.slot == 4);
  CHECK(VS::Render::IsFieldLine(draw));
  CHECK(draw.material.semi_transparent);
  CHECK(draw.material.dither == true);
  CHECK(draw.material.solid_blend == VS::Render::BlendMode::kAdd);
  CHECK((draw.corners[0].x == 60 && draw.corners[1].x == 159));
  CHECK((draw.corners[0].y == y && draw.corners[1].y == y));
}

void CheckScorePanel(const std::vector<render_tests::ListedItem>& items,
                     bool entering, bool arrow) {
  namespace r = VS::Render;
  REQUIRE(items.size() == 12U + entering + arrow);
  if (arrow) {
    CHECK(items.front().slot == 3);
    CHECK(items.front().polygon.material.textured);
    CHECK(items.front().polygon.corners[0].u == (entering ? 0 : 16));
  }
  for (std::size_t i = 0; i < 12; ++i) {
    CheckScoreLine(items[i + arrow], 80 + static_cast<int>(i));
  }
  const r::ScreenRect rows{60, 80, 100, 12};
  const auto expected = entering ? r::UnderlayShade{120, -8, rows, 256}
                                 : r::UnderlayShade{32, 8, rows, 256};
  CHECK(items.back().polygon.underlay == expected);
  if (entering) {
    CHECK(items.back().polygon.corners[0] == r::DrawCorner{62, 92});
  }
}
}  // namespace

TEST_CASE("Score scroll fades preserve twelve lines, underlay and arrow layers",
          "[render][menu][score][scroll]") {
  ClockFixture fixture;
  hud_rendering_fixture::InterfaceScene scene;
  scene.Open(fixture.ordering);
  using VS::Menu::Framework::RowState;
  VS::Menu::Framework::MenuRow row{};
  row.text[0] = static_cast<std::uint8_t>(VS::Core::TextCode::kPrintString);
  row.x = 60;
  row.y = 80;
  row.w = 100;
  row.background_width = 100;
  row.state = GENERATE(RowState::kInactive, RowState::kIdle);
  row.is_scrollable = GENERATE(1, 2);
  const auto gradient = GENERATE(0, 8);
  row.gradient_state = static_cast<std::uint8_t>(gradient);
  const auto before = fixture.ordering;
  VS::Menu::Score::RenderLiveScrollableRow(&row);
  CheckScorePanel(render_tests::ListedItems(), row.is_scrollable == 1,
                  row.state == RowState::kIdle);
  CHECK(row.gradient_state == (gradient == 0 ? 0 : 7));
  CHECK(VS::Render::FrameScratchpad().primitive_cursor ==
        fixture.storage.data() + 1);
  CHECK(fixture.ordering == before);
  CHECK(std::ranges::all_of(fixture.storage,
                            [](auto word) { return word == 0xDEADBEEF; }));
}

namespace {
struct ScoreViewerFixture : gazette_terminal_live_tests::TerminalFixture {
  ClockFixture clock;

  ScoreViewerFixture() { BorrowMon(); }
};
}  // namespace

TEST_CASE("Score encyclopedia viewer retains the complete original ID header",
          "[render][menu][score][viewer]") {
  const int selected = GENERATE(0, 77, 12, 24, 10, 16, 18);
  ScoreViewerFixture fixture;
  VS::Menu::Score::ScoreScreen().selected_enemy =
      static_cast<int16_t>(selected);
  VS::Menu::Score::RenderLiveEnemyViewer(8, 3);
  CHECK(fixture.clock.Clock(160) ==
        std::format("NO.   {:03}/078", selected + 1));
  CHECK(fixture.clock.storage.front() == 0xDEADBEEF);
  CHECK(fixture.clock.storage.back() == 0xDEADBEEF);
}

TEST_CASE("Score viewer banners use the native main ordering pointer",
          "[render][menu][score][banner]") {
  ClockFixture fixture;
  const auto* first = static_cast<const LINE_G2*>(
      VS::Render::FrameScratchpad().primitive_cursor);
  VS::Menu::Score::DrawLiveEnemyBanner(8, 18, 96, 12, 3);
  const size_t bytes =
      11 * sizeof(LINE_G2) + sizeof(POLY_F4) + 3 * sizeof(std::uint32_t);
  CHECK(VS::Render::FrameScratchpad().primitive_cursor ==
        reinterpret_cast<const std::uint8_t*>(first) + bytes);
  CHECK(nextPrim(fixture.ordering.data() + 25) ==
        reinterpret_cast<const std::uint8_t*>(first) + bytes -
            3 * sizeof(std::uint32_t));
  CHECK(fixture.storage.front() == 0xDEADBEEF);
  CHECK(fixture.storage.back() == 0xDEADBEEF);
}
