#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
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
  hud_rendering_fixture::InterfaceScene scene;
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
    scene.Open(ordering);
    ClearOTagR(ordering.data(), static_cast<int>(ordering.size()));
    VS::Render::FrameScratchpad().primitive_cursor = storage.data() + 1;
  }

  std::string Clock(int y = 200) const {
    std::vector<std::pair<int16_t, char>> glyphs;
    for (const auto& draw : render_tests::ListedItems()) {
      const auto& first = draw.polygon.corners.front();
      if (first.y != y) continue;
      CHECK(draw.slot == 13);
      const unsigned index = (first.u & 0xFEU) + (first.v == 86);
      glyphs.emplace_back(first.x, static_cast<char>(index + ' '));
    }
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

namespace {
void BindChoices(files::GameOverScreen& screen) {
  auto source = std::make_shared<VS::Content::NativeImage>();
  source->depth = VS::Content::ImageDepth::kIndexed4;
  source->width = 96;
  source->height = 128;
  source->indices.assign(std::size_t{source->width} * source->height, 1);
  source->palettes.assign(4, std::vector<std::uint16_t>(16, 0x801F));
  auto texture = VS::Render::TextureInstance::Create(std::move(source));
  if (!texture) FAIL(texture.error());
  screen.artwork =
      std::make_shared<VS::Render::TextureInstance>(*std::move(texture));
}

void CheckChoiceFade() {
  const auto draws = render_tests::ListedItems();
  REQUIRE(draws.size() == 1);
  CHECK(draws.front().slot == 2);
  const auto& fade = draws.front().polygon;
  CHECK(fade.material.semi_transparent);
  CHECK(fade.material.solid_blend == VS::Render::BlendMode::kSubtract);
  CHECK(fade.corners[0].red == 0);
  CHECK(fade.corners[3].x == 320);
  CHECK(fade.corners[3].y == 240);
}
}  // namespace

TEST_CASE("Game Over fade subtracts on the front layer after the last choice",
          "[render][menu][game-over]") {
  hud_rendering_fixture::LiveFrame render;
  EmptySlotsFixture input;
  files::Context context = LiveFiles();
  files::GameOverScreen screen;
  files::GameOverScreen other_screen;
  BindChoices(screen);
  files::UpdateGameOverChoices(context, screen, true);
  files::UpdateGameOverChoices(context, other_screen, true);
  for (int frame = 0; frame < 16; ++frame) {
    render.scene.Open(render.ordering);
    VS::Input::LiveControllerState().buttons.pressed = 0;
    CHECK(files::UpdateGameOverChoices(context, screen, false) == 0);
    CHECK(VS::Render::FieldDrawCount() == 4);
  }
  CHECK(screen.choices.color1 != other_screen.choices.color1);

  VS::Input::LiveControllerState().buttons.pressed = VS::Input::Start;
  CHECK(files::UpdateGameOverChoices(context, screen, false) == 0);
  CHECK(other_screen.choices.color1 == 0);
  VS::Input::LiveControllerState().buttons.pressed = 0;
  render.scene.Open(render.ordering);
  CHECK(files::UpdateGameOverChoices(context, screen, false) == 0);
  CheckChoiceFade();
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

namespace {
void CheckScoreDigit(const render_tests::ListedItem& item,
                     const VS::Render::NativeTextureMaterial& material, int x,
                     int u, int shade) {
  const auto& draw = item.polygon;
  const auto& a = draw.corners.front();
  const auto& b = draw.corners.back();
  CHECK(item.slot == 2);
  CHECK(draw.material.native_texture == material);
  CHECK(draw.material.semi_transparent);
  CHECK_FALSE(draw.material.raw_texture);
  CHECK((std::array<int, 11>{a.red, a.green, a.blue, a.x, a.y, b.x, b.y, a.u,
                             a.v, b.u, b.v} ==
         std::array<int, 11>{shade, shade, shade, x, 46, x + 6, 56, u, 0, u + 6,
                             10}));
}
}  // namespace

TEST_CASE("Score list numbers retain every original digit and front layer",
          "[render][menu][score][digits]") {
  namespace r = VS::Render;
  const bool enemy = GENERATE(false, true);
  const bool dimmed = GENERATE(false, true);
  hud_rendering_fixture::LiveFrame fixture;
  const auto material = fixture.scene.field.Art().Material(
      r::InterfaceSheet::kHud,
      dimmed ? r::InterfacePalette::kDimmedDigit : r::InterfacePalette::kDigits,
      dimmed ? r::BlendMode::kAdd : r::BlendMode::kAverage);
  const int digits = enemy ? 3 : 2;
  const int rows = enemy ? 78 : 32;
  for (int number = 1; number <= rows; ++number) {
    fixture.scene.Open(fixture.ordering);
    if (enemy) {
      VS::Menu::Score::DrawLiveEnemyNumber(100, 50, number, dimmed);
    } else {
      VS::Menu::Score::DrawLiveTitleNumber(100, 50, number, dimmed);
    }
    CHECK(fixture.UsedWords() == 0);
    const auto items = render_tests::ListedItems();
    REQUIRE(items.size() == static_cast<std::size_t>(digits));
    const auto text =
        enemy ? std::format("{:03}", number) : std::format("{:02}", number);
    for (int index = 0; index < digits; ++index) {
      const int u = (text[digits - index - 1] - '0') * 6;
      const int x = 100 + (enemy ? 24 : 19) - index * 5;
      CheckScoreDigit(items.at(index), material, x, u, dimmed ? 32 : 128);
    }
  }
  CHECK(fixture.primitives.front() == 0);
  CHECK(fixture.primitives.back() == 0);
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
  const auto expected = std::format("NO.   {:03}/078", selected + 1);
  CHECK(fixture.Text(expected, 160).text == expected);
  CHECK(fixture.UsedWords() == 0);
  CHECK(fixture.GuardsIntact());
}

TEST_CASE(
    "Score viewer banners submit all lines and the shadow at scene depth seven",
    "[render][menu][score][banner]") {
  hud_rendering_fixture::LiveFrame fixture;
  VS::Menu::Score::DrawLiveEnemyBanner(8, 18, 96, 12, 3);
  const auto items = render_tests::ListedItems();
  REQUIRE(items.size() == 12);
  CHECK(std::ranges::all_of(items,
                            [](const auto& item) { return item.slot == 25; }));
  CHECK(std::ranges::count_if(items, [](const auto& item) {
          return VS::Render::IsFieldLine(item.polygon);
        }) == 11);
  CHECK(items.back().polygon.corner_count == 4);
  CHECK(fixture.UsedWords() == 0);
}
