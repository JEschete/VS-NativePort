#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "CombatLab/Canvas.hpp"
#include "Content/NativeImage.hpp"

namespace {
using VS::combat_lab::Canvas;
constexpr int kGlyphIndex = 'A' - ' ';

VS::Content::CompactFontAsset FontData() {
  VS::Content::CompactFontAsset asset;
  auto& image = asset.atlas;
  image.depth = VS::Content::ImageDepth::kIndexed4;
  image.width = 256;
  image.height = 96;
  image.indices.resize(image.width * image.height);
  for (std::size_t row = 76; row < 86; ++row) {
    for (std::uint8_t column = 0; column < 4; ++column) {
      image.indices.at(row * image.width + column) = column;
    }
  }
  image.palettes = {{0, 0x8000, 0x4210, 0x7FFF}};
  image.palettes.front().resize(16);
  asset.metrics.glyphs.at(kGlyphIndex) = {0, 76, 4, 10, 4, true};
  return asset;
}
}  // namespace

TEST_CASE("Combat Lab font retains transparent, black and shaded texels",
          "[combat-lab][render][font]") {
  Canvas canvas(FontData());
  canvas.Clear();
  const auto background = canvas.Pixels()[20 * Canvas::kWidth + 20];
  canvas.Text(20, 20, "A", 0xFFFFFFFF);
  for (std::ptrdiff_t row = 20; row < 30; ++row) {
    const auto* pixels = canvas.Pixels() + row * Canvas::kWidth + 20;
    CHECK(pixels[0] == background);
    CHECK(pixels[1] == 0xFF000000);
    CHECK(pixels[2] == 0xFF838383);
    CHECK(pixels[3] == 0xFFFFFFFF);
    CHECK(pixels[4] == background);
  }
}

TEST_CASE("Combat Lab font tests transparency after palette lookup",
          "[combat-lab][render][font]") {
  auto font = FontData();
  font.atlas.palettes.front().front() = 0x7FFF;
  font.atlas.palettes.front().at(3) = 0;
  Canvas canvas(font);
  canvas.Clear();
  const auto background = canvas.Pixels()[20 * Canvas::kWidth + 20];
  canvas.Text(20, 20, "A", 0xFF804020);
  const auto* pixels =
      canvas.Pixels() + std::ptrdiff_t{20} * Canvas::kWidth + 20;
  CHECK(pixels[0] == 0xFF804020);
  CHECK(pixels[1] == 0xFF000000);
  CHECK(pixels[2] == 0xFF422110);
  CHECK(pixels[3] == background);
}

TEST_CASE("Combat Lab glyphs clip without wrapping across canvas edges",
          "[combat-lab][render][font]") {
  Canvas canvas(FontData());
  canvas.Clear();
  const auto background = canvas.Pixels()[0];
  canvas.Text(-2, -9, "A", 0xFFFFFFFF);
  CHECK(canvas.Pixels()[0] == 0xFF838383);
  CHECK(canvas.Pixels()[1] == 0xFFFFFFFF);
  CHECK(canvas.Pixels()[2] == background);
  canvas.Text(Canvas::kWidth - 3, Canvas::kHeight - 1, "A", 0xFFFFFFFF);
  CHECK(canvas.Pixels()[Canvas::kWidth * Canvas::kHeight - 1] == 0xFF838383);
  CHECK(canvas.Pixels()[Canvas::kWidth] == background);
}

TEST_CASE("Combat Lab rejects truncated or invalid font assets",
          "[combat-lab][render][font]") {
  auto font = FontData();
  auto& image = font.atlas;
  SECTION("invalid glyph") { font.metrics.glyphs.at(kGlyphIndex).x = -1; }
  SECTION("image") { image.indices.pop_back(); }
  SECTION("palette") { image.palettes.front().pop_back(); }
  SECTION("unbound index") { image.indices.back() = 16; }
  SECTION("absent palette") { image.palettes.clear(); }
  SECTION("wrong depth") { image.depth = VS::Content::ImageDepth::kIndexed8; }
  SECTION("undersized font page") {
    --image.height;
    image.indices.resize(image.width * image.height);
  }
  CHECK_THROWS_AS(Canvas{font}, std::runtime_error);
}

TEST_CASE("Combat Lab uses authored advances and baseline star rows",
          "[combat-lab][render][font][compact-font]") {
  auto font = FontData();
  auto& glyphs = font.metrics.glyphs;
  glyphs.at(kGlyphIndex).advance = 20;
  glyphs.at('*' - ' ') = {0, 75, 4, 11, 8, true};
  glyphs.at('?' - ' ') = {0, 76, 4, 10, 4, true};
  glyphs.at('B' - ' ') = {0, 76, 4, 10, 6, false};
  font.metrics.trims.front() = 3;
  Canvas canvas(font);
  canvas.Clear();
  const auto background = canvas.Pixels()[0];
  canvas.Text(0, 0, "aA#*B~", 0xFFFFFFFF);
  CHECK(canvas.Pixels()[3] == 0xFFFFFFFF);
  CHECK(canvas.Pixels()[20] == background);
  CHECK(canvas.Pixels()[23] == 0xFFFFFFFF);
  CHECK(canvas.Pixels()[47] == 0xFFFFFFFF);
  CHECK(canvas.Pixels()[55] == background);
  CHECK(canvas.Pixels()[61] == 0xFFFFFFFF);
}

TEST_CASE("Combat Lab inspection images scale and clip at canvas boundaries",
          "[combat-lab][character-inspection]") {
  Canvas canvas(FontData());
  canvas.Clear();
  const std::array<std::uint32_t, 4> pixels{1, 2, 3, 4};
  canvas.Image(pixels, 2, 2, {.x = -1, .y = -1, .width = 4, .height = 4});
  CHECK(canvas.Pixels()[0] == 1);
  CHECK(canvas.Pixels()[1] == 2);
  CHECK(canvas.Pixels()[Canvas::kWidth] == 3);
  CHECK(canvas.Pixels()[Canvas::kWidth + 1] == 4);
  CHECK_THROWS_AS(canvas.Image(pixels, 0, 2, {.width = 4, .height = 4}),
                  std::invalid_argument);
}
