#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include "Menu/Results/CubePuzzleTextLive.hpp"
#include "Menu/Results/Results.hpp"
#include "Menu/Results/TimeAttackRatingLive.hpp"
#include "Render/TextureRegionDrawLive.hpp"
#include "TestSupport/TimeAttackDrawRecorder.hpp"

using VS::Core::Math::CVECTOR;

namespace {
namespace render = VS::Render;
struct ResultsTextureFixture
    : VS::test_support::time_attack::LiveTimeAttackFixture {
  VS::Menu::Results::ResultsArtwork alternate =
      VS::test_support::time_attack::Artwork();
  std::array<render::TextureRegion, 13> ending_atlas{};
  ResultsTextureFixture() { ending_atlas[12] = {23, 45, 26, 19, 0x1D, 0x7FF4}; }
};

void CheckCount(std::size_t count) {
  const auto draws = render_tests::ListedItems();
  REQUIRE(draws.size() == count);
  for (const auto& item : draws) {
    CHECK(item.slot == 9);
    CHECK(item.polygon.corner_count == 4);
    CHECK(item.polygon.material.gouraud);
    CHECK(item.polygon.material.semi_transparent);
    CHECK(item.polygon.material.dither == true);
    REQUIRE(item.polygon.material.native_texture);
  }
}

void CheckRegionPlacement(const VS::Render::DrawPolygon& draw,
                          const VS::Render::TextureRegion& region, int x,
                          int y) {
  // Copied C uses unsigned plain char, unlike the C++ test translation unit.
  const int width = static_cast<unsigned char>(region.width);
  const int height = static_cast<unsigned char>(region.height);
  CHECK(draw.corners[0].x == x);
  CHECK(draw.corners[0].y == y);
  CHECK(draw.corners[1].x == x + width);
  CHECK(draw.corners[2].y == y + height);
}

void CheckRegion(const VS::Render::DrawPolygon& draw,
                 const VS::Render::TextureRegion& region, int x, int y,
                 bool fading) {
  CheckRegionPlacement(draw, region, x, y);
  CHECK(draw.corners[0].u == static_cast<unsigned char>(region.u));
  CHECK(draw.corners[0].v == static_cast<unsigned char>(region.v));
  CHECK(draw.corners[1].u ==
        static_cast<unsigned char>(region.u + region.width));
  CHECK(draw.corners[2].v ==
        static_cast<unsigned char>(region.v + region.height));
  const auto& material = draw.material.native_texture;
  if (!material) FAIL("Missing region material");
  CHECK(material->blend ==
        (fading ? render::BlendMode::kAdd : render::BlendMode::kAverage));
  CHECK(material->palette_row == region.clut - 0x7FF0U + (fading ? 1U : 0U));
  CHECK_FALSE(draw.material.raw_texture);
}
}  // namespace

namespace {
const render::NativeTextureMaterial& Binding(
    const render_tests::ListedItem& item) {
  const auto& binding = item.polygon.material.native_texture;
  if (!binding) FAIL("Missing region material");
  return *binding;
}
}  // namespace

TEST_CASE("Cube results draw both food-chain pieces and every rank from MENUF",
          "[menu][render][results-texture]") {
  const int fade = GENERATE(1, 7, 8, 9, 10, 11, 12, 13, 14, 64);
  const int rank = GENERATE(Catch::Generators::range(0, 16));
  ResultsTextureFixture fixture;
  VS::Menu::Results::LiveDrawFoodChain(160, 80, fade);
  VS::Menu::Results::LiveDrawCubePuzzleRank(160, 120, fade, rank);
  CheckCount(3);

  const auto draws = fixture.Frame();
  const auto& left = VS::Menu::Results::kDisMap[105];
  const auto& right = VS::Menu::Results::kDisMap[106];
  const auto& label = VS::Menu::Results::kDisMap[107 + rank];
  const int left_width = static_cast<unsigned char>(left.width);
  const int left_x = 160 - ((left_width + right.width) >> 1);
  CheckRegion(draws[0].polygon, left, left_x, 80, fade < 10);
  CheckRegion(draws[1].polygon, right, left_x + left_width, 80, fade < 10);
  CheckRegion(draws[2].polygon, label,
              160 - (static_cast<unsigned char>(label.width) >> 1), 120,
              fade < 10);
  CHECK(Binding(draws[0]).texture == fixture.art.sheets.at(0));
  CHECK(Binding(draws[1]).texture == fixture.art.sheets.at(0));
  CHECK(Binding(draws[2]).texture == fixture.art.sheets.at(1));
  CHECK(label.clut == 0x7FF8);
  CHECK(left_width == 170);
  CHECK(right.width == 116);
}

TEST_CASE("Hidden cube results emit no textures",
          "[menu][render][results-texture]") {
  const int fade = GENERATE(-1, 0);
  ResultsTextureFixture fixture;
  VS::Menu::Results::LiveDrawFoodChain(160, 80, fade);
  VS::Menu::Results::LiveDrawCubePuzzleRank(160, 120, fade, 0);
  CheckCount(0);
}

namespace {
void CheckFadedDraw(const VS::Render::DrawPolygon& draw,
                    const std::array<CVECTOR, 2>& colors, int fade,
                    bool flash) {
  const auto expected_component = [fade, flash](int value) {
    if (fade < 8) return value * fade / 8;
    if (flash && fade == 8) return 192;
    if (flash && fade == 9) return 224;
    if (flash && fade < 14) {
      return (value * (fade - 10) + (14 - fade) * 192) / 4;
    }
    return value;
  };
  CHECK(draw.corners[0].red == expected_component(colors[0].r));
  CHECK(draw.corners[0].green == expected_component(colors[0].g));
  CHECK(draw.corners[0].blue == expected_component(colors[0].b));
  CHECK(draw.corners[1].red == expected_component(colors[1].r));
  CHECK(draw.corners[1].green == expected_component(colors[1].g));
  CHECK(draw.corners[1].blue == expected_component(colors[1].b));
}

void CheckGradientCorners(const VS::Render::DrawPolygon& draw) {
  CHECK(draw.corners[2].red == draw.corners[0].red);
  CHECK(draw.corners[2].green == draw.corners[0].green);
  CHECK(draw.corners[2].blue == draw.corners[0].blue);
  CHECK(draw.corners[3].red == draw.corners[1].red);
  CHECK(draw.corners[3].green == draw.corners[1].green);
  CHECK(draw.corners[3].blue == draw.corners[1].blue);
}
}  // namespace

TEST_CASE("Shared tint and flash fades retain each explicitly selected atlas",
          "[menu][ending][render][results-texture]") {
  const int fade = GENERATE(0, 1, 7, 8, 9, 10, 11, 12, 13, 14, 64);
  const bool flash = GENERATE(false, true);
  ResultsTextureFixture fixture;
  std::array<CVECTOR, 2> colors{{{128, 96, 64, 0}, {200, 180, 160, 0}}};
  colors[0].cd = static_cast<std::uint8_t>(fade);
  auto draw = flash ? VS::Render::DrawLiveTextureFlashFade
                    : VS::Render::DrawLiveTextureTintFade;
  draw(VS::Menu::Results::kDisMap, 10, 20, 12, colors);
  {
    const render::ScopedRegionImages alternate(fixture.alternate);
    draw(fixture.ending_atlas, 30, 40, 12, colors);
  }
  draw(VS::Menu::Results::kDisMap, 50, 60, 12, colors);
  CheckCount(fade == 0 ? 0 : 3);
  if (fade == 0) return;

  const bool fading = fade < (flash ? 10 : 8);
  const auto draws = fixture.Frame();
  CHECK(Binding(draws[0]).texture == fixture.art.sheets.front());
  CHECK(Binding(draws[1]).texture == fixture.alternate.sheets.front());
  CHECK(Binding(draws[2]).texture == fixture.art.sheets.front());
  CheckRegion(draws[0].polygon, VS::Menu::Results::kDisMap[12], 10, 20, fading);
  CheckRegion(draws[1].polygon, fixture.ending_atlas[12], 30, 40, fading);
  CheckRegion(draws[2].polygon, VS::Menu::Results::kDisMap[12], 50, 60, fading);
  for (int index = 0; index < 3; ++index) {
    CheckFadedDraw(draws[index].polygon, colors, fade, flash);
    CheckGradientCorners(draws[index].polygon);
  }
}

namespace {
void CheckWipeStripGeometry(const VS::Render::DrawPolygon& draw,
                            const VS::Render::TextureRegion& region, int offset,
                            int width) {
  CHECK(draw.corners[0].x == 10 + offset);
  CHECK(draw.corners[1].x == 10 + offset + width);
  CHECK(draw.corners[0].y == 20);
  CHECK(draw.corners[2].y == 20 + region.height);
  CHECK(draw.corners[0].u == static_cast<unsigned char>(region.u + offset));
  CHECK(draw.corners[1].u ==
        static_cast<unsigned char>(region.u + offset + width));
}

void CheckWipeStripFade(const VS::Render::DrawPolygon& draw,
                        const VS::Render::TextureRegion& region, int offset,
                        int width) {
  CHECK(draw.corners[0].v == static_cast<unsigned char>(region.v));
  if (!draw.material.native_texture) FAIL("Missing wipe material");
  CHECK(draw.material.native_texture->palette_row == region.clut - 0x7FF0U + 1);
  CHECK(draw.material.native_texture->blend == render::BlendMode::kAdd);
  CHECK(draw.corners[0].red == 128 * std::clamp(8 - offset, 0, 64) / 64);
  CHECK(draw.corners[1].red ==
        128 * std::clamp(8 - offset - width, 0, 64) / 64);
}
}  // namespace

TEST_CASE("Time-attack rating wipes use MENUF for full and partial strips",
          "[menu][render][results-texture]") {
  const int rating = GENERATE(Catch::Generators::range(0, 5));
  const int fade = GENERATE(1, 64);
  constexpr std::array kTimes{0, 7680, 65536, 73216, 131072};
  ResultsTextureFixture fixture;
  VS::Menu::Results::LiveDrawTimeAttackRatingWipeWith(10, 20, fade,
                                                      kTimes[rating]);
  const auto& region = VS::Menu::Results::kDisMap[78 + rating];
  const int count = fade == 64 ? 1 : (region.width + 11) / 12;
  CheckCount(count);
  const auto draws = fixture.Frame();
  if (fade == 64) {
    CheckRegion(draws[0].polygon, region, 10, 20, false);
    return;
  }

  for (int index = 0; index < count; ++index) {
    const auto& draw = draws[index].polygon;
    const int offset = index * 12;
    const int width = std::min(12, region.width - offset);
    CheckWipeStripGeometry(draw, region, offset, width);
    CheckWipeStripFade(draw, region, offset, width);
  }
}

namespace {
void CheckPartialWipe(std::span<const render_tests::ListedItem> ending) {
  REQUIRE(ending.size() == 3);
  const auto& first = ending[0].polygon;
  CHECK(first.corners[0].u == 23);
  CHECK(first.corners[0].v == 45);
  CHECK(Binding(ending[0]).palette_row == 5);
  CHECK(Binding(ending[0]).blend == render::BlendMode::kAdd);
  CHECK(ending[2].polygon.corners[1].x == 36);
  CHECK(ending[2].polygon.corners[1].u == 49);
}
}  // namespace

TEST_CASE(
    "Wipes preserve ENDING selection after MENUF and skip unreached edges",
    "[menu][ending][render][results-texture]") {
  const int edge = GENERATE(10, 18, 600);
  ResultsTextureFixture fixture;
  std::array<CVECTOR, 2> colors{{{128, 96, 64, 0}, {200, 180, 160, 0}}};
  VS::Render::DrawLiveTextureWipe(VS::Menu::Results::kDisMap, 10, 20, 12,
                                  colors, edge);
  const auto start = render::FieldDrawCount();
  const render::ScopedRegionImages alternate(fixture.alternate);
  VS::Render::DrawLiveTextureWipe(fixture.ending_atlas, 10, 20, 12, colors,
                                  edge);
  const auto draws = fixture.Frame();
  const auto ending = std::span(draws).subspan(start);
  for (const auto& item : ending) {
    CHECK(Binding(item).texture == fixture.alternate.sheets.front());
  }
  if (edge == 10) {
    CheckCount(0);
  } else if (edge == 600) {
    CheckCount(2);
    REQUIRE(ending.size() == 1);
    CheckRegion(ending[0].polygon, fixture.ending_atlas[12], 10, 20, false);
  } else {
    CheckCount(
        (static_cast<unsigned char>(VS::Menu::Results::kDisMap[12].width) +
         11) /
            12 +
        3);
    CheckPartialWipe(ending);
  }
}
