#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Battle/HudRenderingLiveFixture.hpp"
#include "Content/HelpArt.hpp"
#include "Content/HelpPage.hpp"
#include "Menu/HelpArtStore.hpp"
#include "Menu/Manual.hpp"
#include "Menu/ManualIllustration.hpp"
#include "Menu/ManualIllustrationLive.hpp"
#include "Menu/ManualPageLive.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/TextureInstance.hpp"

// Contracts of the manual's illustrations (MENUE.PRG 494.c:481-511, 619-713,
// 883-960): the retained artwork, atlas sprites and diagram lines of a
// help page and their blinks.
namespace {
namespace manual = VS::Menu::manual;
using manual::BlinkState;
using manual::DrawResult;
using VS::Content::HelpBlink;
using VS::Content::HelpPageLine;
using VS::Content::HelpPageSprite;
namespace r = VS::Render;
namespace content = VS::Content;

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

std::vector<content::HelpAtlasAssets> Topic(bool four_bit) {
  help_art_tests::HelpArtStore store;
  constexpr std::uint32_t kTopic = 1;
  if (four_bit) {
    constexpr std::array<std::uint16_t, 1> kTile{37};
    store.AddTopic(kTopic, help_art_tests::HelpAssetBytes(38, 1),
                   help_art_tests::HelpPageBytes(16, 0, kTile, 16, 16));
  } else {
    const auto [assets, page] = help_art_tests::EightBitTopic(2);
    store.AddTopic(kTopic, assets, page);
  }
  if (auto opened = store.Open(); !opened) {
    FAIL(opened.error());
  }
  const auto* current = content::DataStore::Get();
  if (!current) FAIL("Manual test needs a data store");
  auto atlases = content::LoadHelpAtlases(*current, kTopic);
  if (!atlases) FAIL(atlases.error());
  return *std::move(atlases);
}

TEST_CASE("Help art resolves complete native UVs through the final atlas tile",
          "[manual-illustration]") {
  auto source = Topic(false);
  help_art_tests::GrowAtlas(source.at(0), 768, 1);
  auto art = manual::BindIllustrationArt(std::move(source));
  if (!art) FAIL(art.error());
  const auto& sheet = art->at(content::ImageDepth::kIndexed8);
  CHECK(sheet.tiles.at(0) == content::HelpAtlasUvRect{0, 0, 8, 16});
  CHECK(sheet.tiles.at(47) == content::HelpAtlasUvRect{376, 0, 384, 16});
  CHECK(sheet.tiles.at(767) == content::HelpAtlasUvRect{376, 240, 384, 256});
  CHECK(sheet.texture->Image().indices.back() == 255);
}

TEST_CASE("Help art binds complete palette rows with their authored indices",
          "[manual-illustration]") {
  auto art = manual::BindIllustrationArt(Topic(false));
  if (!art) FAIL(art.error());
  const auto& sheet = art->at(content::ImageDepth::kIndexed8);
  const auto& palette =
      sheet.texture->Image().palettes.at(sheet.palettes.at(0));
  REQUIRE(palette.size() == 256);
  CHECK(palette.front() == 0x8000);
  CHECK(palette.back() == 0x80FF);
  CHECK(sheet.texture->Image().indices.front() == 1);
}

TEST_CASE("Help art refuses invalid tile and palette slots before publication",
          "[manual-illustration]") {
  auto source = Topic(false);
  auto invalid = source;
  invalid.front().atlas.tiles.back().source_index = 768;
  CHECK_FALSE(manual::BindIllustrationArt(std::move(invalid)));
  source.front().atlas.palettes.front().source_clut_start = 256;
  CHECK_FALSE(manual::BindIllustrationArt(std::move(source)));
  CHECK(manual::BindIllustrationArt({}));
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

TEST_CASE("Illustration tiles retain source identities and crop the final tile",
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
                                                    .tile = 50,
                                                    .palette = 17,
                                                    .width = 16,
                                                    .height = 16,
                                                    .four_bit = true});
  CHECK(target.tiles[1] == manual::IllustrationTile{.x = 39,
                                                    .y = 55,
                                                    .tile = 37,
                                                    .palette = 17,
                                                    .width = 4,
                                                    .height = 16,
                                                    .four_bit = true});
}

TEST_CASE("Eight-bit illustrations retain their depth and crop both axes",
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
  CHECK_FALSE(target.tiles[0].four_bit);
  CHECK(target.tiles[0].tile == 37);
  CHECK(target.tiles[1].width == 2);
  CHECK(target.tiles[1].tile == 20);
  CHECK(target.tiles[2].height == 4);
  CHECK(target.tiles[2].y == 71);
}

TEST_CASE("Eight-bit illustration tile zero remains a valid source",
          "[manual-illustration]") {
  const HelpPageSprite sprite{
      .at = {}, .width = 8, .height = 16, .tiles = {0}, .blink = std::nullopt};
  BlinkState blink;
  FakeIllustration target;
  CHECK(manual::DrawIllustration(sprite, blink, 0, target) ==
        DrawResult::kDrawn);
  REQUIRE(target.tiles.size() == 1);
  CHECK(target.tiles[0].tile == 0);
  CHECK_FALSE(target.tiles[0].four_bit);
}

TEST_CASE("Illustrations carry palette identities without truncating slot 255",
          "[manual-illustration]") {
  for (auto slot : {0U, 17U, 255U}) {
    const HelpPageSprite sprite{.at = {},
                                .width = 16,
                                .height = 16,
                                .four_bit = true,
                                .clut = slot,
                                .tiles = {0},
                                .blink = std::nullopt};
    FakeIllustration target;
    BlinkState blink;
    REQUIRE(manual::DrawIllustration(sprite, blink, 0, target) ==
            DrawResult::kDrawn);
    REQUIRE(target.tiles.size() == 1);
    CHECK(target.tiles.front().palette == slot);
  }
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
  CHECK(target.tiles[0].tile == 2);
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

using LiveFrameFixture = hud_rendering_fixture::LiveFrame;

void DrawCroppedIllustration() {
  const HelpPageSprite sprite{.at = {.x = 10, .y = 20},
                              .width = 8,
                              .height = 8,
                              .four_bit = true,
                              .tiles = {37},
                              .blink = std::nullopt};
  std::array<BlinkState, 1> blinks{};
  auto art = manual::BindIllustrationArt(Topic(true));
  if (!art) FAIL(art.error());
  manual::LiveDrawPageContent({{}, {sprite}, {}}, blinks, {}, 1, *art);
}

TEST_CASE("Live illustrations retain cropped four-bit art after topic release",
          "[manual-illustration-live]") {
  LiveFrameFixture frame;
  DrawCroppedIllustration();
  REQUIRE(r::FieldDrawCount() == 1);
  const auto item = render_tests::ListedItemAt(0);
  CHECK(item.slot == 18);
  CHECK(item.polygon.clip == manual::kContentClip);
  CHECK(item.polygon.material.raw_texture);
  const auto& texture = item.polygon.material.native_texture;
  if (!texture || !texture->texture) FAIL("Manual lost its atlas");
  CHECK(texture->texture->Image().depth == content::ImageDepth::kIndexed4);
  CHECK(item.polygon.corners.front() ==
        r::DrawCorner{.x = 23, .y = 62, .u = 592, .v = 0});
  CHECK(item.polygon.corners.back() ==
        r::DrawCorner{.x = 31, .y = 70, .u = 600, .v = 8});
  CHECK(frame.UsedWords() == 0);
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
  std::array<BlinkState, 1> blinks{};
  const std::uint64_t refusals = manual::LiveIllustrationRefusalCount();
  manual::LiveDrawPageContent({{}, {sprite}, {}}, blinks, {}, 0, {});
  CHECK(manual::LiveIllustrationRefusalCount() == refusals + 1);
  CHECK(frame.UsedWords() == 0);
  CHECK(r::FieldDrawCount() == 0);
}

TEST_CASE("Live diagram lines queue flat lines from the help page",
          "[manual-illustration-live]") {
  LiveFrameFixture frame;
  const std::array<HelpPageLine, 2> lines{Line(0, 0, 100, 50),
                                          Line(0, -20, 0, -1)};
  std::array<BlinkState, 2> blinks{};

  manual::LiveDrawPageContent({{}, {}, {lines.begin(), lines.end()}}, {},
                              blinks, 0, {});
  CHECK(frame.UsedWords() == 0);
  REQUIRE(r::FieldDrawCount() == 1);
  const auto draw = render_tests::ListedItemAt(0).polygon;
  CHECK(r::IsFieldLine(draw));
  CHECK_FALSE(draw.material.gouraud);
  CHECK(draw.corners.front() == r::DrawCorner{13, 55, 1, 2, 3});
  CHECK(draw.corners[1] == r::DrawCorner{113, 105, 1, 2, 3});
  CHECK(draw.clip == manual::kContentClip);
}

TEST_CASE("Live diagram lines with other blink counts are refused",
          "[manual-illustration-live]") {
  LiveFrameFixture frame;
  const std::array<HelpPageLine, 1> lines{Line(0, 0, 0, 5)};
  std::array<BlinkState, 2> blinks{};
  const std::uint64_t refusals = manual::LiveIllustrationRefusalCount();
  std::vector<r::DrawPolygon> draws;
  CHECK_FALSE(manual::LiveDrawDiagramLines(lines, blinks, 0,
                                           manual::kContentClip, draws));
  CHECK_FALSE(
      manual::LiveDrawDiagramLines(lines, {}, 0, manual::kContentClip, draws));
  CHECK(manual::LiveIllustrationRefusalCount() == refusals + 2);
  CHECK(draws.empty());
  CHECK(frame.UsedWords() == 0);
}

TEST_CASE(
    "Live help art keeps atlas texels and the selected palette in one draw",
    "[manual-illustration-live]") {
  LiveFrameFixture frame;
  auto art = manual::BindIllustrationArt(Topic(false));
  if (!art) FAIL(art.error());
  std::array<BlinkState, 1> blinks{};
  manual::LiveDrawPageContent({{}, {help_art_tests::TextTopicSprite()}, {}},
                              blinks, {}, 0, *art);
  REQUIRE(r::FieldDrawCount() == 2);
  const auto draw = render_tests::ListedItemAt(1).polygon;
  const auto& material = draw.material.native_texture;
  if (!material || !material->texture) FAIL("Missing atlas material");
  const auto& image = material->texture->Image();
  CHECK(image.indices.at(8) == 0x81);
  CHECK(image.palettes.at(material->palette_row).at(255) == 0x80FF);
  CHECK(draw.corners.front().u == 8);
  CHECK(draw.corners.back().v == 16);
  CHECK(frame.UsedWords() == 0);
}

TEST_CASE("Missing Manual art rejects the entire run without advancing blinks",
          "[manual-illustration-live]") {
  LiveFrameFixture frame;
  auto line = Line(0, 0, 0, 10);
  line.blink = HelpBlink{.frames = "##", .frame_ticks = 1};
  const content::HelpPage page{
      .lines = {},
      .illustrations = {help_art_tests::TextTopicSprite()},
      .diagram_lines = {line}};
  std::array<BlinkState, 1> tiles{}, lines{};
  const std::uint64_t refusals = manual::LiveIllustrationRefusalCount();
  manual::LiveDrawPageContent(page, tiles, lines, 0, {});
  CHECK(manual::LiveIllustrationRefusalCount() == refusals + 1);
  CHECK(r::FieldDrawCount() == 0);
  CHECK(frame.UsedWords() == 0);
  CHECK(lines.front() == BlinkState{});
}
}  // namespace
