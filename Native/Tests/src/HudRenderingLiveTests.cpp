#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <span>

#include <catch2/catch_test_macros.hpp>

#include "Battle/HudRenderingLive.hpp"
#include "Battle/HudRenderingLiveFixture.hpp"
#include "Render/Sprites.hpp"
#include "Render/UiPackets.hpp"

namespace {
namespace b = VS::Battle;
namespace f = hud_rendering_fixture;
namespace r = VS::Render;

const r::NativeTextureMaterial& Texture(const render_tests::ListedItem& item) {
  if (!item.polygon.material.native_texture) FAIL("missing HUD texture");
  return *item.polygon.material.native_texture;
}
}  // namespace

TEST_CASE("F01354 Live uses native gauge, numeric and label layers",
          "[hud-rendering-live][F01354]") {
  f::LiveFrame frame;
  b::DrawLiveHudStatGauge(0, 7, 10);
  const auto draws = render_tests::ListedItems();
  REQUIRE(draws.size() == 7);
  CHECK(draws[1].polygon.corners[0] == r::DrawCorner{10, 18, 0, 40, 64});
  CHECK(draws[2].polygon.corners[0] ==
        r::DrawCorner{66, 10, 128, 128, 128, 0, 0});
  CHECK(draws[2].slot == 14);
  const auto& separator = draws[4].polygon.corners[0];
  const std::array uv{separator.u, separator.v};
  CHECK(uv == std::array<std::uint16_t, 2>{32, 11});
  CHECK(draws.back().polygon.corners[3] ==
        r::DrawCorner{264, 19, 128, 128, 128, 479, 9});
  CHECK(Texture(draws.back()).palette_row == 14);
  CHECK(draws.back().slot == 15);
  CHECK(frame.UsedWords() == 0);
}

TEST_CASE("F01354 Live zero maximum needs no render target",
          "[hud-rendering-live][F01354]") {
  f::LiveFrame frame;
  frame.Disconnect();
  b::DrawLiveHudStatGauge(3, -1, 0);
  CHECK(frame.UsedWords() == 0);
  CHECK(frame.ordering[1] == f::kEndLink);
  CHECK(VS::Battle::hudGaugeLabelTexU[3] == static_cast<char>(0xE1));
}

TEST_CASE("F01354 Live fixed-point risk rounds only its numeric presentation",
          "[hud-rendering-live][F01354]") {
  f::LiveFrame frame;
  b::DrawLiveHudStatGauge(3, 257, 25600);
  const auto draws = render_tests::ListedItems();
  REQUIRE(draws.size() == 4);
  CHECK(draws[0].polygon.corners[1].x - draws[0].polygon.corners[0].x == 1);
  CHECK(draws[2].polygon.corners[0] ==
        r::DrawCorner{64, 21, 128, 128, 128, 80, 0});
  CHECK(Texture(draws[2]).palette_row == 12);
  CHECK(draws.back().polygon.material.semi_transparent);
  CHECK(frame.UsedWords() == 0);
}

TEST_CASE("F01355 Live emits both clipped production sprites",
          "[hud-rendering-live][F01355]") {
  f::LiveFrame frame;
  b::DrawLiveSlidingStatusIcon(16, -1, 0);
  const auto draws = render_tests::ListedItems();
  REQUIRE(draws.size() == 2);
  CHECK(draws[0].polygon.corners[0] ==
        r::DrawCorner{160, 8, 128, 128, 128, 129, 16});
  CHECK(draws[0].polygon.corners[3] ==
        r::DrawCorner{175, 24, 128, 128, 128, 144, 32});
  CHECK(Texture(draws[0]).palette_row == 29);
  CHECK(draws[1].polygon.corners[0] ==
        r::DrawCorner{167, 8, 128, 128, 128, 104, 48});
  CHECK(Texture(draws[1]).palette_row == 47);
  CHECK(draws[1].slot == 17);
  CHECK(frame.UsedWords() == 0);
}

TEST_CASE("F01355 Live skips sentinel and panel-hidden invalid icons",
          "[hud-rendering-live][F01355]") {
  f::LiveFrame frame;
  frame.Disconnect();
  b::DrawLiveSlidingStatusIcon(255, -1, -1);
  VS::Battle::hudSlideOffset = 1;
  b::DrawLiveSlidingStatusIcon(-1, -1, -1);
  CHECK(frame.UsedWords() == 0);
  CHECK(frame.ordering[3] == f::kEndLink);
}

TEST_CASE("F01360 Live binds the shortcut marker to the menu image",
          "[hud-rendering-live][F01360]") {
  f::LiveFrame frame;
  b::DrawLiveShortcutButtonMarker(-1, 0x140);
  const auto draws = render_tests::ListedItems();
  REQUIRE(draws.size() == 1);
  const auto& marker = draws.front();
  CHECK(marker.slot == f::kHudOverlayHead);
  CHECK(marker.polygon.material.semi_transparent);
  CHECK(marker.polygon.corners[0] ==
        r::DrawCorner{-1, -1, 64, 64, 64, 192, 128});
  CHECK(marker.polygon.corners[3] == r::DrawCorner{5, 5, 64, 64, 64, 198, 134});
  CHECK(Texture(marker).palette_row == 33);
  CHECK(Texture(marker).texture->Image().indices.front() == 2);
  CHECK(frame.UsedWords() == 0);
}

TEST_CASE(
    "HUD sprites retain the authored palette owner and the exclusive sheet "
    "edge",
    "[hud-rendering-live][interface-art]") {
  auto images = f::Artwork();
  auto& font = images.images.at(
      static_cast<std::size_t>(VS::Content::SystemImage::kPrimaryFont));
  font.palettes.at(14).at(1) = 0x801F;
  r::NativeRenderer renderer;
  r::FieldText field(renderer);
  field.BindInterface(images);
  const auto sprite = [&] {
    return field.Art().Sprite(
        {.palette = r::InterfacePalette::kCompact, .uv = 240},
        {.packed_size = 0x00100010});
  };
  const auto first = sprite();
  REQUIRE(first.material.native_texture);
  CHECK(first.corners[3].u == 256);
  font.palettes.at(14).at(1) = 0x83E0;
  field.BindInterface(images);
  const auto second = sprite();
  font.palettes.pop_back();
  CHECK_THROWS_AS(field.BindInterface(images), std::runtime_error);
  CHECK(sprite() == second);
  if (!first.material.native_texture || !second.material.native_texture) {
    FAIL("lost material");
  }
  CHECK(first.material.native_texture->texture->Image().palettes.at(14).at(1) ==
        0x801F);
  CHECK(second.material.native_texture->texture->Image().palettes.at(14).at(
            1) == 0x83E0);
}
