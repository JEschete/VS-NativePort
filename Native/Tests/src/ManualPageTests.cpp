#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <variant>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Battle/HudRenderingLiveFixture.hpp"
#include "Content/HelpPage.hpp"
#include "Input/Actions.hpp"
#include "Input/ControllerLive.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Manual.hpp"
#include "Menu/ManualIllustration.hpp"
#include "Menu/ManualPage.hpp"
#include "Menu/ManualPageLive.hpp"
#include "Menu/MenuSessionRestore.hpp"
#include "Render/Display.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/Frame.hpp"
#include "Render/Render.hpp"
#include "Render/UiPrimitives.hpp"

using VS::Legacy::ClearOTagR;
using VS::Legacy::DRAWENV;
using VS::Legacy::setRECT;

// Contracts of the manual page's frame (MENUE.PRG 494.c:577-616, 716-881,
// 962-987): content clipping, the page background, the scroll fades, the
// page arrows and the control hint boxes.
namespace {
namespace manual = VS::Menu::manual;
using manual::FlatQuad;
using manual::GradientLine;
using manual::GradientQuad;
using manual::PageArrow;
using manual::PageColor;
using manual::PageDrawResult;
using manual::PagePoint;
using manual::PageTile;
using manual::TexturedQuad;
using VS::Render::ScreenRect;

namespace r = VS::Render;

struct Command {
  using Primitive = std::variant<GradientQuad, TexturedQuad, PageTile,
                                 GradientLine, FlatQuad>;
  std::int32_t slot = 0;
  Primitive primitive;
};

class RecordingTarget final : public manual::PagePrimitiveTarget {
 public:
  std::vector<Command> commands;

  void DrawGradientQuad(std::int32_t slot, const GradientQuad& quad) override {
    commands.push_back({slot, quad});
  }
  void DrawTexturedQuad(std::int32_t slot, const TexturedQuad& quad) override {
    commands.push_back({slot, quad});
  }
  void DrawTile(std::int32_t slot, const PageTile& tile) override {
    commands.push_back({slot, tile});
  }
  void DrawGradientLine(std::int32_t slot, const GradientLine& line) override {
    commands.push_back({slot, line});
  }
  void DrawFlatQuad(std::int32_t slot, const FlatQuad& quad) override {
    commands.push_back({slot, quad});
  }

  template <typename T>
  [[nodiscard]] const T& At(std::size_t index) const {
    REQUIRE(index < commands.size());
    const T* primitive = std::get_if<T>(&commands[index].primitive);
    REQUIRE(primitive != nullptr);
    return *primitive;
  }
};

struct ContentEvent {
  enum class Kind : std::uint8_t { kLines, kIllustration };
  Kind kind = Kind::kLines;
  ScreenRect area{};
  std::size_t index = 0;
};

class RecordingContent final : public manual::PageContentTarget {
 public:
  std::vector<ContentEvent> events;

  void DrawDiagramLines(ScreenRect clip) override {
    events.push_back({.kind = ContentEvent::Kind::kLines, .area = clip});
  }
  void DrawIllustration(std::size_t index, ScreenRect clip) override {
    events.push_back({.kind = ContentEvent::Kind::kIllustration,
                      .area = clip,
                      .index = index});
  }
};

manual::PageCorners Corners(std::int16_t left, std::int16_t top,
                            std::int16_t right, std::int16_t bottom) {
  return {{{left, top}, {right, top}, {left, bottom}, {right, bottom}}};
}

void CheckPanelGradient(const RecordingTarget& target) {
  REQUIRE(target.commands.size() == 1);
  const auto& quad = target.At<GradientQuad>(0);
  CHECK(target.commands[0].slot == manual::kPagePanelSlot);
  CHECK(quad.corners == Corners(8, 52, 317, 187));
  const PageColor left{0x00, 0x20, 0x50};
  const PageColor right{0x00, 0x05, 0x33};
  CHECK(quad.colors ==
        std::array<PageColor, manual::kQuadCorners>{left, right, left, right});
}

TEST_CASE("Page background uses the original left and right gradient stops",
          "[manual-page]") {
  RecordingTarget target;
  CHECK(manual::DrawPageBackground(
            {.x = 8, .y = 52, .width = 310, .height = 136}, 0, target) ==
        PageDrawResult::kDrawn);
  CheckPanelGradient(target);

  RecordingTarget last;
  CHECK(manual::DrawPageBackground({.x = -1, .y = 0, .width = 0, .height = 0},
                                   3, last) == PageDrawResult::kDrawn);
  CHECK(last.At<GradientQuad>(0).corners == Corners(-1, 0, -2, -1));
  CHECK(last.At<GradientQuad>(0).colors[1] == PageColor{0x10, 0x10, 0x08});
}

TEST_CASE("Page background refuses gradients outside its palette",
          "[manual-page]") {
  RecordingTarget target;
  CHECK(manual::DrawPageBackground({}, -1, target) == PageDrawResult::kRefused);
  CHECK(manual::DrawPageBackground({}, manual::kPageGradients, target) ==
        PageDrawResult::kRefused);
  CHECK(target.commands.empty());
}

TEST_CASE("Page arrows bounce up and down from their resting rows",
          "[manual-page]") {
  CHECK(manual::PageArrowTop(PageArrow::kUp, 0) == 40);
  CHECK(manual::PageArrowTop(PageArrow::kUp, 8) == 36);
  CHECK(manual::PageArrowTop(PageArrow::kUp, 9) == 36);
  CHECK(manual::PageArrowTop(PageArrow::kUp, 15) == 37);
  CHECK(manual::PageArrowTop(PageArrow::kDown, 0) == 184);
  CHECK(manual::PageArrowTop(PageArrow::kDown, 8) == 188);
  CHECK(manual::PageArrowTop(PageArrow::kDown, 9) == 188);
  CHECK(manual::PageArrowTop(PageArrow::kDown, 15) == 187);
  // Arithmetic shifts: a negative counter rounds down.
  CHECK(manual::PageArrowTop(PageArrow::kUp, -1) == 41);
  CHECK(manual::PageArrowTop(PageArrow::kDown, -3) == 182);
}

void CheckDownArrow(const TexturedQuad& down) {
  CHECK(down.corners == Corners(152, 185, 168, 201));
  CHECK(down.texels[0] == manual::PageTexel{16, 48});
  CHECK(down.texels[manual::kBottomRight] == manual::PageTexel{32, 64});
  CHECK(down.image == manual::PageImage::kArrow);
}

void CheckUpArrow(const TexturedQuad& up) {
  CHECK(up.corners == Corners(152, 37, 168, 53));
  CHECK(up.texels[0] == manual::PageTexel{0, 48});
  CHECK(up.texels[1] == manual::PageTexel{16, 48});
  CHECK(up.image == manual::PageImage::kDimArrow);
}

TEST_CASE("Page arrows pick their texture and palette by direction and Square",
          "[manual-page]") {
  RecordingTarget target;
  manual::DrawPageArrow(PageArrow::kDown, {.animation_state = 2}, target);
  manual::DrawPageArrow(PageArrow::kUp,
                        {.animation_state = 12, .square_held = true}, target);
  REQUIRE(target.commands.size() == 2);
  CHECK(target.commands[0].slot == manual::kPageFadeSlot);
  CheckDownArrow(target.At<TexturedQuad>(0));
  CheckUpArrow(target.At<TexturedQuad>(1));
}

void CheckFadeChunks(const RecordingTarget& target, std::size_t row,
                     std::int16_t top) {
  const auto level = manual::kScrollFadeLevels.at(row);
  const auto& first = target.At<TexturedQuad>(1 + (row * 3));
  const auto& last = target.At<TexturedQuad>(3 + (row * 3));
  const auto bottom = static_cast<std::int16_t>(top + 1);
  CHECK(first.corners == Corners(0, top, 128, bottom));
  CHECK(last.corners == Corners(256, top, 320, bottom));
  CHECK(last.texels[1] ==
        manual::PageTexel{64, static_cast<std::uint8_t>(top)});
  CHECK(last.texels[2] ==
        manual::PageTexel{0, static_cast<std::uint8_t>(bottom)});
  CHECK(first.color == PageColor{level, level, level});
}

void CheckFadeTile(const RecordingTarget& target, std::size_t row,
                   std::int16_t top) {
  const auto level = manual::kScrollFadeLevels.at(row);
  const auto& tile = target.At<PageTile>(1 + 48 + row);
  CHECK(tile.position == PagePoint{0, top});
  CHECK(tile.color == PageColor{level, level, level});
}

void CheckFadeRows(const RecordingTarget& target, std::int16_t first_row,
                   std::int16_t step) {
  REQUIRE(target.commands.size() == 1 + 48 + 16);
  for (std::size_t index = 1; index < target.commands.size(); ++index) {
    CHECK(target.commands[index].slot == manual::kPageFadeSlot);
  }
  for (std::int16_t row = 0; row < 16; ++row) {
    const auto top = static_cast<std::int16_t>(first_row + (row * step));
    CheckFadeChunks(target, static_cast<std::size_t>(row), top);
    CheckFadeTile(target, static_cast<std::size_t>(row), top);
  }
}

void CheckUpperFadeChunkPages(const RecordingTarget& target) {
  const auto& chunk = target.At<TexturedQuad>(2);
  CHECK(chunk.image == manual::PageImage::kBackdrop);
  CHECK(chunk.color == PageColor{128, 128, 128});
  CHECK(chunk.texels.front() == manual::PageTexel{128, 52});
  CHECK(chunk.texels.back() == manual::PageTexel{256, 53});
  CHECK(target.At<TexturedQuad>(1).texels.front() ==
        target.At<TexturedQuad>(3).texels.front());
}

void CheckUpperFadeTiles(const RecordingTarget& target) {
  const auto& tile = target.At<PageTile>(49);
  CHECK(tile.width == 320);
  CHECK(tile.height == 1);
  CHECK(tile.semi_transparent);
  CHECK(tile.color == PageColor{128, 128, 128});
}

TEST_CASE("Upper scroll fade dims rows 52 to 67 below the up arrow",
          "[manual-page]") {
  RecordingTarget target;
  manual::DrawUpperScrollFade({.animation_state = 0}, target);
  CHECK(target.commands[0].slot == manual::kPageFadeSlot);
  CHECK(target.At<TexturedQuad>(0).corners == Corners(152, 40, 168, 56));
  CheckFadeRows(target, 52, 1);
  CheckUpperFadeChunkPages(target);
  CheckUpperFadeTiles(target);
}

TEST_CASE("Lower scroll fade dims rows 187 up to 172 above the down arrow",
          "[manual-page]") {
  RecordingTarget target;
  manual::DrawLowerScrollFade({.animation_state = 10}, target);
  CHECK(target.At<TexturedQuad>(0).corners == Corners(152, 188, 168, 204));
  CHECK(target.At<TexturedQuad>(0).texels[0] == manual::PageTexel{16, 48});
  CheckFadeRows(target, 187, -1);
  CHECK(target.At<PageTile>(64).position == PagePoint{0, 172});
}

TEST_CASE("Scroll fades show for the no-scroll first middle and last pages",
          "[manual-page]") {
  using manual::ScrollFades;
  CHECK(manual::VisibleScrollFades(0, 0) == ScrollFades{});
  CHECK(manual::VisibleScrollFades(0, 12) ==
        ScrollFades{.upper = false, .lower = true});
  CHECK(manual::VisibleScrollFades(4, 12) ==
        ScrollFades{.upper = true, .lower = true});
  CHECK(manual::VisibleScrollFades(12, 12) ==
        ScrollFades{.upper = true, .lower = false});
}

void CheckControlLines(const RecordingTarget& target) {
  const auto& first = target.At<GradientLine>(0);
  CHECK(target.commands[0].slot == manual::kPagePanelSlot);
  CHECK(first.from == PagePoint{16, 18});
  CHECK(first.to == PagePoint{111, 18});
  CHECK(first.from_color == PageColor{64, 56, 32});
  CHECK(first.to_color == PageColor{16, 16, 8});
  const auto& last = target.At<GradientLine>(10);
  CHECK(last.from == PagePoint{16, 28});
  CHECK(last.to == PagePoint{101, 28});
}

void CheckControlShadow(const RecordingTarget& target) {
  const auto& shadow = target.At<FlatQuad>(11);
  CHECK(target.commands[11].slot == manual::kPagePanelSlot);
  CHECK(shadow.corners ==
        manual::PageCorners{{{18, 20}, {113, 20}, {18, 31}, {102, 31}}});
  CHECK(shadow.color == PageColor{});
}

TEST_CASE("Control hint boxes shade one shorter line per row over a shadow",
          "[manual-page]") {
  RecordingTarget target;
  CHECK(manual::DrawControlsBackground(
            {.x = 16, .y = 18, .width = 96, .height = 12}, target) ==
        PageDrawResult::kDrawn);
  REQUIRE(target.commands.size() == 12);
  CheckControlLines(target);
  CheckControlShadow(target);
}

TEST_CASE("Control hint boxes bound their rows", "[manual-page]") {
  RecordingTarget flat;
  CHECK(manual::DrawControlsBackground(
            {.x = 0, .y = 5, .width = 4, .height = 1}, flat) ==
        PageDrawResult::kDrawn);
  REQUIRE(flat.commands.size() == 1);
  CHECK(flat.At<FlatQuad>(0).corners[manual::kBottomRight] == PagePoint{5, 7});

  // y + h - 1 wraps below y: the original drew no rows.
  RecordingTarget wrapped;
  constexpr std::int32_t kMax = std::numeric_limits<std::int32_t>::max();
  CHECK(manual::DrawControlsBackground(
            {.x = 0, .y = kMax - 1, .width = 4, .height = 4}, wrapped) ==
        PageDrawResult::kDrawn);
  CHECK(wrapped.commands.size() == 1);

  RecordingTarget tall;
  CHECK(manual::DrawControlsBackground(
            {.x = 0,
             .y = 0,
             .width = 4,
             .height = static_cast<std::int32_t>(manual::kMaxControlRows) + 1},
            tall) == PageDrawResult::kDrawn);
  CHECK(tall.commands.size() ==
        static_cast<std::size_t>(manual::kMaxControlRows) + 1);
  RecordingTarget refused;
  CHECK(manual::DrawControlsBackground(
            {.x = 0,
             .y = 0,
             .width = 4,
             .height = static_cast<std::int32_t>(manual::kMaxControlRows) + 2},
            refused) == PageDrawResult::kRefused);
  CHECK(refused.commands.empty());
}

TEST_CASE("Page content clips its lines and illustrations to the panel",
          "[manual-page]") {
  RecordingContent target;
  manual::DrawPageContent(2, target);
  REQUIRE(target.events.size() == 3);
  CHECK(target.events[0].kind == ContentEvent::Kind::kLines);
  CHECK(target.events[1].kind == ContentEvent::Kind::kIllustration);
  CHECK(target.events[1].index == 0);
  CHECK(target.events[2].index == 1);
  for (const auto& event : target.events) {
    CHECK(event.area == ScreenRect{13, 55, 300, 130});
  }
}

TEST_CASE("Page content keeps a local diagram clip with no illustrations",
          "[manual-page]") {
  RecordingContent empty;
  manual::DrawPageContent(0, empty);
  REQUIRE(empty.events.size() == 1);
  CHECK(empty.events[0].area == ScreenRect{13, 55, 300, 130});
}

// --- Live bindings ----------------------------------------------------------

// The globals the Live page entries read or write, restored on exit.
class PageGlobalsSnapshot {
 public:
  PageGlobalsSnapshot()
      : scratch_(VS::Render::FrameScratchpad()),
        back_env_(VS::Render::legacyDrawEnvironments[1]),
        primitives_(VS::Render::legacyPrimitiveBuffers[0]),
        ordering_(VS::Render::legacyOrderingTables[0]),
        frame_index_(VS::Render::frameBuf),
        arrow_state_(manual::pageArrowAnimState),
        held_(VS::Input::LiveControllerState().buttons.previous) {}
  PageGlobalsSnapshot(const PageGlobalsSnapshot&) = delete;
  PageGlobalsSnapshot& operator=(const PageGlobalsSnapshot&) = delete;
  PageGlobalsSnapshot(PageGlobalsSnapshot&&) = delete;
  PageGlobalsSnapshot& operator=(PageGlobalsSnapshot&&) = delete;
  ~PageGlobalsSnapshot() {
    VS::Input::LiveControllerState().buttons.previous = held_;
    manual::pageArrowAnimState = arrow_state_;
    VS::Render::frameBuf = frame_index_;
    VS::Render::legacyOrderingTables[0] = ordering_;
    VS::Render::legacyPrimitiveBuffers[0] = primitives_;
    VS::Render::legacyDrawEnvironments[1] = back_env_;
    VS::Render::FrameScratchpad() = scratch_;
  }

 private:
  VS::Render::FrameScratch scratch_;
  DRAWENV back_env_;
  void* primitives_;
  void* ordering_;
  int frame_index_;
  int arrow_state_;
  std::uint32_t held_;
};

constexpr std::size_t kPacketWords = 0x8000;
constexpr std::size_t kTableWords = 0x822;
constexpr std::size_t kFrameSlotBase = 18;

// A primitive buffer and ordering table bound as frame 0.
struct PageFrame {
  PageGlobalsSnapshot globals;
  menu_session_tests::SavedWorkspace workspace;
  hud_rendering_fixture::InterfaceScene scene;
  std::vector<std::uint32_t> storage =
      std::vector<std::uint32_t>(kPacketWords, 0xDEADBEEF);
  std::vector<std::uint32_t> ordering = std::vector<std::uint32_t>(kTableWords);

  PageFrame() {
    VS::Menu::Framework::SessionWorkspace().backdrop =
        menu_session_tests::TestBackdrop();
    scene.Open(ordering);
    ClearOTagR(ordering.data(), static_cast<int>(ordering.size()));
    VS::Render::legacyOrderingTables[0] = ordering.data();
    VS::Render::legacyPrimitiveBuffers[0] = storage.data();
    VS::Render::FrameScratchpad().ordering_table =
        ordering.data() + kFrameSlotBase;
    VS::Render::FrameScratchpad().primitive_cursor = storage.data();
    VS::Render::frameBuf = 0;
    VS::Input::LiveControllerState().buttons.previous = 0;
    manual::pageArrowAnimState = 0;
  }

  [[nodiscard]] std::uint32_t* Word(std::size_t index) {
    return storage.data() + index;
  }
  [[nodiscard]] std::size_t Used() const {
    return static_cast<std::size_t>(
        static_cast<const std::uint32_t*>(
            VS::Render::FrameScratchpad().primitive_cursor) -
        storage.data());
  }
};

TEST_CASE("Live page background submits an opaque dithered panel",
          "[manual-page-live]") {
  PageFrame frame;
  manual::LiveDrawPageBackground(8, 52, 310, 136, 0);
  CHECK(frame.Used() == 0);
  const auto panel = render_tests::ListedItemAt(0);
  CHECK(panel.slot == 25);
  CHECK(panel.polygon.material.dither == true);
  CHECK_FALSE(panel.polygon.material.semi_transparent);
  CHECK(panel.polygon.corners[0] == r::DrawCorner{8, 52, 0, 32, 80});
  CHECK(panel.polygon.corners[3] == r::DrawCorner{317, 187, 0, 5, 51});

  const std::uint64_t refusals = manual::LivePageRefusalCount();
  manual::LiveDrawPageBackground(8, 52, 310, 136, 4);
  CHECK(manual::LivePageRefusalCount() == refusals + 1);
  CHECK(r::FieldDrawCount() == 1);
}

constexpr std::size_t kFadeDraws = 1 + 48 + 16;

void CheckLiveUpperFade(PageFrame& frame) {
  const auto items = render_tests::ListedItems();
  REQUIRE(items.size() == kFadeDraws);
  CHECK(items.front().slot == 11);
  const auto& arrow = items.front().polygon;
  CHECK(arrow.material.raw_texture);
  CHECK(arrow.corners.front() == r::DrawCorner{.x = 152, .y = 38, .v = 48});
  CHECK(arrow.material.native_texture ==
        frame.scene.field.Art().Material(r::InterfaceSheet::kHud,
                                         r::InterfacePalette::kStatus));
  CHECK(
      items[1].polygon.material.native_texture ==
      r::NativeTextureMaterial{VS::Menu::Framework::SessionWorkspace().backdrop,
                               0, r::BlendMode::kAdd});
  CHECK(items[2].polygon.corners.back() ==
        r::DrawCorner{256, 53, 128, 128, 128, 256, 53});
  CHECK(items[3].polygon.corners.front().u == 0);
  CHECK(items[49].polygon.material.solid_blend == r::BlendMode::kSubtract);
}

void CheckLiveLowerFade(PageFrame& frame) {
  CHECK(frame.Used() == 0);
  CHECK(r::FieldDrawCount() == 2 * kFadeDraws);
  const auto arrow = render_tests::ListedItemAt(kFadeDraws).polygon;
  CHECK(arrow.corners.front() ==
        r::DrawCorner{.x = 152, .y = 186, .u = 16, .v = 48});
  CHECK(arrow.material.native_texture ==
        frame.scene.field.Art().Material(
            r::InterfaceSheet::kHud, r::InterfacePalette::kStatusAlternate));
  CHECK(render_tests::ListedItemAt(kFadeDraws + 1).polygon.corners.front().y ==
        187);
}

TEST_CASE(
    "Live scroll fades layer arrows over additive strips and subtractive tiles",
    "[manual-page-live]") {
  PageFrame frame;
  VS::Input::LiveControllerState().buttons.previous = VS::Input::Square;
  manual::pageArrowAnimState = 4;
  manual::LiveDrawUpperScrollFade();
  CheckLiveUpperFade(frame);

  VS::Input::LiveControllerState().buttons.previous = 0;
  manual::LiveDrawLowerScrollFade();
  CheckLiveLowerFade(frame);
}

void CheckIncompleteFade() {
  const auto fill = r::SolidRectangle({0, 0, 1, 1}, 0);
  while (r::RemainingFieldDraws() >= kFadeDraws) {
    if (!r::SubmitSceneOverlay(0, std::span(&fill, 1))) {
      FAIL("cannot fill scene");
    }
  }
  const auto before = manual::LivePageRefusalCount();
  manual::LiveDrawUpperScrollFade();
  CHECK(manual::LivePageRefusalCount() == before + 1);
  CHECK(r::RemainingFieldDraws() == kFadeDraws - 1);
  CHECK(render_tests::ListedItemAt(0).slot == 11);
}

TEST_CASE("Live page arrows refuse unknown types and full buffers",
          "[manual-page-live]") {
  PageFrame frame;
  const std::uint64_t refusals = manual::LivePageRefusalCount();
  manual::LiveDrawPageArrow(manual::PageArrow::kDown);
  CHECK(frame.Used() == 0);
  CHECK(render_tests::ListedItemAt(0).slot == 11);
  // A generated caller passing a value outside the enum is refused.
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  manual::LiveDrawPageArrow(static_cast<manual::PageArrow>(2));
  CHECK(manual::LivePageRefusalCount() == refusals + 1);
  CheckIncompleteFade();

  VS::Render::FrameScratchpad().primitive_cursor = frame.Word(0);
  VS::Render::FrameScratchpad().ordering_table = frame.ordering.data() + 3;
  manual::LiveDrawPageArrow(manual::PageArrow::kUp);
  CHECK(manual::LivePageRefusalCount() == refusals + 3);
  CHECK(frame.Used() == 0);
}

TEST_CASE("Live control hints submit eleven lines and a slanted panel shadow",
          "[manual-page-live]") {
  PageFrame frame;
  manual::LiveDrawControlsBackground(16, 18, 96, 12);
  CHECK(frame.Used() == 0);
  const auto items = render_tests::ListedItems();
  REQUIRE(items.size() == 12);
  CHECK(items.front().slot == 25);
  CHECK(r::IsFieldLine(items.front().polygon));
  CHECK(items.front().polygon.material.dither == false);
  CHECK(items.front().polygon.corners.front() ==
        r::DrawCorner{16, 18, 64, 56, 32});
  CHECK(items.back().polygon.corners.back() == r::DrawCorner{102, 31});

  const std::uint64_t refusals = manual::LivePageRefusalCount();
  manual::LiveDrawControlsBackground(0, 0, 4, 1000);
  CHECK(manual::LivePageRefusalCount() == refusals + 1);
  CHECK(r::FieldDrawCount() == 12);
}

TEST_CASE(
    "Live page content clips only the diagram and rejects mismatched blinks",
    "[manual-page-live]") {
  PageFrame frame;
  VS::Content::HelpPage page;
  setRECT(&VS::Render::legacyDrawEnvironments[1].clip, 320, 0, 320, 240);

  page.diagram_lines.push_back(
      {.from = {-4, 0}, .to = {310, 50}, .blink = std::nullopt});
  std::array<manual::BlinkState, 1> blinks{};
  manual::LiveDrawPageContent(page, {}, blinks, 0, {});
  manual::LiveDrawPageBackground(0, 0, 320, 240, 0);
  REQUIRE(r::FieldDrawCount() == 2);
  CHECK(render_tests::ListedItemAt(0).polygon.clip ==
        ScreenRect{13, 55, 300, 130});
  CHECK_FALSE(render_tests::ListedItemAt(1).polygon.clip);
  const std::uint64_t refusals = manual::LivePageRefusalCount();
  manual::LiveDrawPageContent(page, {}, {}, 0, {});
  page.diagram_lines.clear();
  page.illustrations.resize(1);
  manual::LiveDrawPageContent(page, {}, blinks, 0, {});
  CHECK(manual::LivePageRefusalCount() == refusals + 2);
  CHECK(r::FieldDrawCount() == 2);
  CHECK(frame.Used() == 0);
}
}  // namespace
