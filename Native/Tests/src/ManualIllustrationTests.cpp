#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/HelpArt.hpp"
#include "Content/HelpPage.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Manual.hpp"
#include "Menu/ManualIllustration.hpp"
#include "Menu/ManualIllustrationLive.hpp"
#include "Render/Display.hpp"
#include "Render/Frame.hpp"
#include "Render/Render.hpp"
#include "Render/UiPrimitives.hpp"

using VS::Legacy::ClearOTagR;
using VS::Legacy::LoadImage;
using VS::Legacy::nextPrim;
using VS::Legacy::RECT;
using VS::Legacy::setRECT;
using VS::Legacy::StoreImage;

// Contracts of the manual's illustrations (MENUE.PRG 494.c:481-511, 619-713,
// 883-960): the help art uploads, the atlas sprites and diagram lines of a
// help page and their blinks.
namespace {
namespace manual = VS::Menu::manual;
using manual::BlinkState;
using manual::DrawResult;
using VS::Content::HelpBlink;
using VS::Content::HelpPageLine;
using VS::Content::HelpPageSprite;
using VS::Render::ScreenRect;

// Keeps a copy of each upload's words.
class FakeUploader final : public manual::ImageUploader {
 public:
  std::vector<ScreenRect> areas;
  std::vector<std::vector<std::uint32_t>> words;

  void Upload(const ScreenRect& area,
              std::span<const std::uint32_t> pixels) override {
    areas.push_back(area);
    words.emplace_back(pixels.begin(), pixels.end());
  }
};

class FakeIllustration final : public manual::IllustrationTarget {
 public:
  std::vector<manual::IllustrationTile> tiles;

  void DrawTile(const manual::IllustrationTile& tile) override {
    tiles.push_back(tile);
  }
};

class FakeLines final : public manual::DiagramLineTarget {
 public:
  std::vector<manual::DiagramLine> lines;

  void DrawLine(const manual::DiagramLine& line) override {
    lines.push_back(line);
  }
};

// A blink that hides its first frame for one tick, then shows the second.
HelpBlink HideFirstFrame() { return {.frames = ".#", .frame_ticks = 1}; }

HelpPageLine Line(std::int32_t x0, std::int32_t y0, std::int32_t x1,
                  std::int32_t y1) {
  return {.from = {.x = x0, .y = y0},
          .to = {.x = x1, .y = y1},
          .red = 1,
          .green = 2,
          .blue = 3,
          .blink = std::nullopt};
}

// Art whose halfwords count up from each slot's base.
VS::Content::HelpArt Art(std::span<const std::uint32_t> tile_slots,
                         std::span<const std::uint32_t> clut_slots) {
  VS::Content::HelpArt art;
  for (const std::uint32_t slot : tile_slots) {
    VS::Content::HelpArtTile tile{.slot = slot};
    for (std::size_t i = 0; i < tile.words.size(); ++i) {
      tile.words.at(i) = static_cast<std::uint16_t>((slot << 8U) + i);
    }
    art.tiles.push_back(tile);
  }
  for (const std::uint32_t slot : clut_slots) {
    VS::Content::HelpArtClut clut{.slot = slot};
    for (std::size_t i = 0; i < clut.colors.size(); ++i) {
      clut.colors.at(i) =
          static_cast<std::uint16_t>(0x8000U | (slot << 4U) | i);
    }
    art.cluts.push_back(clut);
  }
  return art;
}

// --- Help art uploads -------------------------------------------------------

TEST_CASE("Help art tiles fill the atlas 48 per row from their slots",
          "[manual-illustration]") {
  const std::array<std::uint32_t, 3> tiles{0, 47, 767};
  FakeUploader uploader;
  CHECK(manual::UploadHelpArt(Art(tiles, {}), uploader));
  CHECK(uploader.areas == std::vector<ScreenRect>{
                              {.x = 832, .y = 256, .width = 4, .height = 16},
                              {.x = 1020, .y = 256, .width = 4, .height = 16},
                              {.x = 1020, .y = 496, .width = 4, .height = 16}});
  REQUIRE(uploader.words.size() == 3);
  REQUIRE(uploader.words[1].size() == manual::kTileWords);
  // Two halfwords per word, the first in the low half.
  CHECK(uploader.words[1][0] == 0x2F012F00U);
  CHECK(uploader.words[1][31] == 0x2F3F2F3EU);
}

TEST_CASE("Help art CLUTs fill the grid 16 per row from their slots",
          "[manual-illustration]") {
  const std::array<std::uint32_t, 3> cluts{0, 17, 255};
  FakeUploader uploader;
  CHECK(manual::UploadHelpArt(Art({}, cluts), uploader));
  CHECK(uploader.areas == std::vector<ScreenRect>{
                              {.x = 768, .y = 496, .width = 16, .height = 1},
                              {.x = 784, .y = 497, .width = 16, .height = 1},
                              {.x = 1008, .y = 511, .width = 16, .height = 1}});
  REQUIRE(uploader.words.size() == 3);
  REQUIRE(uploader.words[1].size() == manual::kClutWords);
  CHECK(uploader.words[1][0] == 0x81118110U);
  CHECK(uploader.words[1][7] == 0x811F811EU);
}

TEST_CASE("Help art past the VRAM grids uploads nothing",
          "[manual-illustration]") {
  const std::array<std::uint32_t, 2> tiles{0, 768};
  const std::array<std::uint32_t, 2> good_tiles{0, 1};
  const std::array<std::uint32_t, 2> cluts{0, 256};
  FakeUploader uploader;
  CHECK_FALSE(manual::UploadHelpArt(Art(tiles, {}), uploader));
  CHECK_FALSE(manual::UploadHelpArt(Art(good_tiles, cluts), uploader));
  CHECK(uploader.areas.empty());
  CHECK(manual::UploadHelpArt({}, uploader));
  CHECK(uploader.areas.empty());
}

// --- F03006 _getAnimationState ----------------------------------------------

TEST_CASE("Visibility animation hides the frames marked hidden",
          "[manual-illustration]") {
  const HelpBlink blink{.frames = "#.#.", .frame_ticks = 1};
  BlinkState state;
  CHECK_FALSE(manual::AdvanceVisibilityAnimation(blink, state));
  CHECK(manual::AdvanceVisibilityAnimation(blink, state));
  CHECK_FALSE(manual::AdvanceVisibilityAnimation(blink, state));
  CHECK_FALSE(state.hidden);
  CHECK(state.frame == 3);
  CHECK(manual::AdvanceVisibilityAnimation(blink, state));
  CHECK(state.hidden);
}

TEST_CASE(
    "Visibility animation advances frames once the timer reaches the "
    "duration",
    "[manual-illustration]") {
  const HelpBlink blink{.frames = "##", .frame_ticks = 3};
  BlinkState state;
  CHECK_FALSE(manual::AdvanceVisibilityAnimation(blink, state));
  CHECK(state.timer == 1);
  CHECK_FALSE(manual::AdvanceVisibilityAnimation(blink, state));
  CHECK(state.frame == 0);
  CHECK_FALSE(manual::AdvanceVisibilityAnimation(blink, state));
  CHECK(state.timer == 0);
  CHECK(state.frame == 1);
}

TEST_CASE(
    "Visibility animation restarts after its last frame only when it "
    "repeats",
    "[manual-illustration]") {
  const HelpBlink once{.frames = "...............#", .frame_ticks = 1};
  HelpBlink looping = once;
  looping.repeat = true;
  BlinkState once_state{.frame = 15};
  BlinkState looping_state{.frame = 15};
  CHECK_FALSE(manual::AdvanceVisibilityAnimation(once, once_state));
  CHECK(once_state.frame == 16);
  CHECK_FALSE(manual::AdvanceVisibilityAnimation(looping, looping_state));
  CHECK(looping_state.frame == 0);
  CHECK(manual::AdvanceVisibilityAnimation(looping, looping_state));
  CHECK(looping_state.frame == 1);
}

TEST_CASE("Visibility animation past the last frame keeps its stored state",
          "[manual-illustration]") {
  const HelpBlink blink{.frames = "#", .frame_ticks = 1};
  BlinkState ended{.frame = 1, .timer = 4, .hidden = true};
  CHECK(manual::AdvanceVisibilityAnimation(blink, ended));
  CHECK(ended == BlinkState{.frame = 1, .timer = 4, .hidden = true});
  ended.hidden = false;
  CHECK_FALSE(manual::AdvanceVisibilityAnimation(blink, ended));
}

TEST_CASE(
    "Visibility animation steps through blinks longer than sixteen "
    "frames",
    "[manual-illustration]") {
  // HF0 masks held sixteen frames; a page blink may hold more.
  std::string frames(20, '#');
  frames[18] = '.';
  const HelpBlink blink{.frames = frames, .frame_ticks = 2, .repeat = true};
  BlinkState state;
  std::vector<bool> hidden;
  for (int tick = 0; tick < 42; ++tick) {
    hidden.push_back(manual::AdvanceVisibilityAnimation(blink, state));
  }
  CHECK(std::ranges::count(hidden, true) == 2);
  CHECK(hidden[36]);
  CHECK(hidden[37]);
  CHECK(state == BlinkState{.frame = 1, .timer = 0, .hidden = false});
}

// --- F03000 _drawSprite -----------------------------------------------------

TEST_CASE("Illustration tiles map atlas indices to texture pages and texels",
          "[manual-illustration]") {
  const HelpPageSprite sprite{.at = {.x = 10},
                              .width = 20,
                              .height = 16,
                              .four_bit = true,
                              .clut = 17,
                              .tiles = {50, 37},
                              .blink = std::nullopt};
  BlinkState blink;
  FakeIllustration target;
  CHECK(manual::DrawIllustration(sprite, blink, 0, target) ==
        DrawResult::kDrawn);
  REQUIRE(target.tiles.size() == 2);
  CHECK(target.tiles[0] == manual::IllustrationTile{.x = 23,
                                                    .y = 55,
                                                    .u = 0x20,
                                                    .v = 16,
                                                    .clut = 0x7C71,
                                                    .width = 16,
                                                    .height = 16,
                                                    .texture_page = 0x1D});
  CHECK(target.tiles[1] == manual::IllustrationTile{.x = 39,
                                                    .y = 55,
                                                    .u = 0x50,
                                                    .v = 0,
                                                    .clut = 0x7C71,
                                                    .width = 4,
                                                    .height = 16,
                                                    .texture_page = 0x1F});
}

TEST_CASE("Eight-bit illustrations use 8-texel tiles and the depth bit",
          "[manual-illustration]") {
  const HelpPageSprite sprite{.at = {},
                              .width = 10,
                              .height = 20,
                              .tiles = {37, 20, 99, 0},
                              .blink = std::nullopt};
  BlinkState blink;
  FakeIllustration target;
  CHECK(manual::DrawIllustration(sprite, blink, 0, target) ==
        DrawResult::kDrawn);
  REQUIRE(target.tiles.size() == 4);
  CHECK(target.tiles[0].texture_page == 0x9F);
  CHECK(target.tiles[0].u == 40);
  CHECK(target.tiles[1].width == 2);
  CHECK(target.tiles[1].texture_page == 0x9E);
  CHECK(target.tiles[2].height == 4);
  CHECK(target.tiles[2].y == 71);
}

TEST_CASE("Eight-bit illustration tile 0 starts the first eight-bit page",
          "[manual-illustration]") {
  const HelpPageSprite sprite{
      .at = {}, .width = 8, .height = 16, .tiles = {0}, .blink = std::nullopt};
  BlinkState blink;
  FakeIllustration target;
  CHECK(manual::DrawIllustration(sprite, blink, 0, target) ==
        DrawResult::kDrawn);
  REQUIRE(target.tiles.size() == 1);
  CHECK(target.tiles[0].u == 0);
  CHECK(target.tiles[0].texture_page == 0x9D);
}

TEST_CASE("Illustration palettes pack their grid cell into the CLUT word",
          "[manual-illustration]") {
  CHECK(manual::IllustrationClut(0) == 0x7C30);
  CHECK(manual::IllustrationClut(17) == 0x7C71);
  CHECK(manual::IllustrationClut(255) == 0x7FFF);
}

TEST_CASE(
    "Illustration rows outside the content panel are skipped but "
    "consume their tiles",
    "[manual-illustration]") {
  HelpPageSprite sprite{.at = {},
                        .width = 8,
                        .height = 32,
                        .four_bit = true,
                        .tiles = {1, 2},
                        .blink = std::nullopt};
  BlinkState blink;
  FakeIllustration target;
  CHECK(manual::DrawIllustration(sprite, blink, 2, target) ==
        DrawResult::kDrawn);
  REQUIRE(target.tiles.size() == 1);
  CHECK(target.tiles[0].y == 45);
  CHECK(target.tiles[0].u == 0x20);
  sprite.at.y = 129;
  CHECK(manual::DrawIllustration(sprite, blink, 0, target) ==
        DrawResult::kDrawn);
  CHECK(target.tiles.size() == 2);
  CHECK(target.tiles[1].y == 184);
}

TEST_CASE("Hidden illustrations draw nothing and advance their animation",
          "[manual-illustration]") {
  const HelpPageSprite sprite{.at = {},
                              .width = 8,
                              .height = 8,
                              .four_bit = true,
                              .tiles = {1},
                              .blink = HideFirstFrame()};
  BlinkState blink;
  FakeIllustration target;
  CHECK(manual::DrawIllustration(sprite, blink, 0, target) ==
        DrawResult::kHidden);
  CHECK(target.tiles.empty());
  CHECK(blink == BlinkState{.frame = 1, .timer = 0, .hidden = true});
  CHECK(manual::DrawIllustration(sprite, blink, 0, target) ==
        DrawResult::kDrawn);
  CHECK(target.tiles.size() == 1);
}

TEST_CASE("Illustrations without a blink never advance their state",
          "[manual-illustration]") {
  const HelpPageSprite sprite{.at = {},
                              .width = 8,
                              .height = 8,
                              .four_bit = true,
                              .tiles = {1},
                              .blink = std::nullopt};
  BlinkState blink{.frame = 3, .timer = 2, .hidden = true};
  FakeIllustration target;
  CHECK(manual::DrawIllustration(sprite, blink, 0, target) ==
        DrawResult::kDrawn);
  CHECK(blink == BlinkState{.frame = 3, .timer = 2, .hidden = true});
  CHECK(target.tiles.size() == 1);
}

TEST_CASE(
    "Illustrations whose tiles miss cells or lie past the grids are refused "
    "untouched",
    "[manual-illustration]") {
  HelpPageSprite sprite{.at = {},
                        .width = 20,
                        .height = 16,
                        .four_bit = true,
                        .tiles = {1},
                        .blink = HideFirstFrame()};
  BlinkState blink;
  FakeIllustration target;
  CHECK(manual::DrawIllustration(sprite, blink, 0, target) ==
        DrawResult::kRefused);
  sprite.tiles = {1, manual::kMaxSpriteTiles};
  CHECK(manual::DrawIllustration(sprite, blink, 0, target) ==
        DrawResult::kRefused);
  sprite.tiles = {1, 2};
  sprite.clut = manual::kMaxCluts;
  CHECK(manual::DrawIllustration(sprite, blink, 0, target) ==
        DrawResult::kRefused);
  sprite.clut = 0;
  sprite.width = VS::Content::kHelpPageMaximumWidth + 1;
  sprite.tiles.assign(VS::Content::HelpPageTileCount(sprite.width, 16, true),
                      1);
  CHECK(manual::DrawIllustration(sprite, blink, 0, target) ==
        DrawResult::kRefused);
  CHECK(blink == BlinkState{});
  sprite.width = 0;
  sprite.tiles.clear();
  CHECK(manual::DrawIllustration(sprite, blink, 0, target) ==
        DrawResult::kHidden);
  CHECK(target.tiles.empty());
}

// --- F03005 _drawContentLines -----------------------------------------------

TEST_CASE("Diagram lines are offset into the content panel and scrolled",
          "[manual-illustration]") {
  const std::array<HelpPageLine, 1> lines{Line(0, 0, 100, 50)};
  std::array<BlinkState, 1> blinks{};
  FakeLines target;
  CHECK(manual::DrawDiagramLines(lines, blinks, 0, target) ==
        DrawResult::kDrawn);
  CHECK(manual::DrawDiagramLines(lines, blinks, 1, target) ==
        DrawResult::kDrawn);
  REQUIRE(target.lines.size() == 2);
  CHECK(target.lines[0] == manual::DiagramLine{.x0 = 13,
                                               .y0 = 55,
                                               .x1 = 113,
                                               .y1 = 105,
                                               .red = 1,
                                               .green = 2,
                                               .blue = 3});
  CHECK(target.lines[1].y0 == 42);
  CHECK(target.lines[1].y1 == 92);
}

TEST_CASE("Diagram lines above or below the content panel are skipped",
          "[manual-illustration]") {
  const std::array<HelpPageLine, 4> lines{
      Line(0, -20, 0, -1), Line(0, 131, 0, 200), Line(0, 130, 0, 300),
      Line(0, -1, 0, 131)};
  std::array<BlinkState, 4> blinks{};
  FakeLines target;
  CHECK(manual::DrawDiagramLines(lines, blinks, 0, target) ==
        DrawResult::kDrawn);
  REQUIRE(target.lines.size() == 2);
  CHECK(target.lines[0].y0 == 185);
  CHECK(target.lines[1].y0 == 54);
  CHECK(target.lines[1].y1 == 186);
}

TEST_CASE("Hidden diagram lines advance their animation but draw nothing",
          "[manual-illustration]") {
  std::array<HelpPageLine, 2> lines{Line(0, 0, 0, 0), Line(0, 0, 0, 5)};
  lines[0].blink = HideFirstFrame();
  std::array<BlinkState, 2> blinks{};
  FakeLines target;
  CHECK(manual::DrawDiagramLines(lines, blinks, 0, target) ==
        DrawResult::kDrawn);
  REQUIRE(target.lines.size() == 1);
  CHECK(target.lines[0].y1 == 60);
  CHECK(blinks[0] == BlinkState{.frame = 1, .timer = 0, .hidden = true});
  CHECK(blinks[1] == BlinkState{});
}

TEST_CASE("Diagram lines refuse blink states that differ from their lines",
          "[manual-illustration]") {
  std::array<HelpPageLine, 2> lines{Line(0, 0, 0, 5), Line(0, 0, 0, 5)};
  lines[0].blink = HideFirstFrame();
  std::array<BlinkState, 1> blinks{};
  FakeLines target;
  CHECK(manual::DrawDiagramLines(lines, blinks, 0, target) ==
        DrawResult::kRefused);
  CHECK(blinks[0] == BlinkState{});
  CHECK(manual::DrawDiagramLines({}, {}, 0, target) == DrawResult::kDrawn);
  CHECK(target.lines.empty());
}

// --- Live bindings ----------------------------------------------------------

struct LiveFrameFixture {
  VS::Render::FrameScratch saved_frame = VS::Render::FrameScratchpad();
  void* saved_buffer = VS::Render::legacyPrimitiveBuffers[0];
  void* saved_table = VS::Render::legacyOrderingTables[0];
  int saved_framebuffer = VS::Render::frameBuf;
  std::vector<std::uint32_t> storage =
      std::vector<std::uint32_t>(0x20000 / 4, 0xDEADBEEF);
  std::vector<std::uint32_t> ordering = std::vector<std::uint32_t>(0x2088 / 4);

  LiveFrameFixture() {
    VS::Render::frameBuf = 0;
    VS::Render::legacyPrimitiveBuffers[0] = storage.data();
    VS::Render::legacyOrderingTables[0] = ordering.data();
    VS::Render::FrameScratchpad().primitive_cursor = storage.data();
    VS::Render::FrameScratchpad().ordering_table = ordering.data() + 18;
    ClearOTagR(ordering.data(), static_cast<int>(ordering.size()));
  }
  LiveFrameFixture(const LiveFrameFixture&) = delete;
  LiveFrameFixture& operator=(const LiveFrameFixture&) = delete;
  LiveFrameFixture(LiveFrameFixture&&) = delete;
  LiveFrameFixture& operator=(LiveFrameFixture&&) = delete;
  ~LiveFrameFixture() {
    VS::Render::FrameScratchpad() = saved_frame;
    VS::Render::legacyPrimitiveBuffers[0] = saved_buffer;
    VS::Render::legacyOrderingTables[0] = saved_table;
    VS::Render::frameBuf = saved_framebuffer;
  }
};

TEST_CASE("Live illustrations queue a sprite and texture page per tile",
          "[manual-illustration-live]") {
  LiveFrameFixture frame;
  const HelpPageSprite sprite{.at = {.x = 10, .y = 20},
                              .width = 8,
                              .height = 8,
                              .four_bit = true,
                              .tiles = {37},
                              .blink = std::nullopt};
  BlinkState blink;

  manual::LiveDrawIllustration(sprite, blink, 1);
  CHECK(VS::Render::FrameScratchpad().primitive_cursor ==
        frame.storage.data() + 7);
  CHECK(nextPrim(&frame.ordering[18]) == frame.storage.data() + 5);
  CHECK(nextPrim(frame.storage.data() + 5) == frame.storage.data());
  CHECK(frame.storage[6] == 0xE100021FU);
  CHECK(frame.storage[1] == 0x65000000U);
  CHECK(frame.storage[2] == ((62U << 16U) | 23U));
  CHECK(frame.storage[3] == ((0x7C30U << 16U) | 0x50U));
  CHECK(frame.storage[4] == ((8U << 16U) | 8U));
}

TEST_CASE("Live illustrations whose tiles miss cells are refused",
          "[manual-illustration-live]") {
  LiveFrameFixture frame;
  const HelpPageSprite sprite{.at = {},
                              .width = 200,
                              .height = 8,
                              .four_bit = true,
                              .tiles = {37},
                              .blink = std::nullopt};
  BlinkState blink;
  const std::uint64_t refusals = manual::LiveIllustrationRefusalCount();
  manual::LiveDrawIllustration(sprite, blink, 0);
  CHECK(manual::LiveIllustrationRefusalCount() == refusals + 1);
  CHECK(VS::Render::FrameScratchpad().primitive_cursor == frame.storage.data());
  CHECK(frame.storage[0] == 0xDEADBEEF);
}

TEST_CASE("Live diagram lines queue flat lines from the help page",
          "[manual-illustration-live]") {
  LiveFrameFixture frame;
  const std::array<HelpPageLine, 2> lines{Line(0, 0, 100, 50),
                                          Line(0, -20, 0, -1)};
  std::array<BlinkState, 2> blinks{};

  manual::LiveDrawDiagramLines(lines, blinks, 0);
  CHECK(VS::Render::FrameScratchpad().primitive_cursor ==
        frame.storage.data() + 4);
  CHECK(nextPrim(&frame.ordering[18]) == frame.storage.data());
  CHECK(frame.storage[1] == 0x40030201U);
  CHECK(frame.storage[2] == ((55U << 16U) | 13U));
  CHECK(frame.storage[3] == ((105U << 16U) | 113U));
}

TEST_CASE("Live diagram lines with other blink counts are refused",
          "[manual-illustration-live]") {
  LiveFrameFixture frame;
  const std::array<HelpPageLine, 1> lines{Line(0, 0, 0, 5)};
  std::array<BlinkState, 2> blinks{};
  const std::uint64_t refusals = manual::LiveIllustrationRefusalCount();
  manual::LiveDrawDiagramLines(lines, blinks, 0);
  manual::LiveDrawDiagramLines(lines, {}, 0);
  CHECK(manual::LiveIllustrationRefusalCount() == refusals + 2);
  CHECK(VS::Render::FrameScratchpad().primitive_cursor == frame.storage.data());
}

TEST_CASE("Live help art uploads copy its tiles and CLUTs into VRAM",
          "[manual-illustration-live]") {
  LiveFrameFixture frame;
  RECT tile{};
  setRECT(&tile, 836, 272, 4, 16);
  RECT clut{};
  setRECT(&clut, 784, 497, 16, 1);
  std::array<std::uint32_t, manual::kTileWords> saved_tile{};
  std::array<std::uint32_t, manual::kClutWords> saved_clut{};
  StoreImage(&tile, saved_tile.data());
  StoreImage(&clut, saved_clut.data());
  const std::array<std::uint32_t, 1> tiles{49};
  const std::array<std::uint32_t, 1> cluts{17};
  const std::uint64_t refusals = manual::LiveIllustrationRefusalCount();

  CHECK(manual::LiveUploadHelpArt(Art(tiles, cluts)));
  std::array<std::uint32_t, manual::kTileWords> uploaded_tile{};
  std::array<std::uint32_t, manual::kClutWords> uploaded_clut{};
  StoreImage(&tile, uploaded_tile.data());
  StoreImage(&clut, uploaded_clut.data());
  LoadImage(&tile, saved_tile.data());
  LoadImage(&clut, saved_clut.data());
  CHECK(uploaded_tile[0] == 0x31013100U);
  CHECK(uploaded_tile[31] == 0x313F313EU);
  CHECK(uploaded_clut[0] == 0x81118110U);
  CHECK(uploaded_clut[7] == 0x811F811EU);
  CHECK(manual::LiveIllustrationRefusalCount() == refusals);
}

TEST_CASE("Live help art past the VRAM grids is refused",
          "[manual-illustration-live]") {
  LiveFrameFixture frame;
  const std::array<std::uint32_t, 1> tiles{768};
  const std::array<std::uint32_t, 1> cluts{256};
  const std::uint64_t refusals = manual::LiveIllustrationRefusalCount();
  CHECK_FALSE(manual::LiveUploadHelpArt(Art(tiles, {})));
  CHECK_FALSE(manual::LiveUploadHelpArt(Art({}, cluts)));
  CHECK(manual::LiveIllustrationRefusalCount() == refusals + 2);
  CHECK(manual::LiveUploadHelpArt({}));
  CHECK(manual::LiveIllustrationRefusalCount() == refusals + 2);
}
}  // namespace
