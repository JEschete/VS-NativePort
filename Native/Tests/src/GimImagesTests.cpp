#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/DataStore.hpp"
#include "Content/GimComposition.hpp"
#include "Content/NativeImage.hpp"
#include "Content/SplashImages.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Extract/ImageConversion.hpp"
#include "Extract/ImageFilesWriter.hpp"
#include "Legacy/Psx.hpp"
#include "Render/Display.hpp"
#include "Render/Frame.hpp"
#include "Render/GimImages.hpp"
#include "Render/GimImagesLive.hpp"
#include "Render/PageSpace.hpp"
#include "Render/PaletteAnimationLive.hpp"
#include "Render/Render.hpp"
#include "Render/TexturePagesLive.hpp"
#include "Render/UiPacketsLive.hpp"
#include "Render/UiPrimitives.hpp"

using VS::Core::Math::kQ12Unit;
using VS::Legacy::ClearOTagR;
using VS::Legacy::getClut;
using VS::Legacy::getTPage;
using VS::Legacy::LoadImage;
using VS::Legacy::nextPrim;
using VS::Legacy::RECT;
using VS::Legacy::setRECT;
using VS::Legacy::StoreImage;

// Contracts of the #276 row 6 GIM slice: the event scripts' tiled images
// (BATTLE.PRG 5BF94.c:2347-4449, 4A0A8.c:609-905).
namespace {
namespace Render = VS::Render;
using Packet = std::vector<std::uint32_t>;

constexpr std::uint32_t kLink = 0x123456;
constexpr std::uint32_t kClut = 0x12340000;

class FakeQueue final : public Render::PacketQueue {
 public:
  std::vector<Packet> packets;

  [[nodiscard]] std::uint32_t ChainLink() const override { return kLink; }
  bool Emit(std::span<const std::uint32_t> packet) override {
    packets.emplace_back(packet.begin(), packet.end());
    return true;
  }
};

constexpr std::uint32_t Tag(std::size_t words) {
  return kLink | (static_cast<std::uint32_t>(words - 1) << 24);
}

constexpr std::uint32_t Position(int x, int y) {
  return static_cast<std::uint32_t>(static_cast<std::uint16_t>(x)) |
         (static_cast<std::uint32_t>(static_cast<std::uint16_t>(y)) << 16);
}

// vs_battle_setSprite (573B8.h): bits 0-7 brightness, bit 8 transparency.
Packet Sprite(std::uint32_t mode, std::uint32_t brightness,
              std::uint32_t position, std::uint32_t size,
              std::uint32_t texture) {
  const std::uint32_t level = brightness & 0xFF;
  const std::uint32_t code = 0x64 + ((brightness >> 7) & 2);
  return {Tag(6),   mode,    level * 0x010101 | (code << 24),
          position, texture, size};
}

// vs_battle_addTile (5BF94.c:4503).
Packet Tile(std::uint32_t color, std::uint32_t position, std::uint32_t size) {
  return {Tag(4), color, position, size};
}

// func_800CBBCC's grid (5BF94.c:4071-4079): the shifts floor.
std::int16_t Coordinate(int index, int count, int scale, int offset,
                        bool vertical) {
  const int value = (index * 2 - count) * scale * (vertical ? 15 : 1);
  const int divisor = vertical ? 8192 : 128;
  const int rounded = value / divisor - (value % divisor < 0 ? 1 : 0);
  return static_cast<std::int16_t>(rounded + offset + (vertical ? 120 : 160));
}

struct TileCase {
  int columns = 0;
  int rows = 0;
  int scale = kQ12Unit;
  int offset_x = 0;
  int offset_y = 0;
};

// Every tile numbered from 1, 8-bit texels, pages from 18.
Render::GimLayer NumberedLayer(const TileCase& c, int brightness) {
  Render::GimLayer layer;
  layer.columns = static_cast<std::uint8_t>(c.columns);
  layer.rows = static_cast<std::uint8_t>(c.rows);
  layer.depth = Render::GimTexelDepth::kEightBit;
  layer.placement = {.offset_x = static_cast<std::int16_t>(c.offset_x),
                     .offset_y = static_cast<std::int16_t>(c.offset_y),
                     .scale_and_order = static_cast<std::int16_t>(c.scale),
                     .brightness = static_cast<std::uint8_t>(brightness)};
  layer.tiles.resize(static_cast<std::size_t>(c.columns) *
                     static_cast<std::size_t>(c.rows));
  for (std::size_t i = 0; i < layer.tiles.size(); ++i) {
    layer.tiles[i] = static_cast<std::uint16_t>(i + 1);
  }
  return layer;
}

Render::GimTexture Texture(int framebuffer = 0) {
  return {.clut_word = kClut,
          .first_page = 18,
          .page_count = 2,
          .framebuffer = framebuffer};
}

// The tile packets func_800CBBCC builds for a numbered layer.
std::vector<Packet> ExpectedTiles(const TileCase& c, int brightness,
                                  int blend) {
  std::vector<Packet> packets;
  if (static_cast<std::size_t>(c.columns) * static_cast<std::size_t>(c.rows) >
      VS::Content::kGimMaxCompositionCells) {
    return packets;
  }
  const int scale = c.scale & 0x3FFF;
  for (int j = 0; j < c.rows; ++j) {
    const std::int16_t top = Coordinate(j, c.rows, scale, c.offset_y, true);
    const std::int16_t bottom =
        Coordinate(j + 1, c.rows, scale, c.offset_y, true);
    if (top >= 240 || bottom < 0) {
      continue;
    }
    for (int i = 0; i < c.columns; ++i) {
      const std::int16_t left =
          Coordinate(i, c.columns, scale, c.offset_x, false);
      const std::int16_t right =
          Coordinate(i + 1, c.columns, scale, c.offset_x, false);
      if (left >= 320 || right < 0) {
        continue;
      }
      const int tile = i + (j * c.columns) + 1;
      const auto u = static_cast<std::uint32_t>((tile * 64) & 0xC0);
      const auto v = static_cast<std::uint32_t>(((tile * 64) & 0x1F00) * 15);
      const auto page =
          static_cast<std::uint32_t>(getTPage(1, 1, (tile >> 2) & 0x1C0, 256));
      const auto mode =
          static_cast<std::uint32_t>(page | VS::Legacy::_get_mode(0, 0, 0));
      if (scale == kQ12Unit) {
        packets.push_back(
            Sprite(mode, static_cast<std::uint32_t>(brightness | (blend << 8)),
                   Position(left, top), 64 | (15 << 16), u | v | kClut));
        continue;
      }
      std::uint32_t u1 = u + 64;
      u1 -= u1 >> 8;
      const auto code = static_cast<std::uint32_t>(0x2C + (blend * 2));
      packets.push_back(
          {Tag(11), mode,
           (code << 24) | (static_cast<std::uint32_t>(brightness) * 0x010101),
           Position(left, top), u | v | kClut, Position(right, top),
           u1 | v | (page << 16), Position(left, bottom), u | (v + 0xF00),
           Position(right, bottom), u1 | (v + 0xF00)});
    }
  }
  return packets;
}

// func_800CC128's two framebuffer sprites (5BF94.c:4211-4216).
void AppendFadeSprites(std::vector<Packet>& packets, int brightness,
                       int framebuffer) {
  const std::uint32_t other = framebuffer == 0 ? 320 : 0;
  const auto remainder = static_cast<std::uint32_t>(128 - brightness);
  packets.push_back(
      Sprite(0xE1000120 | (other >> 6), remainder, 0, 256 | (240 << 16), 0));
  packets.push_back(Sprite(0xE1000120 | ((other + 256) >> 6), remainder, 256,
                           64 | (240 << 16), 0));
}

// --- Tiles ---------------------------------------------------------------

TEST_CASE("GIM tiles keep the original's fixed-point grid and packet words",
          "[render-gim]") {
  const std::array<TileCase, 8> cases = {{
      {5, 16, 4096, 0, 0},
      {5, 16, 2048, 0, 0},
      {5, 16, 4095, 0, 0},
      {5, 16, 4097, 0, 0},
      {5, 16, 16383, 0, 0},
      {2, 3, 4096, 17, -9},
      {2, 3, 2048, -17, 9},
      {5, 16, 4096 | 0x4000, 0, 0},
  }};
  for (const TileCase& c : cases) {
    CAPTURE(c.columns, c.rows, c.scale, c.offset_x, c.offset_y);
    FakeQueue queue;
    CHECK(Render::DrawGimTiles(queue, NumberedLayer(c, 128), Texture()));
    CHECK(queue.packets == ExpectedTiles(c, 128, 0));
  }
}

TEST_CASE("GIM scaled tiles clip offscreen rows and columns", "[render-gim]") {
  const std::array<std::pair<int, int>, 5> offsets = {
      {{0, 0}, {-200, -100}, {200, 100}, {5000, 5000}, {-5000, -5000}}};
  for (const auto& [x, y] : offsets) {
    CAPTURE(x, y);
    const TileCase c{5, 16, 8192, x, y};
    FakeQueue queue;
    CHECK(Render::DrawGimTiles(queue, NumberedLayer(c, 128), Texture()));
    CHECK(queue.packets == ExpectedTiles(c, 128, 0));
  }
}

TEST_CASE("GIM native grids exceed the legacy tile table within a bound",
          "[render-gim]") {
  const std::array<std::pair<int, int>, 11> dimensions = {{{0, 0},
                                                           {255, 0},
                                                           {0, 255},
                                                           {250, 1},
                                                           {1, 250},
                                                           {25, 10},
                                                           {251, 1},
                                                           {1, 251},
                                                           {32, 32},
                                                           {25, 41},
                                                           {255, 255}}};
  for (const auto& [columns, rows] : dimensions) {
    CAPTURE(columns, rows);
    const TileCase c{columns, rows, 0, 0, 0};
    FakeQueue queue;
    CHECK(Render::DrawGimTiles(queue, NumberedLayer(c, 128), Texture()) ==
          (static_cast<std::size_t>(columns) * static_cast<std::size_t>(rows) <=
           VS::Content::kGimMaxCompositionCells));
    CHECK(queue.packets == ExpectedTiles(c, 128, 0));
  }
}

// A 2x2 grid at half scale spans x 128-192 and y 112-127; only tile 0 has an
// image.
Render::GimLayer BackdropLayer() {
  Render::GimLayer layer = NumberedLayer({2, 2, 2048, 0, 0}, 64);
  layer.tiles.assign(4, 0);
  layer.tiles[0] = 5;
  layer.backdrop_color = 0x1234;
  return layer;
}

// Brightness 64 halves each backdrop channel (0xA0, 0x88 and 0x20).
constexpr std::uint32_t kHalfBackdrop = 0x60104450;

TEST_CASE("GIM backdrops border the grid", "[render-gim]") {
  FakeQueue queue;
  REQUIRE(Render::DrawGimTiles(queue, BackdropLayer(), Texture()));
  REQUIRE(queue.packets.size() == 8);
  CHECK(queue.packets[0] == Tile(kHalfBackdrop, 0, 320 | (112 << 16)));
  CHECK(queue.packets[1] == Tile(kHalfBackdrop, 127 << 16, 320 | (113 << 16)));
  CHECK(queue.packets[2] == Tile(kHalfBackdrop, 0, 128 | (240 << 16)));
  CHECK(queue.packets[3] == Tile(kHalfBackdrop, 192, 128 | (240 << 16)));
}

TEST_CASE("GIM backdrops fill the grid's empty tiles", "[render-gim]") {
  FakeQueue queue;
  REQUIRE(Render::DrawGimTiles(queue, BackdropLayer(), Texture()));
  REQUIRE(queue.packets.size() == 8);
  CHECK(queue.packets[4].size() == 11);
  CHECK(queue.packets[5] ==
        Tile(kHalfBackdrop, Position(160, 112), 32 | (8 << 16)));
  CHECK(queue.packets[6] ==
        Tile(kHalfBackdrop, Position(128, 120), 32 | (7 << 16)));
  CHECK(queue.packets[7] ==
        Tile(kHalfBackdrop, Position(160, 120), 32 | (7 << 16)));
}

TEST_CASE("GIM transparent black fills empty tiles only when not blending",
          "[render-gim]") {
  Render::GimLayer layer = BackdropLayer();
  layer.backdrop_color = 0x8000;
  FakeQueue opaque;
  REQUIRE(Render::DrawGimTiles(opaque, layer, Texture()));
  CHECK(opaque.packets.size() == 8);
  CHECK(opaque.packets[0][1] == 0x60000000);
  FakeQueue blended;
  REQUIRE(Render::DrawGimFramebufferFade(blended, layer, Texture()));
  REQUIRE(blended.packets.size() == 7);
  CHECK(blended.packets[0][1] == 0x62000000);
  CHECK(blended.packets[4].size() == 11);
  CHECK(blended.packets[5].size() == 6);
}

TEST_CASE("GIM unit-scale sprites keep the unmasked left edge",
          "[render-gim]") {
  // Columns start at x -200, -136, -72, -8, 56 and 120.
  const TileCase c{5, 1, kQ12Unit, -200, 0};
  FakeQueue queue;
  REQUIRE(Render::DrawGimTiles(queue, NumberedLayer(c, 128), Texture()));
  REQUIRE(queue.packets.size() == 2);
  // The original OR'd the sign-extended x into the y half.
  CHECK(queue.packets[0][3] == 0xFFFFFFF8);
  CHECK(queue.packets[1][3] == Position(56, 112));
}

// --- Routines ------------------------------------------------------------

TEST_CASE("GIM framebuffer fades blend the tiles over the other framebuffer",
          "[render-gim]") {
  const int framebuffer = GENERATE(0, 1);
  const int scale = GENERATE(2048, 4096);
  const int brightness = GENERATE(0, 64, 128);
  CAPTURE(framebuffer, scale, brightness);
  const TileCase c{5, 16, scale, 0, 0};
  const bool fading = brightness != 128;
  std::vector<Packet> expected = ExpectedTiles(c, brightness, fading ? 1 : 0);
  if (fading) {
    AppendFadeSprites(expected, brightness, framebuffer);
  }
  FakeQueue queue;
  CHECK(Render::DrawGimFramebufferFade(queue, NumberedLayer(c, brightness),
                                       Texture(framebuffer)));
  CHECK(queue.packets == expected);
}

TEST_CASE("GIM wipes and crossfades fall back to the tiles", "[render-gim]") {
  const TileCase unit{5, 16, 4096, 0, 0};
  FakeQueue wipe;
  CHECK(Render::DrawGimScanlineWipe(wipe, NumberedLayer(unit, 32), Texture()));
  CHECK(wipe.packets == ExpectedTiles(unit, 128, 0));
  for (const int scale : {4096, 2048}) {
    const TileCase c{5, 16, scale, 0, 0};
    FakeQueue crossfade;
    CHECK(
        Render::DrawGimCrossfade(crossfade, NumberedLayer(c, 128), Texture()));
    CHECK(crossfade.packets == ExpectedTiles(c, 128, 0));
  }
}

// Lines 0 and 16 are 126 wide; tile 4 is page 1, atlas row 1, atlas column 2.
Render::GimLayer WipeLayer(int scale, int brightness) {
  Render::GimLayer layer;
  layer.columns = 5;
  layer.rows = 16;
  layer.depth = Render::GimTexelDepth::kEightBit;
  layer.backdrop_color = 0x7C1F;
  layer.placement.scale_and_order = static_cast<std::int16_t>(scale);
  layer.placement.brightness = static_cast<std::uint8_t>(brightness);
  layer.wipe_widths[0] = 126;
  layer.wipe_widths[16] = 126;
  layer.tiles.resize(80);
  layer.tiles[4] = 0x106;
  return layer;
}

std::uint32_t WipeTileMode() {
  return static_cast<std::uint32_t>(getTPage(1, 1, 64, 256) |
                                    VS::Legacy::_get_mode(0, 0, 0));
}

TEST_CASE("GIM scanline wipes split odd starts and draw empty tiles as lines",
          "[render-gim]") {
  // Half scale shows half of each width: 63 texels from the right.
  FakeQueue queue;
  REQUIRE(Render::DrawGimScanlineWipe(queue, WipeLayer(2048, 1), Texture()));
  REQUIRE(queue.packets.size() == 3);
  CHECK(queue.packets[0] == Sprite(WipeTileMode(), 128, Position(257, 0),
                                   1 | (1 << 16),
                                   (128 + 1) | (15 << 8) | kClut));
  CHECK(queue.packets[1] == Sprite(WipeTileMode(), 128, Position(258, 0),
                                   62 | (1 << 16),
                                   (128 + 2) | (15 << 8) | kClut));
  CHECK(queue.packets[2] ==
        Tile(0x40F800F8, Position(257, 16), Position(319, 16)));
}

TEST_CASE("GIM scanline wipes past unit scale recede from the left",
          "[render-gim]") {
  // Lines 0 and 16 show x 63-319 and the others all of it, one packet per
  // column.
  FakeQueue queue;
  REQUIRE(Render::DrawGimScanlineWipe(queue, WipeLayer(0x1800, 0), Texture()));
  REQUIRE(queue.packets.size() == std::size_t{240} * 5);
  CHECK(queue.packets[0] == Tile(0x40F800F8, Position(63, 0), Position(63, 0)));
  CHECK(queue.packets[4] == Sprite(WipeTileMode(), 128, Position(256, 0),
                                   64 | (1 << 16), 128 | (15 << 8) | kClut));
  CHECK(queue.packets[5] == Tile(0x40F800F8, Position(0, 1), Position(63, 1)));
}

TEST_CASE("GIM draw areas switch between the workspace and the framebuffer",
          "[render-gim]") {
  FakeQueue queue;
  REQUIRE(Render::SetGimWorkspaceDrawArea(queue, 0x100));
  REQUIRE(Render::SetGimFramebufferDrawArea(queue, 320));
  REQUIRE(queue.packets.size() == 2);
  CHECK(queue.packets[0] == Tile(0xE3040100, 0xE407FD3F, 0xE5080100));
  CHECK(queue.packets[1] == Tile(0xE3000140, 0xE403BE7F, 0xE5000140));
}

TEST_CASE("GIM crossfades compose each column in the workspace page",
          "[render-gim]") {
  Render::GimLayer layer;
  layer.columns = 1;
  layer.rows = 1;
  layer.depth = Render::GimTexelDepth::kEightBit;
  layer.placement.brightness = 64;
  layer.tiles.resize(1);
  layer.tiles[0] = 0x106;
  FakeQueue queue;
  REQUIRE(Render::DrawGimCrossfade(queue, layer, Texture()));

  // The workspace is page 20 (x 256); the other framebuffer is at x 320. The
  // column is 15 lines high from y 113.
  const auto page_mode = [](int blend) {
    return static_cast<std::uint32_t>(getTPage(2, blend, 256, 256) |
                                      VS::Legacy::_get_mode(0, 0, 0));
  };
  const Packet workspace = Tile(0xE3040100, 0xE407FD3F, 0xE5080100);
  const Packet framebuffer = Tile(0xE3000140, 0xE403BE7F, 0xE5000140);
  const auto screen_mode = static_cast<std::uint32_t>(
      getTPage(2, 0, 320, 0) | VS::Legacy::_get_mode(0, 0, 0));
  std::vector<Packet> expected;
  expected.push_back(
      Sprite(page_mode(1), 384, Position(0, 113), 64 | (15 << 16), 0));
  expected.push_back(framebuffer);
  for (const int x : {32, 0}) {
    const auto texel = static_cast<std::uint32_t>(x);
    expected.push_back(
        Sprite(page_mode(2), 384, Position(x, 0), 32 | (15 << 16), texel));
    expected.push_back(workspace);
    expected.push_back(Sprite(page_mode(1), (64 | 256) + 7, Position(x, 113),
                              32 | (15 << 16), texel));
    expected.push_back(framebuffer);
  }
  // The tile one line up from the column's top.
  expected.push_back(
      Sprite(static_cast<std::uint32_t>(getTPage(1, 0, 64, 256) |
                                        VS::Legacy::_get_mode(0, 0, 0)),
             128, 0xFFFF0000, 64 | (15 << 16), 128 | (15 << 8) | kClut));
  expected.push_back(workspace);
  for (const int x : {0, 32}) {
    const auto texel = static_cast<std::uint32_t>(x | (113 << 8));
    expected.push_back(Sprite(screen_mode, 128 - 64 + 7, Position(x, 113),
                              32 | (15 << 16), texel));
    expected.push_back(framebuffer);
    expected.push_back(
        Sprite(screen_mode, 128, Position(x, 0), 32 | (15 << 16), texel));
    expected.push_back(workspace);
  }
  expected.push_back(Tile(0x60000000, 0, 64 | (15 << 16)));
  expected.push_back(workspace);
  CHECK(queue.packets == expected);

  layer.columns = 251;
  FakeQueue refused;
  CHECK_FALSE(Render::DrawGimCrossfade(refused, layer, Texture()));
  CHECK(refused.packets.empty());
}

// --- Loading -------------------------------------------------------------

class FakeHost final : public Render::GimHost {
 public:
  struct Upload {
    Render::ScreenRect area;
    std::vector<std::uint16_t> pixels;

    bool operator==(const Upload&) const = default;
  };

  std::vector<Upload> uploads;
  std::vector<std::vector<std::uint16_t>> clut_loads;
  bool lend_pages = true;
  std::vector<std::pair<std::uint32_t, std::uint32_t>> reserved;
  std::vector<std::size_t> uploads_at_reserve;
  std::vector<std::pair<std::uint32_t, std::uint32_t>> retired;
  std::uint32_t random_value = 0;
  std::vector<int> random_requests;
  std::vector<Render::GimRefusal> refusals;

  void UploadImage(const Render::ScreenRect& area,
                   std::span<const std::uint16_t> pixels) override {
    uploads.push_back({area, {pixels.begin(), pixels.end()}});
  }
  void LoadClutColors(std::span<const std::uint16_t> colors) override {
    clut_loads.emplace_back(colors.begin(), colors.end());
  }
  [[nodiscard]] bool ReservePages(std::uint32_t first,
                                  std::uint32_t count) override {
    reserved.emplace_back(first, count);
    uploads_at_reserve.push_back(uploads.size());
    return lend_pages;
  }
  void RetirePages(std::uint32_t first, std::uint32_t count) override {
    retired.emplace_back(first, count);
  }
  [[nodiscard]] std::uint32_t RandomBits(int bit_count) override {
    random_requests.push_back(bit_count);
    return random_value;
  }
  void Refuse(Render::GimRefusal refusal) override {
    refusals.push_back(refusal);
  }
};

// The synthetic composition's strip rows, pages and atlas height, the packed
// words in each atlas row, and its source.
constexpr std::uint8_t kSyntheticStripRows = 20;
constexpr std::uint8_t kSyntheticPages = 2;
constexpr std::uint32_t kSyntheticImageHeight = 255;
constexpr std::uint32_t kSyntheticWordsPerRow = kSyntheticPages * 64;
constexpr std::string_view kSyntheticSource = "GIM/SYNTHETIC.GIM";
// A SHA-256 hex digest of zeros.
constexpr std::size_t kSyntheticHashDigits = 64;

struct SyntheticAtlases {
  VS::Content::NativeImage indexed4;
  VS::Content::NativeImage indexed8;
};

// The synthetic 4-bit and 8-bit atlases: packed word n is 0x2000 + (n mod
// 0x1000); four 16-color and two 256-color palettes of distinct colors.
SyntheticAtlases MakeSyntheticAtlases() {
  using VS::Content::ImageDepth;
  SyntheticAtlases atlases{.indexed4 = {.depth = ImageDepth::kIndexed4,
                                        .width = kSyntheticPages * 256,
                                        .height = kSyntheticImageHeight,
                                        .indices = {},
                                        .texels = {},
                                        .palettes = {}},
                           .indexed8 = {.depth = ImageDepth::kIndexed8,
                                        .width = kSyntheticPages * 128,
                                        .height = kSyntheticImageHeight,
                                        .indices = {},
                                        .texels = {},
                                        .palettes = {}}};
  VS::Content::NativeImage& indexed4 = atlases.indexed4;
  VS::Content::NativeImage& indexed8 = atlases.indexed8;
  const std::size_t packed_word_count =
      std::size_t{kSyntheticWordsPerRow} * kSyntheticImageHeight;
  indexed4.indices.reserve(packed_word_count * 4);
  indexed8.indices.reserve(packed_word_count * 2);
  for (std::size_t index = 0; index < packed_word_count; ++index) {
    const std::uint16_t word =
        static_cast<std::uint16_t>(0x2000 + (index & 0x0FFF));
    for (std::uint32_t pixel = 0; pixel < 4; ++pixel) {
      indexed4.indices.push_back(
          static_cast<std::uint8_t>((word >> (pixel * 4)) & 0x0F));
    }
    indexed8.indices.push_back(static_cast<std::uint8_t>(word));
    indexed8.indices.push_back(static_cast<std::uint8_t>(word >> 8));
  }
  for (std::uint16_t row = 0; row < 4; ++row) {
    std::vector<std::uint16_t> palette(16);
    for (std::size_t entry = 0; entry < palette.size(); ++entry) {
      palette[entry] = static_cast<std::uint16_t>(0x4000 + row * 16 + entry);
    }
    indexed4.palettes.push_back(std::move(palette));
  }
  for (std::uint16_t row = 0; row < 2; ++row) {
    std::vector<std::uint16_t> palette(256);
    for (std::size_t entry = 0; entry < palette.size(); ++entry) {
      palette[entry] = static_cast<std::uint16_t>(0x5000 + row * 256 + entry);
    }
    indexed8.palettes.push_back(std::move(palette));
  }
  indexed4.palettes.shrink_to_fit();
  indexed8.palettes.shrink_to_fit();
  return atlases;
}

VS::Content::ImageDocument SyntheticImage(std::string id,
                                          VS::Content::NativeImage image) {
  return {
      .id = std::move(id),
      .image = std::move(image),
      .material = std::nullopt,
      .provenance = {.source = std::string(kSyntheticSource),
                     .source_sha256 = std::string(kSyntheticHashDigits, '0'),
                     .offset = 32,
                     .tim = std::nullopt,
                     .texture_page = std::nullopt,
                     .preview_palette = std::nullopt,
                     .dependencies = {},
                     .note = {}}};
}

// Synthetic layer `index`: 0 a two-column 4-bit layer whose second cell is
// empty, 1 a shared-palette 8-bit layer, 2 an owned-palette 8-bit layer.
VS::Content::GimCompositionLayer SyntheticLayer(
    std::size_t index, const VS::Content::ImageDocument& image4,
    const VS::Content::ImageDocument& image8) {
  using VS::Content::GimPaletteMode;
  const GimPaletteMode mode = index == 0   ? GimPaletteMode::kIndexed4Layer
                              : index == 1 ? GimPaletteMode::kIndexed8Shared
                                           : GimPaletteMode::kIndexed8Owned;
  const std::uint8_t palette_row = mode == GimPaletteMode::kIndexed4Layer
                                       ? static_cast<std::uint8_t>(index)
                                   : mode == GimPaletteMode::kIndexed8Owned ? 1
                                                                            : 0;
  const std::uint16_t backdrop =
      mode == GimPaletteMode::kIndexed4Layer
          ? image4.image.palettes.at(palette_row).front()
          : image8.image.palettes.at(palette_row).front();
  VS::Content::GimCompositionLayer layer{
      .name = "layer-" + std::to_string(index),
      .source_layer_index = static_cast<std::uint8_t>(index),
      .source_palette_mode = mode,
      .table_offset_words = static_cast<std::uint32_t>(index * 5),
      .palette_mode = mode,
      .image_id =
          mode == GimPaletteMode::kIndexed4Layer ? image4.id : image8.id,
      .palette_row = palette_row,
      .columns = 1,
      .rows = 1,
      .backdrop_color_word = backdrop,
      .cells = {{.empty = false,
                 .page_offset = 0,
                 .row = 0,
                 .column = 0,
                 .source_word = 0x0200}}};
  if (index == 0) {
    layer.columns = 2;
    layer.cells.push_back({.empty = true,
                           .page_offset = 0,
                           .row = 0,
                           .column = 0,
                           .source_word = 0});
  }
  return layer;
}

VS::Content::GimCompositionAssets MakeAssets() {
  using VS::Content::DataStore;
  SyntheticAtlases atlases = MakeSyntheticAtlases();
  VS::Content::ImageDocument image4 = SyntheticImage(
      "image.gim.synthetic.indexed4", std::move(atlases.indexed4));
  VS::Content::ImageDocument image8 = SyntheticImage(
      "image.gim.synthetic.indexed8", std::move(atlases.indexed8));
  VS::Content::GimCompositionDocument composition{
      .id = "asset.gim.synthetic",
      .display_name = "Synthetic GIM",
      .source = std::string(kSyntheticSource),
      .source_sha256 = std::string(kSyntheticHashDigits, '0'),
      .source_bytes = std::uint64_t{19} * DataStore::kDataSectorBytes,
      .palette_offset_words = 0,
      .strips_offset_words = 16,
      .source_strip_word = 0x0114,
      .strip_rows = kSyntheticStripRows,
      .page_count = kSyntheticPages,
      .indexed4_image_id = image4.id,
      .indexed8_image_id = image8.id,
      .layers = {}};
  for (std::size_t index = 0; index < 3; ++index) {
    composition.layers.push_back(SyntheticLayer(index, image4, image8));
  }
  return {.composition = std::move(composition),
          .indexed4 = std::move(image4),
          .indexed8 = std::move(image8)};
}

std::vector<std::uint16_t> OriginalGimWords(const std::filesystem::path& root,
                                            std::string_view source) {
  auto bytes =
      VS::Content::DirectoryFileReader(root)("disc/" + std::string(source));
  if (!bytes) FAIL("Cannot read GIM import source " << source);
  REQUIRE(bytes->size() % sizeof(std::uint16_t) == 0);
  constexpr std::size_t kSectorBytes = 2048;
  bytes->resize((bytes->size() + kSectorBytes - 1) / kSectorBytes *
                kSectorBytes);
  std::vector<std::uint16_t> words(bytes->size() / sizeof(std::uint16_t));
  for (std::size_t index = 0; index < words.size(); ++index) {
    words.at(index) = static_cast<std::uint16_t>(
        std::to_integer<std::uint16_t>(bytes->at(index * 2)) |
        (std::to_integer<std::uint16_t>(bytes->at(index * 2 + 1)) << 8U));
  }
  return words;
}

struct OriginalGim {
  Render::GimImageSet set = Render::MakeGimImageSet(25);
  FakeHost host;
  std::size_t layer_count = 0;
};

void OriginalGimUpload(FakeHost& host, const std::vector<std::uint16_t>& words,
                       std::size_t offset, Render::ScreenRect area) {
  const std::size_t count = static_cast<std::size_t>(area.width) *
                            static_cast<std::size_t>(area.height);
  REQUIRE(offset + count <= words.size());
  host.UploadImage(area, std::span(words).subspan(offset, count));
}

// Independent import oracle from the native loader before a8deeed2b.
// It never calls the converter or the composition reader.
OriginalGim OriginalGimInputs(const std::vector<std::uint16_t>& words) {
  OriginalGim original;
  original.layer_count = words.at(3) + 1;
  REQUIRE(original.layer_count <= Render::kGimLayerCount);
  std::array<std::uint16_t, Render::kGimLayerCount> modes{};
  std::size_t offset = 0;
  for (std::size_t index = 0; index < original.layer_count; ++index) {
    auto& layer = original.set.layers.at(index);
    layer.columns = static_cast<std::uint8_t>(words.at(offset));
    layer.rows = static_cast<std::uint8_t>(words.at(offset) >> 8U);
    modes.at(index) = words.at(offset + 2);
    const std::size_t count = std::size_t{layer.columns} * layer.rows;
    for (std::size_t cell = 0; cell < count; ++cell) {
      layer.tiles.push_back(words.at(offset + 4 + cell));
    }
    offset += 4 + count;
  }
  const std::size_t palette = (offset + 1) & ~std::size_t{1};
  OriginalGimUpload(original.host, words, palette, {576, 511, 64, 1});
  for (std::size_t index = 0; index < original.layer_count; ++index) {
    auto& layer = original.set.layers.at(index);
    const auto mode = modes.at(index);
    layer.depth = mode == 0 ? Render::GimTexelDepth::kFourBit
                            : Render::GimTexelDepth::kEightBit;
    layer.owns_palette = mode == 2;
    layer.backdrop_color = words.at(palette + (mode == 0   ? index * 16
                                               : mode == 1 ? 64
                                                           : 320));
    if (layer.owns_palette) {
      OriginalGimUpload(original.host, words, palette + 320,
                        {576, 511, 256, 1});
    }
  }
  REQUIRE(palette + 320 <= words.size());
  original.host.LoadClutColors(std::span(words).subspan(palette + 64, 256));
  const unsigned rows = words.at(1) & 0xFFU;
  original.set.page_count = static_cast<std::uint8_t>((rows + 16) / 17);
  const std::size_t strips = palette + (std::size_t{words.at(1)} >> 8U) * 16;
  for (unsigned page = 0; page < original.set.page_count; ++page) {
    const unsigned height = std::min(17U, rows - page * 17) * 15;
    OriginalGimUpload(original.host, words,
                      strips + std::size_t{page} * 64 * 255,
                      {static_cast<std::int16_t>(576 + page * 64), 256, 64,
                       static_cast<std::int16_t>(height)});
  }
  original.set.usable = true;
  original.set.phase = Render::GimLoadPhase::kReady;
  return original;
}

void CheckImportedGimLayer(const VS::Content::GimCompositionLayer& composition,
                           const Render::GimLayer& expected,
                           const Render::GimLayer& actual) {
  CHECK(actual.columns == expected.columns);
  CHECK(actual.rows == expected.rows);
  CHECK(actual.depth == expected.depth);
  CHECK(actual.owns_palette == expected.owns_palette);
  CHECK(actual.backdrop_color == expected.backdrop_color);
  CHECK(actual.tiles == expected.tiles);
  for (std::size_t cell = 0; cell < composition.cells.size(); ++cell) {
    CHECK(composition.cells.at(cell).source_word == expected.tiles.at(cell));
  }
}

void CheckImportedGimLayers(const VS::Content::GimCompositionAssets& assets,
                            const OriginalGim& original,
                            const Render::GimImageSet& loaded) {
  REQUIRE(assets.composition.layers.size() == original.layer_count);
  CHECK(loaded.page_count == original.set.page_count);
  for (std::size_t index = 0; index < original.layer_count; ++index) {
    CheckImportedGimLayer(assets.composition.layers.at(index),
                          original.set.layers.at(index),
                          loaded.layers.at(index));
  }
}

Render::PageSpace GimPageSpace(const FakeHost& host) {
  Render::PageSpace pages;
  pages.Fill({0, 0, 640, 240}, 48, 80, 112);
  for (const auto& upload : host.uploads) {
    const auto& area = upload.area;
    pages.Upload({area.x, area.y, area.width, area.height},
                 upload.pixels.data());
  }
  for (const auto& palette : host.clut_loads) {
    pages.Upload({768, 227, 256, 1}, palette.data());
  }
  return pages;
}

struct GimPresentation {
  Render::GimDrawRoutine routine;
  Render::GimPlacement placement;
};

std::vector<Packet> GimFramePackets(
    Render::GimImageSet set, const GimPresentation& presentation,
    int framebuffer, std::optional<std::size_t> only_layer = std::nullopt) {
  FakeHost host;
  std::vector<Packet> packets;
  for (std::size_t index = 0; index < Render::kGimLayerCount; ++index) {
    if (only_layer && index != *only_layer) continue;
    if (set.layers.at(index).tiles.empty()) continue;
    REQUIRE(Render::ConfigureGimLayer(
        set, index,
        {.routine = presentation.routine, .placement = presentation.placement},
        host));
    FakeQueue queue;
    REQUIRE(Render::DrawGimLayer(queue, set, index, framebuffer));
    packets.insert(packets.end(), queue.packets.rbegin(), queue.packets.rend());
  }
  return packets;
}

void ExecuteGimFrame(Render::PageSpace& pages,
                     const std::vector<Packet>& packets, int framebuffer) {
  const int left = framebuffer == 0 ? 320 : 0;
  pages.SetDrawArea(left, 0, left + 319, 239);
  pages.SetDrawOffset(left, 0);
  for (const auto& packet : packets) {
    auto commands = std::span(packet).subspan(1);
    while (!commands.empty()) {
      const std::size_t used = pages.Execute(commands);
      REQUIRE(used > 0);
      REQUIRE(used <= commands.size());
      commands = commands.subspan(used);
    }
  }
}

void CheckGimFrame(const OriginalGim& original,
                   const Render::GimImageSet& loaded,
                   const FakeHost& loaded_host,
                   const GimPresentation& presentation, int framebuffer,
                   std::optional<std::size_t> only_layer) {
  const auto reference =
      GimFramePackets(original.set, presentation, framebuffer, only_layer);
  const auto actual =
      GimFramePackets(loaded, presentation, framebuffer, only_layer);
  REQUIRE(actual == reference);
  auto expected_pixels = GimPageSpace(original.host);
  auto actual_pixels = GimPageSpace(loaded_host);
  ExecuteGimFrame(expected_pixels, reference, framebuffer);
  ExecuteGimFrame(actual_pixels, actual, framebuffer);
  CHECK(std::ranges::equal(actual_pixels.Pixels(), expected_pixels.Pixels()));
}

void CheckGimPresentation(const OriginalGim& original,
                          const Render::GimImageSet& loaded,
                          const FakeHost& loaded_host) {
  constexpr std::array kPresentations{
      GimPresentation{Render::GimDrawRoutine::kTiles, {}},
      GimPresentation{
          Render::GimDrawRoutine::kTiles,
          {.offset_x = -19, .offset_y = 13, .scale_and_order = 2048}},
      GimPresentation{
          Render::GimDrawRoutine::kTiles,
          {.offset_x = 23, .offset_y = -17, .scale_and_order = 6144}},
      GimPresentation{Render::GimDrawRoutine::kFramebufferFade,
                      {.brightness = 64}},
      GimPresentation{Render::GimDrawRoutine::kScanlineWipe,
                      {.scale_and_order = 3072, .brightness = 0}},
      GimPresentation{Render::GimDrawRoutine::kCrossfade, {.brightness = 64}},
  };
  for (const auto& presentation : kPresentations) {
    for (const int framebuffer : {0, 1}) {
      CAPTURE(presentation.routine, presentation.placement.scale_and_order,
              framebuffer);
      CheckGimFrame(original, loaded, loaded_host, presentation, framebuffer,
                    std::nullopt);
      if (original.layer_count == 1) continue;
      for (std::size_t layer = 0; layer < original.layer_count; ++layer) {
        CAPTURE(layer);
        CheckGimFrame(original, loaded, loaded_host, presentation, framebuffer,
                      layer);
      }
    }
  }
}

VS::Content::ConversionManifest GimCorpusManifest(
    const std::filesystem::path& root) {
  if (!std::filesystem::is_regular_file(root /
                                        VS::Content::DataStore::ManifestName)) {
    SKIP("Extracted Native/data is unavailable");
  }
  auto manifest = VS::Content::LoadConversionManifest(root);
  if (!manifest) FAIL(manifest.error());
  if (!manifest->has_value()) {
    FAIL("Run VS.Extract images before GIM verification");
  }
  return std::move(**manifest);
}

TEST_CASE(
    "Converted GIM corpus preserves original native render inputs and pixels",
    "[render-gim][gim-preservation][extract]") {
  const std::filesystem::path root = "Native/data";
  const auto manifest = GimCorpusManifest(root);
  std::size_t count = 0;
  for (const auto& output : manifest.outputs) {
    if (output.converter != VS::Content::kGimCompositionConverter.name ||
        !output.id.starts_with("asset.gim.")) {
      continue;
    }
    CAPTURE(output.source);
    const auto assets =
        VS::Content::LoadGimCompositionAssets(root, manifest, output.id);
    if (!assets) FAIL(assets.error());
    const OriginalGim original =
        OriginalGimInputs(OriginalGimWords(root, output.source));
    FakeHost host;
    auto loaded = Render::MakeGimImageSet(25);
    CHECK_FALSE(Render::UpdateGimImageSet(loaded, &*assets, host));
    REQUIRE(loaded.usable);
    CHECK(host.uploads == original.host.uploads);
    CHECK(host.clut_loads == original.host.clut_loads);
    CheckImportedGimLayers(*assets, original, loaded);
    CheckGimPresentation(original, loaded, host);
    ++count;
  }
  CHECK(count == 49);
}

VS::Content::ImageDocument ReloadAuthoredGimAtlas(
    const VS::Content::ImageDocument& image) {
  const auto files = VS::Extract::EncodeImageFiles(image, "edited");
  if (!files) FAIL(files.error());
  auto loaded = VS::Content::DecodeImageFiles(
      "edited",
      [&files](
          const std::string& name) -> std::optional<std::vector<std::byte>> {
        for (const auto& file : *files) {
          if (file.name == name) return file.bytes;
        }
        return std::nullopt;
      });
  if (!loaded) FAIL(loaded.error());
  CHECK(VS::Content::PackedWords(loaded->image) ==
        VS::Content::PackedWords(image.image));
  CHECK(VS::Content::PaletteWords(loaded->image) ==
        VS::Content::PaletteWords(image.image));
  return std::move(*loaded);
}

VS::Content::GimCompositionAssets EditColdReadGim(
    VS::Content::GimCompositionAssets assets, std::size_t edited_layer) {
  for (auto* image : {&assets.indexed4, &assets.indexed8}) {
    for (auto& palette : image->image.palettes) {
      for (auto& color : palette) {
        if (color == 0) continue;
        color ^= 31;
        if (color == 0) color = 0x8000;
      }
    }
    *image = ReloadAuthoredGimAtlas(*image);
  }
  for (auto& layer : assets.composition.layers) {
    const auto& image =
        layer.palette_mode == VS::Content::GimPaletteMode::kIndexed4Layer
            ? assets.indexed4
            : assets.indexed8;
    layer.backdrop_color_word =
        image.image.palettes.at(layer.palette_row).front();
  }
  auto& cells = assets.composition.layers.at(edited_layer).cells;
  const auto occupied =
      std::ranges::find(cells, false, &VS::Content::GimTileCell::empty);
  REQUIRE(occupied != cells.end());
  occupied->empty = true;
  const auto json = VS::Content::WriteGimComposition(assets.composition);
  if (!json) FAIL(json.error());
  auto loaded = VS::Content::ReadGimComposition(
      std::as_bytes(std::span(*json)), "authored cold-read composition");
  if (!loaded) FAIL(loaded.error());
  assets.composition = std::move(*loaded);
  return assets;
}

std::vector<std::uint16_t> NativeGimFrame(
    const VS::Content::GimCompositionAssets& assets, std::size_t layer) {
  FakeHost host;
  auto set = Render::MakeGimImageSet(25);
  CHECK_FALSE(Render::UpdateGimImageSet(set, &assets, host));
  REQUIRE(set.usable);
  CHECK_FALSE(Render::UpdateGimImageSet(set, nullptr, host));
  CHECK(set.phase == Render::GimLoadPhase::kReady);
  auto pages = GimPageSpace(host);
  ExecuteGimFrame(
      pages,
      GimFramePackets(set, {Render::GimDrawRoutine::kTiles, {}}, 0, layer), 0);
  std::vector<std::uint16_t> frame(std::size_t{320} * 240);
  pages.Download({320, 0, 320, 240}, frame.data());
  REQUIRE(Render::ReleaseGimImageSet(set, host));
  return frame;
}

std::size_t OccupiedGimLayer(
    const VS::Content::GimCompositionDocument& composition) {
  for (std::size_t layer = 0; layer < composition.layers.size(); ++layer) {
    const auto& cells = composition.layers.at(layer).cells;
    if (std::ranges::any_of(cells,
                            [](const auto& cell) { return !cell.empty; })) {
      return layer;
    }
  }
  FAIL("Cold-read artwork has no occupied layer");
}

TEST_CASE("Seeded GIM native edits survive reload and change rendered artwork",
          "[render-gim][gim-authoring][extract]") {
  // random.Random("209:gim:1").sample(sorted(semantic_ids), 5).
  constexpr std::array kIds{"asset.gim.lea-monde-cathedral-report",
                            "asset.gim.credits-background-creators-sano",
                            "asset.gim.papa-caption",
                            "asset.gim.state-security-report",
                            "asset.gim.wanderer-caption-alternate"};
  const std::filesystem::path root = "Native/data";
  const auto manifest = GimCorpusManifest(root);
  for (const std::string_view id : kIds) {
    CAPTURE(id);
    const auto assets =
        VS::Content::LoadGimCompositionAssets(root, manifest, id);
    if (!assets) FAIL(assets.error());
    const std::size_t layer = OccupiedGimLayer(assets->composition);
    const auto before = NativeGimFrame(*assets, layer);
    const auto edited = EditColdReadGim(*assets, layer);
    const auto after = NativeGimFrame(edited, layer);
    CHECK(after != before);
    CHECK(NativeGimFrame(edited, layer) == after);
    CHECK(NativeGimFrame(*assets, layer) == before);
  }
}

TEST_CASE("GIM eight-bit cells cannot sample past the final atlas page",
          "[content-gim]") {
  auto assets = MakeAssets();
  auto& cell = assets.composition.layers.at(1).cells.front();
  cell.page_offset = 1;
  cell.column = 2;
  CHECK_FALSE(VS::Content::ValidateGimComposition(assets.composition));
  cell.page_offset = 0;
  cell.row = 3;
  CHECK_FALSE(VS::Content::ValidateGimComposition(assets.composition));
  cell.row = 2;
  CHECK(VS::Content::ValidateGimComposition(assets.composition));
}

VS::Content::GimCompositionAssets MakeSeventhPageAssets() {
  auto assets = MakeAssets();
  assets.composition.page_count = 7;
  assets.composition.strip_rows = 103;
  assets.indexed4.image.width = 7 * 256;
  assets.indexed4.image.indices.assign(std::size_t{7} * 256 * 255, 0);
  assets.indexed8.image.width = 7 * 128;
  assets.indexed8.image.indices.assign(std::size_t{7} * 128 * 255, 0);
  std::ranges::fill(std::span(assets.indexed4.image.indices)
                        .subspan(std::size_t{6} * 256, 256),
                    1);
  std::ranges::fill(std::span(assets.indexed8.image.indices)
                        .subspan(std::size_t{6} * 128, 128),
                    17);
  assets.indexed8.image.palettes.front().front() = 0;
  auto& layer = assets.composition.layers.at(1);
  layer.backdrop_color_word = 0;
  layer.cells.front().page_offset = 6;
  return assets;
}

TEST_CASE("GIM native seventh atlas pages retain their full texture coordinate",
          "[render-gim]") {
  const auto assets = MakeSeventhPageAssets();
  FakeHost host;
  auto set = Render::MakeGimImageSet(25);
  CHECK_FALSE(Render::UpdateGimImageSet(set, &assets, host));
  REQUIRE(set.usable);
  FakeQueue queue;
  REQUIRE(Render::DrawGimLayer(queue, set, 1, 0));
  REQUIRE(queue.packets.size() == 1);
  CHECK(queue.packets.front().at(1) == 0xE10000BFU);
  auto pages = GimPageSpace(host);
  ExecuteGimFrame(pages, queue.packets, 0);
  CHECK(pages.At(448, 112) == assets.indexed8.image.palettes.front().at(17));
}

TEST_CASE("GIM validation checks packed texels and backdrop palette values",
          "[content-gim]") {
  VS::Content::GimCompositionAssets texel_mismatch = MakeAssets();
  texel_mismatch.indexed8.image.indices.at(0) ^= 1U;
  CHECK_FALSE(VS::Content::ValidateGimCompositionImages(
                  texel_mismatch.composition, texel_mismatch.indexed4,
                  texel_mismatch.indexed8)
                  .has_value());

  VS::Content::GimCompositionAssets backdrop_mismatch = MakeAssets();
  backdrop_mismatch.composition.layers.at(0).backdrop_color_word ^= 1U;
  CHECK_FALSE(VS::Content::ValidateGimCompositionImages(
                  backdrop_mismatch.composition, backdrop_mismatch.indexed4,
                  backdrop_mismatch.indexed8)
                  .has_value());
}

// The synthetic assets with layer 0 widened past the legacy tile table to 251
// columns, its first cell drawing palette row 1's edited color.
VS::Content::GimCompositionAssets MakeWideAssets() {
  VS::Content::GimCompositionAssets assets = MakeAssets();
  auto& layer = assets.composition.layers.at(0);
  layer.columns = 251;
  layer.cells.assign(251, {.empty = false,
                           .page_offset = 0,
                           .row = 0,
                           .column = 0,
                           .source_word = 0});
  layer.cells.front().source_word = 0x0200;
  assets.indexed4.image.indices.at(0) = 1;
  assets.indexed8.image.indices.at(0) = 1;
  assets.indexed4.image.palettes.at(1).at(0) = 0x4011;
  layer.palette_row = 1;
  layer.backdrop_color_word = 0x4011;
  return assets;
}

// Checks `assets`' composition keeps its 251 cells through its JSON form and
// still validates against its atlases.
void CheckWideRoundTrip(const VS::Content::GimCompositionAssets& assets) {
  const auto json = VS::Content::WriteGimComposition(assets.composition);
  REQUIRE(json.has_value());
  const auto decoded = VS::Content::ReadGimComposition(
      std::as_bytes(std::span(json->data(), json->size())),
      "edited.composition.json");
  REQUIRE(decoded.has_value());
  CHECK(decoded->layers.front().cells.size() == 251);
  CHECK(VS::Content::ValidateGimCompositionImages(*decoded, assets.indexed4,
                                                  assets.indexed8)
            .has_value());
}

TEST_CASE("GIM native compositions exceed the legacy tile-table limit",
          "[content-gim]") {
  VS::Content::GimCompositionAssets assets = MakeWideAssets();
  CheckWideRoundTrip(assets);

  FakeHost host;
  Render::GimImageSet set = Render::MakeGimImageSet(25);
  REQUIRE_FALSE(Render::UpdateGimImageSet(set, &assets, host));
  CHECK(set.layers[0].tiles.size() == 251);
  CHECK(host.uploads.size() == 4);
  if (!host.uploads.empty() && !host.uploads.front().pixels.empty()) {
    CHECK(host.uploads.front().pixels.front() == 0x4011);
  }
  REQUIRE(Render::ConfigureGimLayer(set, 0,
                                    {.routine = Render::GimDrawRoutine::kTiles,
                                     .placement = Render::GimPlacement{}},
                                    host));
  FakeQueue queue;
  CHECK(Render::DrawGimLayer(queue, set, 0, 0));
  CHECK_FALSE(queue.packets.empty());
}

TEST_CASE("GIM source palette provenance is independent of native binding",
          "[content-gim]") {
  VS::Content::GimCompositionAssets assets = MakeAssets();
  VS::Content::GimCompositionDocument& composition = assets.composition;
  composition.palette_offset_words = 500;
  composition.strips_offset_words = 500;
  composition.source_strip_word = 0;
  composition.strip_rows = 0;
  composition.page_count = 0;
  composition.source_bytes = 2048;
  for (VS::Content::GimCompositionLayer& layer : composition.layers) {
    layer.source_palette_mode = VS::Content::GimPaletteMode::kIndexed8Shared;
    for (VS::Content::GimTileCell& cell : layer.cells) {
      cell.empty = true;
    }
  }

  REQUIRE(composition.layers.back().palette_mode ==
          VS::Content::GimPaletteMode::kIndexed8Owned);
  CHECK(VS::Content::ValidateGimComposition(composition).has_value());
}

TEST_CASE("GIM image sets start loading at full brightness and unit scale",
          "[render-gim]") {
  const Render::GimImageSet set = Render::MakeGimImageSet(20);
  CHECK(set.first_page == 20);
  CHECK(set.phase == Render::GimLoadPhase::kReading);
  CHECK_FALSE(set.usable);
  for (const Render::GimLayer& layer : set.layers) {
    CHECK(layer.loading);
    CHECK_FALSE(layer.draw_enabled);
    CHECK(layer.placement == Render::GimPlacement{});
  }
}

using PageRanges = std::vector<std::pair<std::uint32_t, std::uint32_t>>;

// Checks the synthetic composition's layers after the typed upload: their
// depths, palettes, backdrops and layer 0's first two tiles.
void CheckTypedLayers(const Render::GimImageSet& set) {
  CHECK(set.layers[0].depth == Render::GimTexelDepth::kFourBit);
  CHECK(set.layers[0].backdrop_color == 0x4000);
  CHECK(set.layers[1].depth == Render::GimTexelDepth::kEightBit);
  CHECK_FALSE(set.layers[1].owns_palette);
  CHECK(set.layers[2].owns_palette);
  CHECK(set.layers[2].backdrop_color == 0x5100);
  REQUIRE(set.layers[0].tiles.size() >= 2);
  CHECK(set.layers[0].tiles[0] == 0x0200);
  CHECK(set.layers[0].tiles[1] == 0);
}

// Checks the synthetic composition's palette rows and two atlas pages reach
// their framebuffer areas.
void CheckTypedUploads(const FakeHost& host) {
  CHECK(host.uploads.size() == 4);
  CHECK(host.uploads[0].area == Render::ScreenRect{576, 511, 64, 1});
  CHECK(host.uploads[0].pixels.size() == 64);
  CHECK(host.uploads[1].area == Render::ScreenRect{576, 511, 256, 1});
  CHECK(host.uploads[2].area == Render::ScreenRect{576, 256, 64, 255});
  CHECK(host.uploads[3].area == Render::ScreenRect{640, 256, 64, 45});
  CHECK(host.uploads[2].pixels.size() == std::size_t{64} * 255);
  CHECK(host.uploads[3].pixels.size() == std::size_t{64} * 45);
}

TEST_CASE("GIM typed compositions upload palettes and atlas pages",
          "[render-gim]") {
  const VS::Content::GimCompositionAssets assets = MakeAssets();
  FakeHost host;
  Render::GimImageSet set = Render::MakeGimImageSet(25);
  CHECK_FALSE(Render::UpdateGimImageSet(set, &assets, host));
  REQUIRE(set.usable);
  CHECK(set.page_count == 2);
  CheckTypedLayers(set);
  CheckTypedUploads(host);
  CHECK(host.clut_loads.size() == 1);
  CHECK(host.clut_loads.front() == assets.indexed8.image.palettes.front());
  CHECK(host.reserved == PageRanges{{25, 2}});
  CHECK(host.uploads_at_reserve == std::vector<std::size_t>{0});
}

TEST_CASE("GIM typed image loading advances phases and releases source images",
          "[render-gim]") {
  const VS::Content::GimCompositionAssets assets = MakeAssets();
  FakeHost host;
  Render::GimImageSet set = Render::MakeGimImageSet(25);
  CHECK_FALSE(Render::UpdateGimImageSet(set, &assets, host));
  CHECK(set.phase == Render::GimLoadPhase::kUploaded);
  CHECK(set.layers[0].loading);
  CHECK_FALSE(Render::UpdateGimImageSet(set, &assets, host));
  CHECK(set.phase == Render::GimLoadPhase::kReady);
  CHECK_FALSE(set.layers[0].loading);
  CHECK(Render::UpdateGimImageSet(set, nullptr, host));
  CHECK(Render::ReleaseGimImageSet(set, host));
  CHECK(host.retired == PageRanges{{25, 2}});
}

TEST_CASE("GIM reset retires reserved pages before the image is ready",
          "[render-gim]") {
  const VS::Content::GimCompositionAssets assets = MakeAssets();
  FakeHost host;
  Render::GimImageSet set = Render::MakeGimImageSet(25);
  REQUIRE(Render::ConfigureGimLayer(
      set, 1, {.routine = Render::GimDrawRoutine::kCrossfade, .placement = {}},
      host));
  CHECK_FALSE(Render::UpdateGimImageSet(set, &assets, host));
  CHECK(set.phase == Render::GimLoadPhase::kUploaded);
  CHECK(host.reserved == PageRanges{{25, 2}, {27, 1}});
  CHECK_FALSE(Render::ReleaseGimImageSet(set, host));
  CHECK(host.retired.empty());

  Render::RetireGimImageSetPages(set, host);
  CHECK(host.retired == PageRanges{{25, 2}, {27, 1}});
  CHECK_FALSE(set.pages_reserved);
  CHECK_FALSE(set.workspace_page.has_value());
}

// Checks `host` refused invalid assets and received nothing for them.
void CheckRefusedBeforeUpload(const FakeHost& host) {
  CHECK(host.refusals ==
        std::vector<Render::GimRefusal>{Render::GimRefusal::kInvalidAssets});
  CHECK(host.uploads.empty());
  CHECK(host.clut_loads.empty());
  CHECK(host.reserved.empty());
}

TEST_CASE("GIM invalid native assets are refused before any upload",
          "[render-gim]") {
  VS::Content::GimCompositionAssets assets = MakeAssets();
  assets.indexed4.image.indices.front() = 16;
  FakeHost host;
  Render::GimImageSet set = Render::MakeGimImageSet(25);
  CHECK_FALSE(Render::UpdateGimImageSet(set, &assets, host));
  CHECK_FALSE(set.usable);
  CheckRefusedBeforeUpload(host);
  CHECK_FALSE(Render::UpdateGimImageSet(set, nullptr, host));
  CHECK_FALSE(set.layers[0].loading);
  FakeQueue queue;
  CHECK_FALSE(Render::DrawGimLayer(queue, set, 0, 0));
  CHECK(queue.packets.empty());
  CHECK(Render::ReleaseGimImageSet(set, host));
}

// Configures layer 1 of `set` as a crossfade at brightness 64 and checks it
// draws without reserving pages before the image loads.
void ConfigureEarlyCrossfade(Render::GimImageSet& set, FakeHost& host) {
  REQUIRE(
      Render::ConfigureGimLayer(set, 1,
                                {.routine = Render::GimDrawRoutine::kCrossfade,
                                 .placement = {.brightness = 64}},
                                host));
  CHECK(set.layers[1].draw_enabled);
  CHECK(host.reserved.empty());
}

TEST_CASE("GIM crossfades reserve workspace after typed page count is known",
          "[render-gim]") {
  const VS::Content::GimCompositionAssets assets = MakeAssets();
  FakeHost host;
  Render::GimImageSet set = Render::MakeGimImageSet(25);
  ConfigureEarlyCrossfade(set, host);
  CHECK_FALSE(Render::ReleaseGimImageSet(set, host));
  CHECK_FALSE(Render::UpdateGimImageSet(set, &assets, host));
  CHECK(host.reserved == PageRanges{{25, 2}, {27, 1}});
  CHECK(set.workspace_page == std::optional<std::uint8_t>{27});
  Render::ActivateGimLayer(set, 1, host);
  CHECK(host.reserved.size() == 2);
  CHECK_FALSE(Render::UpdateGimImageSet(set, &assets, host));
  CHECK(Render::ReleaseGimImageSet(set, host));
  CHECK(host.retired == PageRanges{{25, 2}, {27, 1}});
}

TEST_CASE("GIM pages the host does not lend are not retired", "[render-gim]") {
  const VS::Content::GimCompositionAssets assets = MakeAssets();
  FakeHost refusing;
  refusing.lend_pages = false;
  Render::GimImageSet unlent = Render::MakeGimImageSet(25);
  CHECK_FALSE(Render::UpdateGimImageSet(unlent, &assets, refusing));
  CHECK(refusing.refusals ==
        std::vector<Render::GimRefusal>{Render::GimRefusal::kPagesUnavailable});
  CHECK_FALSE(unlent.usable);
  CHECK(refusing.uploads.empty());
  CHECK(refusing.clut_loads.empty());
  CHECK_FALSE(Render::UpdateGimImageSet(unlent, nullptr, refusing));
  CHECK(Render::ReleaseGimImageSet(unlent, refusing));
  CHECK(refusing.retired.empty());
}

TEST_CASE("GIM crossfades refuse an unavailable workspace without drawing",
          "[render-gim]") {
  const auto assets = MakeAssets();
  auto set = Render::MakeGimImageSet(25);
  FakeHost host;
  CHECK_FALSE(Render::UpdateGimImageSet(set, &assets, host));
  host.lend_pages = false;
  REQUIRE(
      Render::ConfigureGimLayer(set, 1,
                                {.routine = Render::GimDrawRoutine::kCrossfade,
                                 .placement = {.brightness = 64}},
                                host));
  CHECK(host.refusals ==
        std::vector<Render::GimRefusal>{Render::GimRefusal::kPagesUnavailable});
  CHECK_FALSE(set.workspace_page.has_value());
  FakeQueue queue;
  CHECK_FALSE(Render::DrawGimLayer(queue, set, 1, 0));
  CHECK(queue.packets.empty());
  Render::RetireGimImageSetPages(set, host);
  CHECK(host.retired == PageRanges{{25, 2}});
}

TEST_CASE("GIM blank compositions need no texture pages", "[render-gim]") {
  auto assets = MakeAssets();
  assets.composition.strip_rows = 0;
  assets.composition.page_count = 0;
  for (auto& layer : assets.composition.layers) {
    for (auto& cell : layer.cells) cell.empty = true;
  }
  assets.indexed4.image.width = 256;
  assets.indexed4.image.height = 15;
  assets.indexed4.image.indices.assign(std::size_t{256} * 15, 0);
  assets.indexed8.image.width = 128;
  assets.indexed8.image.height = 15;
  assets.indexed8.image.indices.assign(std::size_t{128} * 15, 0);
  FakeHost host;
  host.lend_pages = false;
  auto set = Render::MakeGimImageSet(25);
  CHECK_FALSE(Render::UpdateGimImageSet(set, &assets, host));
  CHECK(set.usable);
  CHECK(host.reserved.empty());
  CHECK(host.refusals.empty());
  Render::RetireGimImageSetPages(set, host);
  CHECK(host.retired.empty());
}

TEST_CASE("GIM scanline wipes walk their widths from the random stream",
          "[render-gim]") {
  FakeHost host;
  Render::GimImageSet set = Render::MakeGimImageSet(25);
  REQUIRE(Render::ConfigureGimLayer(
      set, 2,
      {.routine = Render::GimDrawRoutine::kScanlineWipe, .placement = {}},
      host));
  // With every draw 0, the first step overshoots below 0 and restarts at
  // 128; each later step adds 64.
  const auto width = [](int angle) {
    return static_cast<std::uint16_t>((VS::Core::Math::Sine(angle) >> 3) + 320);
  };
  const std::array<std::uint16_t, 240>& widths = set.layers[2].wipe_widths;
  CHECK(widths[0] == width(0));
  for (int line = 1; line < 240; ++line) {
    CAPTURE(line);
    CHECK(widths[static_cast<std::size_t>(line)] ==
          width(128 + (64 * (line - 1))));
  }
  std::vector<int> requests = {9, 10, 8, 10, 10};
  for (int line = 1; line < 240; ++line) {
    requests.insert(requests.end(), {8, 10});
  }
  CHECK(host.random_requests == requests);
  CHECK(host.reserved.empty());
}

TEST_CASE("GIM layer setups past the three layers are refused",
          "[render-gim]") {
  FakeHost host;
  Render::GimImageSet set = Render::MakeGimImageSet(25);
  CHECK_FALSE(Render::ConfigureGimLayer(set, 3, {}, host));
  Render::ActivateGimLayer(set, 3, host);
  CHECK(host.refusals ==
        std::vector<Render::GimRefusal>{Render::GimRefusal::kLayerOutOfRange,
                                        Render::GimRefusal::kLayerOutOfRange});
  for (const Render::GimLayer& layer : set.layers) {
    CHECK_FALSE(layer.draw_enabled);
  }
}

TEST_CASE("GIM layers pick their ordering table and CLUT", "[render-gim]") {
  Render::GimImageSet set = Render::MakeGimImageSet(20);
  set.layers[1].placement.scale_and_order = 0x4000 | kQ12Unit;
  CHECK(Render::GimLayerOrderingEntry(set, 0) ==
        Render::GimOrderingEntry{.scene = false, .entry = 6});
  CHECK(Render::GimLayerOrderingEntry(set, 1) ==
        Render::GimOrderingEntry{.scene = true, .entry = 0x7FD});
  CHECK(Render::GimLayerOrderingEntry(set, 2) ==
        Render::GimOrderingEntry{.scene = false, .entry = 2});

  const auto clut = [](int x, int y) {
    return static_cast<std::uint32_t>(getClut(x, y)) << 16;
  };
  CHECK(Render::GimLayerClutWord(set, 1) == clut(256 + 16, 511));
  set.layers[1].depth = Render::GimTexelDepth::kEightBit;
  CHECK(Render::GimLayerClutWord(set, 1) == clut(768, 227));
  set.layers[1].owns_palette = true;
  CHECK(Render::GimLayerClutWord(set, 1) == clut(256, 511));
}

// Layer 0 is a full-brightness 5x16 numbered grid; the set is not yet usable.
Render::GimImageSet DrawableSet() {
  Render::GimImageSet set = Render::MakeGimImageSet(18);
  set.layers[0] = NumberedLayer({5, 16, kQ12Unit, 0, 0}, 128);
  set.page_count = 2;
  return set;
}

TEST_CASE("GIM layers draw nothing until usable or past the three layers",
          "[render-gim]") {
  Render::GimImageSet set = DrawableSet();
  FakeQueue queue;
  CHECK_FALSE(Render::DrawGimLayer(queue, set, 0, 0));
  set.usable = true;
  CHECK_FALSE(Render::DrawGimLayer(queue, set, 3, 0));
  CHECK(queue.packets.empty());
}

TEST_CASE("GIM layers draw their routine with their CLUT", "[render-gim]") {
  Render::GimImageSet set = DrawableSet();
  set.usable = true;
  FakeQueue queue;
  CHECK(Render::DrawGimLayer(queue, set, 0, 0));
  REQUIRE(queue.packets.size() == 80);
  CHECK(queue.packets[0][4] ==
        ((64U & 0xC0U) | Render::GimLayerClutWord(set, 0)));
}

TEST_CASE("GIM dark layers draw only scanline wipes", "[render-gim]") {
  Render::GimImageSet set = DrawableSet();
  set.usable = true;
  set.layers[0].placement.brightness = 0;
  FakeQueue dark;
  CHECK_FALSE(Render::DrawGimLayer(dark, set, 0, 0));
  CHECK(dark.packets.empty());
  // A wipe at brightness 0 runs from the left.
  set.layers[0].routine = Render::GimDrawRoutine::kScanlineWipe;
  CHECK(Render::DrawGimLayer(dark, set, 0, 0));
  CHECK(dark.packets.size() == 80);
}

// --- Live binding --------------------------------------------------------

namespace fs = std::filesystem;

void Put16At(std::vector<std::byte>& bytes, std::size_t offset,
             std::uint16_t value) {
  bytes.at(offset) = static_cast<std::byte>(value & 0xFFU);
  bytes.at(offset + 1) = static_cast<std::byte>(value >> 8U);
}

std::vector<std::byte> LiveGimBytes() {
  constexpr std::size_t kPaletteOffset = 10;
  constexpr std::size_t kStripsOffset = kPaletteOffset + std::size_t{36} * 16;
  constexpr std::size_t kStripWords = std::size_t{64} * 15;
  std::vector<std::byte> bytes(4096);
  Put16At(bytes, 0, 0x0105);
  Put16At(bytes, 2, 0x2401);
  Put16At(bytes, 4, 2);
  Put16At(bytes, 6, 0);
  for (std::size_t cell = 0; cell < 5; ++cell) {
    Put16At(bytes, (4 + cell) * sizeof(std::uint16_t), 0x0200);
  }
  for (std::size_t index = 0; index < 64 + 256; ++index) {
    Put16At(bytes, (kPaletteOffset + index) * 2,
            static_cast<std::uint16_t>(0x4000 + index));
  }
  for (std::size_t index = 0; index < 256; ++index) {
    Put16At(bytes, (kPaletteOffset + 320 + index) * 2,
            static_cast<std::uint16_t>(0x8000 + index));
  }
  Put16At(bytes, (kPaletteOffset + 320) * 2, 0x4000);
  for (std::size_t index = 0; index < kStripWords; ++index) {
    Put16At(bytes, (kStripsOffset + index) * 2,
            static_cast<std::uint16_t>(0x2000 + (index & 0x0FFF)));
  }
  return bytes;
}

std::expected<void, std::string> EditNativeGimAtlases(
    const fs::path& root, const VS::Content::ConversionManifest& manifest,
    std::string_view asset_id) {
  auto assets = VS::Content::LoadGimCompositionAssets(root, manifest, asset_id);
  if (!assets) return std::unexpected(assets.error());
  auto& image4 = assets->indexed4.image;
  auto& image8 = assets->indexed8.image;
  if (image4.indices.size() < 4 || image8.indices.size() < 2) {
    return std::unexpected("temporary GIM atlases have no packed texel");
  }
  image4.indices.front() =
      static_cast<std::uint8_t>((image4.indices.front() + 1U) % 16U);
  const std::uint16_t first_word = VS::Content::PackedWords(image4).front();
  image8.indices[0] = static_cast<std::uint8_t>(first_word & 0xFFU);
  image8.indices[1] = static_cast<std::uint8_t>(first_word >> 8U);
  if (VS::Content::PackedWords(image4) != VS::Content::PackedWords(image8)) {
    return std::unexpected("edited GIM atlases do not share source texels");
  }
  for (const VS::Content::ImageDocument* const image :
       {&assets->indexed4, &assets->indexed8}) {
    constexpr std::string_view kImageIdPrefix = "image.gim.";
    if (!image->id.starts_with(kImageIdPrefix)) {
      return std::unexpected("temporary GIM atlas ID has no authoring stem");
    }
    auto encoded = VS::Extract::EncodeImageFiles(
        *image, image->id.substr(kImageIdPrefix.size()));
    if (!encoded) return std::unexpected(encoded.error());
    if (auto written =
            VS::Extract::WriteImageFiles(root / "textures" / "gim", *encoded);
        !written) {
      return std::unexpected(written.error());
    }
  }
  return {};
}

class TemporaryGimStore {
 public:
  TemporaryGimStore() {
    static unsigned sequence = 0;
    root_ = fs::temp_directory_path() /
            ("vs-native-gim-live-" + std::to_string(sequence++));
  }

  std::expected<void, std::string> Prepare(bool edit_native_composition,
                                           bool edit_native_atlas) {
    fs::create_directories(root_ / "disc" / "GIM");
    const std::vector<std::byte> bytes = LiveGimBytes();
    std::ofstream source(root_ / "disc" / "GIM" / "TEST.GIM", std::ios::binary);
    if (!source) {
      return std::unexpected("could not create the temporary GIM source");
    }
    source.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));
    source.close();
    if (!source) {
      return std::unexpected("could not write the temporary GIM source");
    }
    std::ofstream manifest_file(root_ / VS::Content::DataStore::ManifestName);
    manifest_file << "lba\tsize\tform\tpath\n"
                  << "100\t" << bytes.size() << "\traw\tGIM/TEST.GIM\n";
    if (!manifest_file) {
      return std::unexpected("could not create the temporary files manifest");
    }
    manifest_file.close();
    if (!manifest_file) {
      return std::unexpected("could not write the temporary files manifest");
    }
    const auto converted = VS::Extract::ConvertDiscImages(root_, false);
    if (!converted) return std::unexpected(converted.error());
    if (converted->converted != 3) {
      return std::unexpected("expected three GIM conversion outputs, got " +
                             std::to_string(converted->converted));
    }
    const auto loaded_manifest = VS::Content::LoadConversionManifest(root_);
    if (!loaded_manifest) {
      return std::unexpected(loaded_manifest.error());
    }
    if (!loaded_manifest->has_value()) {
      return std::unexpected("temporary conversion manifest is missing");
    }
    const VS::Content::ConversionManifest& manifest = **loaded_manifest;
    const auto* const output = manifest.Find("asset.gim.test.gim");
    if (output == nullptr) {
      return std::unexpected(
          "temporary GIM output is absent from the manifest");
    }
    auto composition =
        VS::Content::LoadGimComposition(root_, manifest, "asset.gim.test.gim");
    if (!composition) return std::unexpected(composition.error());
    if (edit_native_atlas) {
      if (auto edited =
              EditNativeGimAtlases(root_, manifest, "asset.gim.test.gim");
          !edited) {
        return std::unexpected(edited.error());
      }
    }
    if (!edit_native_composition) return {};
    auto& layer = composition->layers.at(0);
    const std::vector<VS::Content::GimTileCell> imported_cells = layer.cells;
    layer.columns = 251;
    layer.cells.assign(251, {.empty = false,
                             .page_offset = 0,
                             .row = 0,
                             .column = 0,
                             .source_word = 0});
    for (std::size_t index = 0; index < imported_cells.size(); ++index) {
      layer.cells.at(index).source_word = imported_cells.at(index).source_word;
    }
    const auto authored = VS::Content::WriteGimComposition(*composition);
    if (!authored) return std::unexpected(authored.error());
    const auto file =
        std::ranges::find_if(output->files, [](const std::string& path) {
          return path.ends_with(VS::Content::kGimCompositionSuffix);
        });
    if (file == output->files.end()) {
      return std::unexpected("temporary GIM composition file is unlisted");
    }
    std::ofstream native(root_ / *file, std::ios::binary | std::ios::trunc);
    if (!native) {
      return std::unexpected("could not open the native GIM composition");
    }
    native.write(authored->data(),
                 static_cast<std::streamsize>(authored->size()));
    native.close();
    if (!native) {
      return std::unexpected("could not write the native GIM composition");
    }
    return {};
  }

  TemporaryGimStore(const TemporaryGimStore&) = delete;
  TemporaryGimStore& operator=(const TemporaryGimStore&) = delete;

  // NOLINTNEXTLINE(bugprone-exception-escape): cleanup uses the error_code API.
  ~TemporaryGimStore() {
    std::error_code error;
    fs::remove_all(root_, error);
  }

  const fs::path& Root() const { return root_; }

 private:
  fs::path root_;
};

struct LiveGimFixture {
  TemporaryGimStore data;
  VS::Content::DataStore::ScopedOverride store_restore;
  Render::TexturePageTable saved_pages = Render::LiveTexturePages();
  Render::ClutRowColors saved_clut =
      Render::LivePaletteAnimation().palettes[3].colors;
  VS::Render::FrameScratch saved_frame = VS::Render::FrameScratchpad();
  void* saved_buffer = VS::Render::legacyPrimitiveBuffers[0];
  void* saved_table = VS::Render::legacyOrderingTables[0];
  int saved_framebuffer = VS::Render::frameBuf;
  RECT clut_strip{};
  RECT texture_strip{};
  std::vector<std::uint16_t> saved_clut_strip = std::vector<std::uint16_t>(256);
  std::vector<std::uint16_t> saved_texture_strip =
      std::vector<std::uint16_t>(std::size_t{64} * 15);
  std::vector<std::uint32_t> storage =
      std::vector<std::uint32_t>(0x20000 / 4, 0xDEADBEEF);
  std::vector<std::uint32_t> ordering = std::vector<std::uint32_t>(0x2088 / 4);

  explicit LiveGimFixture(bool edit_native_composition = false,
                          bool edit_native_atlas = false) {
    const auto prepared =
        data.Prepare(edit_native_composition, edit_native_atlas);
    if (!prepared) {
      FAIL("Temporary GIM conversion failed: " << prepared.error());
    }
    Render::ForgetLiveGimImages();
    REQUIRE(VS::Content::DataStore::Open(data.Root()).has_value());
    Render::InitializeLiveTexturePages();
    setRECT(&clut_strip, 576, 511, 256, 1);
    setRECT(&texture_strip, 576, 256, 64, 15);
    StoreImage(&clut_strip,
               reinterpret_cast<std::uint32_t*>(saved_clut_strip.data()));
    StoreImage(&texture_strip,
               reinterpret_cast<std::uint32_t*>(saved_texture_strip.data()));
    VS::Render::frameBuf = 0;
    VS::Render::legacyPrimitiveBuffers[0] = storage.data();
    VS::Render::legacyOrderingTables[0] = ordering.data();
    VS::Render::FrameScratchpad().primitive_cursor = storage.data();
    VS::Render::FrameScratchpad().ordering_table = ordering.data() + 18;
    VS::Render::FrameScratchpad().overlay_ordering_table = ordering.data() + 2;
    ClearOTagR(ordering.data(), static_cast<int>(ordering.size()));
  }
  LiveGimFixture(const LiveGimFixture&) = delete;
  LiveGimFixture& operator=(const LiveGimFixture&) = delete;
  ~LiveGimFixture() {
    Render::ForgetLiveGimImages();
    Render::LiveTexturePages() = saved_pages;
    Render::LoadLiveClutRow(3, 0, saved_clut);
    LoadImage(&clut_strip,
              reinterpret_cast<std::uint32_t*>(saved_clut_strip.data()));
    LoadImage(&texture_strip,
              reinterpret_cast<std::uint32_t*>(saved_texture_strip.data()));
    VS::Render::FrameScratchpad() = saved_frame;
    VS::Render::legacyPrimitiveBuffers[0] = saved_buffer;
    VS::Render::legacyOrderingTables[0] = saved_table;
    VS::Render::frameBuf = saved_framebuffer;
  }
};

// Checks live GIM requests made while no image set is queued change nothing
// but count one refusal past `refused`.
void CheckRequestsWithoutImages(const LiveGimFixture& live,
                                std::uint64_t refused) {
  CHECK_FALSE(Render::LiveGimImagesPresent());
  CHECK(Render::LiveGimImages() == nullptr);
  CHECK(Render::LiveGimImageLoading() == 0);
  CHECK(Render::RefusedLiveGimRequestCount() == refused + 1);
  CHECK_FALSE(Render::LiveGimLayerPlacement(0).has_value());
  Render::ConfigureLiveGimLayer(0, 0, 1, 2, kQ12Unit, 128);
  Render::PlaceLiveGimLayer(0, 1, 2, kQ12Unit, 128);
  Render::UpdateLiveGimImages();
  Render::ReleaseLiveGimImages();
  CHECK(Render::LiveGimImages() == nullptr);
  CHECK(VS::Render::FrameScratchpad().primitive_cursor == live.storage.data());
}

TEST_CASE("Live GIM requests without an image set do nothing", "[render-gim]") {
  LiveGimFixture live;
  const std::uint64_t refused = Render::RefusedLiveGimRequestCount();
  CheckRequestsWithoutImages(live, refused);

  Render::QueueLiveGimImage("asset.gim.missing.gim", 25);
  REQUIRE(Render::LiveGimImagesPresent());
  Render::UpdateLiveGimImages();
  CHECK(Render::RefusedLiveGimRequestCount() == refused + 2);
  REQUIRE(Render::LiveGimImages() != nullptr);
  CHECK_FALSE(Render::LiveGimImages()->usable);
  Render::UpdateLiveGimImages();
  CHECK(Render::LiveGimImageLoading() == 0);
  Render::ReleaseLiveGimImages();
  CHECK_FALSE(Render::LiveGimImagesPresent());
}

void QueueNativeImage() { Render::QueueLiveGimImage("asset.gim.test.gim", 25); }

void FinishNativeImage() {
  Render::UpdateLiveGimImages();
  Render::UpdateLiveGimImages();
}

std::size_t DrawLiveGimPrimitiveWordCount(bool edit_native_composition) {
  LiveGimFixture live(edit_native_composition);
  QueueNativeImage();
  Render::ConfigureLiveGimLayer(0, 0, 0, 0, kQ12Unit, 128);
  FinishNativeImage();
  Render::UpdateLiveGimImages();
  const auto* const cursor = static_cast<const std::uint32_t*>(
      VS::Render::FrameScratchpad().primitive_cursor);
  return static_cast<std::size_t>(cursor - live.storage.data());
}

std::vector<std::uint16_t> ReadLiveGimTextureStrip(bool edit_native_atlas) {
  LiveGimFixture live(false, edit_native_atlas);
  QueueNativeImage();
  FinishNativeImage();
  REQUIRE(Render::LiveGimImages() != nullptr);
  REQUIRE(Render::LiveGimImages()->usable);
  REQUIRE(Render::LiveGimImages()->phase == Render::GimLoadPhase::kReady);
  std::vector<std::uint16_t> pixels(std::size_t{64} * 15);
  RECT area{};
  setRECT(&area, 576, 256, 64, 15);
  StoreImage(&area, reinterpret_cast<std::uint32_t*>(pixels.data()));
  return pixels;
}

// Checks the live image set after loading the edited composition: layer 0
// holds its 251 authored columns, the other layers nothing.
void CheckEditedLiveLayers(const Render::GimImageSet* updated) {
  CHECK(updated != nullptr);
  if (updated != nullptr) {
    CHECK(updated->layers[0].columns == 251);
    CHECK(updated->layers[0].tiles.size() == 251);
    CHECK(updated->layers[1].tiles.empty());
    CHECK(updated->layers[2].tiles.empty());
  }
}

TEST_CASE("Live GIM images load stable-ID native compositions",
          "[render-gim]") {
  const LiveGimFixture live(true);
  QueueNativeImage();
  REQUIRE(Render::LiveGimImagesPresent());
  CHECK(Render::LiveGimImageLoading() == 1);
  const Render::GimImageSet* const set = Render::LiveGimImages();
  Render::QueueLiveGimImage("asset.gim.other.gim", 25);
  CHECK(Render::LiveGimImages() == set);
  if (set != nullptr) {
    CHECK(set->layers[0].columns == 0);
  }
  Render::UpdateLiveGimImages();
  CheckEditedLiveLayers(Render::LiveGimImages());
}

TEST_CASE("Live GIM drawing uses native composition edits", "[render-gim]") {
  const std::size_t imported_words = DrawLiveGimPrimitiveWordCount(false);
  const std::size_t edited_words = DrawLiveGimPrimitiveWordCount(true);
  CHECK(edited_words > imported_words);
}

TEST_CASE("Live GIM atlas PNG edits reach the texture upload", "[render-gim]") {
  const std::vector<std::uint16_t> imported = ReadLiveGimTextureStrip(false);
  const std::vector<std::uint16_t> edited = ReadLiveGimTextureStrip(true);
  CHECK(edited != imported);
}

TEST_CASE("Live GIM layers keep their placement while the file loads",
          "[render-gim]") {
  const LiveGimFixture live;
  QueueNativeImage();
  Render::ConfigureLiveGimLayer(0, 0, 0, 0, kQ12Unit, 128);
  Render::PlaceLiveGimLayer(0, 0, 0, kQ12Unit | 0x10000, 128);
  CHECK(Render::LiveGimLayerPlacement(0).has_value());
  // Placements keep the low 16 bits of the scale and order word.
  const Render::GimPlacement placement =
      Render::LiveGimLayerPlacement(0).value_or(Render::GimPlacement{});
  CHECK(placement.scale_and_order == kQ12Unit);
  Render::UpdateLiveGimImages();
  REQUIRE(Render::LiveGimImages() != nullptr);
  CHECK(Render::LiveGimImages()->phase == Render::GimLoadPhase::kUploaded);
}

TEST_CASE("Live GIM layer setups past the four routines are refused",
          "[render-gim]") {
  const LiveGimFixture live;
  QueueNativeImage();
  const std::uint64_t refused = Render::RefusedLiveGimRequestCount();
  Render::ConfigureLiveGimLayer(0, Render::kGimDrawRoutineCount, 0, 0, kQ12Unit,
                                128);
  Render::ConfigureLiveGimLayer(0, -1, 0, 0, kQ12Unit, 128);
  CHECK(Render::RefusedLiveGimRequestCount() == refused + 2);
  REQUIRE(Render::LiveGimImages() != nullptr);
  CHECK_FALSE(Render::LiveGimImages()->layers[0].draw_enabled);
}

TEST_CASE("Live GIM images upload their native atlases once", "[render-gim]") {
  const LiveGimFixture live;
  QueueNativeImage();
  Render::UpdateLiveGimImages();
  REQUIRE(Render::LiveGimImages() != nullptr);
  CHECK(Render::LiveGimImages()->usable);
  CHECK(Render::LiveTexturePages()[25] ==
        Render::TexturePage{.state = Render::TexturePageState::kOwned,
                            .owner = Render::kGimTextureOwner});
  CHECK(Render::LivePaletteAnimation().palettes[3].colors[0] == 0x4040);
  Render::UpdateLiveGimImages();
  CHECK(Render::LiveGimImageLoading() == 0);
  CHECK(VS::Render::FrameScratchpad().primitive_cursor == live.storage.data());
}

TEST_CASE("Live GIM images draw into the overlay table", "[render-gim]") {
  LiveGimFixture live;
  QueueNativeImage();
  Render::ConfigureLiveGimLayer(0, 0, 0, 0, kQ12Unit, 128);
  FinishNativeImage();
  Render::UpdateLiveGimImages();
  // The backdrop bands above and below the row (colour 0x4000, full blue),
  // then the five tiles, link in front of the overlay table's entry 6.
  CHECK(VS::Render::FrameScratchpad().primitive_cursor ==
        live.storage.data() + 38);
  CHECK(nextPrim(&live.ordering[8]) == live.storage.data() + 32);
  CHECK(nextPrim(live.storage.data()) == &live.ordering[7]);
  CHECK(live.storage[1] == 0x60800000);
}

TEST_CASE("Live GIM images release their pages to retire", "[render-gim]") {
  const LiveGimFixture live;
  QueueNativeImage();
  FinishNativeImage();
  Render::ReleaseLiveGimImages();
  CHECK_FALSE(Render::LiveGimImagesPresent());
  CHECK(Render::LiveTexturePages()[25].state ==
        Render::TexturePageState::kRetiring);
}

TEST_CASE("Forgetting a live GIM image retires its texture pages",
          "[render-gim]") {
  const LiveGimFixture live;
  QueueNativeImage();
  FinishNativeImage();
  REQUIRE(Render::LiveTexturePages()[25].state ==
          Render::TexturePageState::kOwned);

  Render::ForgetLiveGimImages();
  CHECK_FALSE(Render::LiveGimImagesPresent());
  CHECK(Render::LiveTexturePages()[25].state ==
        Render::TexturePageState::kRetiring);
}
}  // namespace
