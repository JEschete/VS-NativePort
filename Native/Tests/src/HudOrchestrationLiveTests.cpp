#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include <catch2/catch_test_macros.hpp>

#include "Battle/HudLayout.hpp"
#include "Battle/HudOrchestrationLive.hpp"
#include "Battle/HudOrchestrationLiveFixture.hpp"
#include "Input/Actions.hpp"
#include "Render/FrameDrawListProbe.hpp"
#include "Render/InterfaceArt.hpp"
#include "State/StateFlags.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace {
namespace b = VS::Battle;
namespace f = hud_orchestration_live_fixture;

const VS::Render::NativeTextureMaterial& Material(
    const VS::Render::DrawPolygon& draw) {
  if (!draw.material.native_texture) FAIL("missing HUD image");
  return *draw.material.native_texture;
}

int CheckTimerGlyph(const render_tests::ListedItem& item, char character,
                    int x) {
  const auto glyph = static_cast<std::uint8_t>(character - ' ');
  const auto& cell = VS::test_support::StockCompactFont().glyphs.at(glyph);
  const auto& draw = item.polygon;
  CHECK(item.slot == 17);
  CHECK_FALSE(draw.material.semi_transparent);
  CHECK(Material(draw).palette_row == 14);
  const auto& origin = draw.corners.front();
  CHECK(origin.x == x);
  CHECK(origin.y == 200);
  CHECK(origin.u == cell.x);
  CHECK(origin.v == cell.y);
  CHECK(draw.corners.back().x == x + cell.width);
  CHECK(draw.corners.back().y == 200 + cell.height);
  return cell.advance;
}
}  // namespace

TEST_CASE(
    "HUD dragging preserves the grab point, supports free and snapped "
    "positions and cancels",
    "[hud-layout]") {
  b::HudEditor editor;
  REQUIRE(editor.Begin());
  const auto original = editor.Layout();
  editor.Grab(11, 10);
  editor.Drag(78, 69);
  CHECK(editor.Bounds(b::HudItem::kHealth).x == 75);
  CHECK(editor.Bounds(b::HudItem::kHealth).y == 67);
  editor.Process(VS::Input::Select, 0);
  editor.Drag(78, 69);
  editor.Release();
  editor.Drag(0, 0);
  CHECK(editor.Bounds(b::HudItem::kHealth).x == 72);
  CHECK(editor.Bounds(b::HudItem::kHealth).y == 64);
  editor.Cancel();
  CHECK(editor.Layout() == original);
}

TEST_CASE(
    "A resized minimap keeps its local scissor and never moves the other "
    "gauges",
    "[hud-layout]") {
  b::HudEditor editor;
  REQUIRE(editor.Begin());
  const auto hp = editor.Bounds(b::HudItem::kHealth);
  editor.Grab(220, 160);
  editor.Drag(500, 500);
  for (int i = 0; i < 6; ++i) editor.Resize(true);
  auto draw = VS::Render::SolidRectangle({216, 156, 96, 64}, 0);
  draw.clip = VS::Render::ScreenRect{216, 156, 96, 64};
  editor.Transform(b::HudItem::kMap, draw);
  CHECK(editor.Bounds(b::HudItem::kMap) ==
        VS::Render::ScreenRect{122, 92, 198, 132});
  CHECK(draw.clip == VS::Render::ScreenRect{124, 94, 192, 128});
  CHECK(draw.corners.back().x == 316);
  CHECK(editor.Bounds(b::HudItem::kHealth) == hp);
}

TEST_CASE("Wide HUD edits reach both edges and survive a narrower view",
          "[hud-layout][aspect]") {
  VS::test_support::ScratchDataRoot scratch("hud-test");
  const auto path = scratch.Root() / "hud-layout.json";
  b::HudEditor editor;
  editor.Load(path);
  editor.BeginFrame(53);
  REQUIRE(editor.Begin());
  const auto map = editor.Bounds(b::HudItem::kMap);
  CHECK(map.x == 321);
  editor.Grab(map.x, map.y);
  editor.Drag(0, 0);
  CHECK(editor.Bounds(b::HudItem::kMap).x == 0);
  editor.Drag(426, 100);
  CHECK(editor.Bounds(b::HudItem::kMap).x == 327);
  REQUIRE(editor.Save());
  editor.Load(path);
  REQUIRE(editor.Enable(true));
  CHECK(editor.Bounds(b::HudItem::kMap).x == 221);
  editor.BeginFrame(53);
  CHECK(editor.Bounds(b::HudItem::kMap).x == 327);
}

namespace {
void SaveCenteredHealth(b::HudEditor& editor) {
  const auto stock = editor.Bounds(b::HudItem::kHealth);
  REQUIRE(editor.Begin());
  editor.Grab(stock.x, stock.y);
  editor.Drag(150, 100);
  editor.Process(VS::Input::Triangle, 0);
  REQUIRE(editor.Bounds(b::HudItem::kHealth) != stock);
  REQUIRE(editor.Save());
  REQUIRE(editor.Enable(true));
}
}  // namespace

TEST_CASE("Menu gauges borrow stock positions without modifying field edits",
          "[hud-layout][menu-hud]") {
  b::HudEditor editor;
  editor.BeginFrame(53);
  const auto stock = editor.Bounds(b::HudItem::kHealth);
  SaveCenteredHealth(editor);
  const auto moved = editor.Bounds(b::HudItem::kHealth);
  editor.BeginFrame(53, b::HudView::kMenu);
  CHECK(editor.Bounds(b::HudItem::kHealth) == stock);
  CHECK(editor.ShowLabels());
  editor.BeginFrame(53, b::HudView::kOptions);
  CHECK(editor.Bounds(b::HudItem::kHealth) == moved);
  editor.BeginFrame(53);
  CHECK(editor.Bounds(b::HudItem::kHealth) == moved);
  CHECK_FALSE(editor.ShowLabels());
}

TEST_CASE("Weapon samples never enter a saved HUD draft",
          "[hud-layout][hud-sample]") {
  b::HudEditor editor;
  const auto stock = editor.Layout();
  REQUIRE(editor.Begin());
  editor.Process(VS::Input::L3, 0);
  CHECK(editor.Sample() == b::HudSample::kShort);
  editor.Process(0, VS::Input::L3);
  CHECK(editor.Sample() == b::HudSample::kShort);
  editor.Process(VS::Input::L3, 0);
  CHECK(editor.Sample() == b::HudSample::kLong);
  REQUIRE(editor.Save());
  CHECK(editor.Layout() == stock);
  CHECK(editor.Sample() == b::HudSample::kOff);
}

TEST_CASE("Buff icons and counts move as a group", "[hud-layout]") {
  b::HudEditor editor;
  REQUIRE(editor.Begin());
  editor.Grab(160, 8);
  editor.Drag(220, 80);
  auto icon = VS::Render::SolidRectangle({160, 8, 16, 16}, 0);
  auto counter = VS::Render::SolidRectangle({148, 8, 4, 4}, 0);
  editor.Transform(b::HudItem::kBuffs, icon);
  editor.Transform(b::HudItem::kBuffs, counter);
  CHECK(icon.corners.front().x == 220);
  CHECK(counter.corners.front().x == 208);
}

TEST_CASE("Field widgets retain saved labels across the menu frame boundary",
          "[hud-layout]") {
  b::HudEditor editor;
  REQUIRE(editor.Begin());
  editor.Process(VS::Input::Triangle, 0);
  REQUIRE(editor.Save());
  REQUIRE(editor.Enable(true));
  CHECK_FALSE(editor.ShowLabels());
  editor.BeginFrame();
  CHECK_FALSE(editor.ShowLabels());
  REQUIRE(editor.Begin());
  editor.Process(VS::Input::Start, 0);
  CHECK(editor.ResetPending());
  editor.Process(VS::Input::Start, 0);
  CHECK(editor.Layout() == b::HudLayout{});
}

TEST_CASE("F00729 Live retains the signed command without changing cue frames",
          "[hud-orchestration-live][F00729]") {
  f::LiveState fixture;
  const auto cue = VS::Battle::abilityTimingCueFrames;
  b::SetLiveActorMarkersHidden(0x12348001);
  CHECK(VS::Battle::actorMarkersHidden == -32767);
  CHECK(VS::Battle::abilityTimingCueFrames == cue);
  b::SetLiveActorMarkersHidden(0x10000);
  CHECK(VS::Battle::actorMarkersHidden == 0);
}

TEST_CASE("F00730 Live bulk fill does not consume neighboring native records",
          "[hud-orchestration-live][F00730]") {
  f::LiveState fixture;
  VS::Battle::actorMarkersHidden = -123;
  VS::Battle::ashleyStatusLabelsSuppressed = -234;
  VS::Battle::actorMarkers[16] = 77;
  b::SetLiveActorMarker(0, 0x1234ABC0);
  CHECK(std::ranges::all_of(
      std::span(VS::Battle::actorMarkers).first<16>(),
      [](char value) { return static_cast<unsigned char>(value) == 0xC0; }));
  CHECK(VS::Battle::actorMarkers[16] == 77);
  CHECK(VS::Battle::actorMarkersHidden == -123);
  CHECK(VS::Battle::ashleyStatusLabelsSuppressed == -234);
  b::SetLiveActorMarker(15, 0x40);
  b::SetLiveActorMarker(15, 0x80);
  b::SetLiveActorMarker(15, 7);
  CHECK(static_cast<unsigned char>(VS::Battle::actorMarkers[15]) == 0x87);
}

TEST_CASE("F00743 Live re-entry never changes the marker visibility command",
          "[hud-orchestration-live][F00743]") {
  f::LiveState fixture;
  VS::Battle::actorMarkersHidden = -456;
  VS::Battle::ashleyStatusLabelsSuppressed = -1;
  b::SuppressLiveAshleyStatusLabels();
  b::SuppressLiveAshleyStatusLabels();
  CHECK(VS::Battle::ashleyStatusLabelsSuppressed == 1);
  CHECK(VS::Battle::actorMarkersHidden == -456);
}

TEST_CASE("F01361 Live hidden panel needs no actor or render target",
          "[hud-orchestration-live][F01361]") {
  f::LiveState fixture;
  VS::Battle::characterState = nullptr;
  fixture.frame.Disconnect();
  VS::Battle::shortcutHudAnimationStep = 11;
  VS::Battle::shortcutHudRequested = static_cast<char>(255);
  b::DrawLiveShortcutHud();
  CHECK(VS::Battle::shortcutHudAnimationStep == 10);
  CHECK(VS::Battle::shortcutHudRequested == 0);
  CHECK(fixture.frame.UsedWords() == 0);
}

TEST_CASE("F01361 Live emits both actual sprite rows and reverse digit owners",
          "[hud-orchestration-live][F01361]") {
  f::LiveState fixture;
  VS::Battle::shortcutHudRequested = 1;
  VS::Battle::shortcutHudAnimationStep = 0;
  b::DrawLiveShortcutHud();
  CHECK(fixture.frame.UsedWords() == 0);
  CHECK(VS::Battle::shortcutHudRequested == 0);
  const auto draws = render_tests::ListedItems();
  REQUIRE(draws.size() == 7);
  const auto& digit = draws.back().polygon;
  CHECK(Material(digit).palette_row == 31);
  CHECK(digit.corners.front().u == 0);
  CHECK(digit.corners.front().v == 128);
  CHECK(digit.corners.back().u == 16);
  CHECK(digit.corners.back().v == 144);
}

TEST_CASE("F01362 Live invisible state does not require unused render state",
          "[hud-orchestration-live][F01362]") {
  f::LiveState fixture;
  fixture.frame.Disconnect();
  VS::Battle::hudHidden = static_cast<char>(255);
  VS::Battle::hudSlideOffset = 0x200000;
  b::DrawLiveBattleHud();
  CHECK(fixture.frame.UsedWords() == 0);
  CHECK(VS::Battle::hudSlideOffset == 0x200000);
}

TEST_CASE(
    "Only Enhanced Options lets the information panel cover limbs normally",
    "[hud-orchestration-live][menu-hud]") {
  f::LiveState fixture;
  auto& box = std::span(VS::Menu::textBoxes)[7];
  box.open_duration = 4;
  box.state = 5;
  auto& editor = b::LiveHudEditor();
  editor.BeginFrame(0, b::HudView::kOptions);
  b::DrawLiveBattleHud();
  editor.BeginFrame();
  const auto options = render_tests::ListedItems().size();
  b::DrawLiveBattleHud();
  CHECK(options == 15);
  CHECK(render_tests::ListedItems().size() - options < options);
}

TEST_CASE("F01362 Live uses real limb colors and compact zero-risk font",
          "[hud-orchestration-live][F01362]") {
  f::LiveState fixture;
  fixture.actor.stats.limbs[0].hp = 0;
  b::DrawLiveBattleHud();
  const auto draws = render_tests::ListedItems();
  REQUIRE(draws.size() == 15);
  const auto& limb = draws.front().polygon;
  const auto& corner = limb.corners.front();
  CHECK_FALSE(limb.material.semi_transparent);
  CHECK((corner.red | (std::uint32_t{corner.green} << 8) |
         (std::uint32_t{corner.blue} << 16)) ==
        VS::Battle::limbStatusColors[0]);
  CHECK(Material(limb).palette_row == 12);
  CHECK((corner.u | (std::uint32_t{corner.v} << 8)) ==
        (VS::Battle::limbDisplaySpriteTexCoords[0] & 0xFFFF));
  for (const auto& glyph : std::span(draws).subspan(5)) {
    CHECK(glyph.slot == 15);
    CHECK(Material(glyph.polygon).palette_row == 14);
  }
  CHECK(fixture.frame.UsedWords() == 0);
}

TEST_CASE("F01362 Live indicator modulates color rather than screen position",
          "[hud-orchestration-live][F01362]") {
  f::LiveState fixture;
  VS::Battle::hudHidden = 1;
  VS::Battle::hudSlideOffset = 0x200000;
  VS::Battle::hudBattleMode = 2;
  VS::Battle::battleModeIndicatorStep = 4;
  VS::Battle::battleModeIndicatorWobble = 1024;
  b::DrawLiveBattleHud();
  const auto draws = render_tests::ListedItems();
  REQUIRE(draws.size() == 1);
  CHECK(draws.front().polygon.corners[0] ==
        VS::Render::DrawCorner{236, -27, 192, 64, 64, 64, 0});
  CHECK(draws.front().polygon.material.semi_transparent);
  CHECK(fixture.frame.UsedWords() == 0);
  CHECK(VS::Battle::battleModeIndicatorWobble == 1152);
}

TEST_CASE(
    "F01384 Live renders all eight original glyphs with their full widths",
    "[hud-orchestration-live][F01384]") {
  f::LiveState fixture;
  VS::State::SceneTimer timer{};
  timer.time.minutes = 12;
  timer.time.seconds = 34;
  VS::State::stateFlags.puzzle_timer_hundredths = 56;
  VS::Battle::puzzleTimerTextPointer = nullptr;
  b::DrawLivePuzzleTimer(&timer);
  CHECK(std::string_view(VS::Battle::puzzleTimerText.data()) == "12:34:56");
  CHECK(VS::Battle::puzzleTimerTextPointer == nullptr);
  CHECK(fixture.frame.UsedWords() == 0);
  const auto draws = render_tests::ListedItems();
  const std::string_view expected = "12:34:56";
  REQUIRE(draws.size() == expected.size());
  int x = 128;
  for (std::size_t i = 0; i < expected.size(); ++i) {
    x += CheckTimerGlyph(draws.at(draws.size() - 1 - i), expected.at(i), x);
  }
}

TEST_CASE("F01384 Live saturation and repeat entry consume only timer values",
          "[hud-orchestration-live][F01384]") {
  f::LiveState fixture;
  VS::State::SceneTimer timer{};
  timer.time.hours = -128;
  VS::State::stateFlags.puzzle_timer_hundredths = -1;
  b::DrawLivePuzzleTimer(&timer);
  CHECK(std::string_view(VS::Battle::puzzleTimerText.data()) == "59:59:99");
  timer = {};
  VS::State::stateFlags.puzzle_timer_hundredths = 0;
  b::DrawLivePuzzleTimer(&timer);
  CHECK(std::string_view(VS::Battle::puzzleTimerText.data()) == "00:00:00");
  CHECK(VS::Render::FieldDrawCount() == 16);
  CHECK(fixture.frame.UsedWords() == 0);
}
