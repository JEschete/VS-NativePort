#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <utility>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/ModuleData.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomEffects.hpp"
#include "Field/LoadedRoom.hpp"
#include "Field/RoomLighting.hpp"
#include "Field/RoomLightingLive.hpp"
#include "Render/Palette.hpp"
#include "Render/RoomLighting.hpp"
#include "TestSupport/RoomInstances.hpp"

namespace {
using VS::Content::RoomLighting;
using VS::Content::RoomLightingRgb;
using VS::Content::RoomLightingTriangle;
using VS::Render::RoomLightColor;
using VS::Render::RoomLightLayer;
using VS::Render::RoomLightPoint;
using VS::Render::RoomLightRgb;
using VS::Render::RoomLightTriangle;
using VS::test_support::ScopedRoomInstance;

RoomLightTriangle PrimaryTriangle() {
  return {
      {0, 0},
      {128, 128},
      {RoomLightPoint{0, 0}, RoomLightPoint{0, 128}, RoomLightPoint{128, 0}},
      {0x0000FF, 0xFF0000, 0x00FF00}};
}

std::int32_t ReferenceArea(RoomLightPoint first, RoomLightPoint second,
                           RoomLightPoint third) {
  const std::int64_t expanded =
      std::int64_t{first.x} * second.z + std::int64_t{second.x} * third.z +
      std::int64_t{third.x} * first.z - std::int64_t{first.x} * third.z -
      std::int64_t{second.x} * first.z - std::int64_t{third.x} * second.z;
  return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(expanded));
}

std::optional<RoomLightRgb> OriginalColor(RoomLightPoint point,
                                          const RoomLightTriangle& triangle) {
  const auto& c = triangle.corners;
  const auto area = ReferenceArea(c[0], c[2], c[1]);
  const auto first = ReferenceArea(point, c[2], c[1]);
  const auto second = ReferenceArea(point, c[1], c[0]);
  const auto third = std::bit_cast<std::int32_t>(
      static_cast<std::uint32_t>(area) - static_cast<std::uint32_t>(first) -
      static_cast<std::uint32_t>(second));
  if (area <= 0 || first < 0 || second < 0 || third < 0) return std::nullopt;
  std::array<std::uint8_t, 3> bytes{};
  for (std::size_t channel = 0; channel < 3; ++channel) {
    const auto shift = channel * 8;
    const std::uint64_t expanded =
        std::uint64_t{(triangle.colors[0] >> shift) & 255} *
            static_cast<std::uint32_t>(first) +
        std::uint64_t{(triangle.colors[2] >> shift) & 255} *
            static_cast<std::uint32_t>(second) +
        std::uint64_t{(triangle.colors[1] >> shift) & 255} *
            static_cast<std::uint32_t>(third);
    auto quotient =
        static_cast<std::uint32_t>(expanded) / static_cast<std::uint32_t>(area);
    if ((quotient & 0x80000000u) != 0) quotient = 0;
    bytes[channel] = static_cast<std::uint8_t>(quotient > 255 ? 255 : quotient);
  }
  return RoomLightRgb{bytes[0], bytes[1], bytes[2]};
}

std::uint32_t NextWord(std::uint32_t& state) {
  state = state * 1664525u + 1013904223u;
  return state;
}

constexpr RoomLightingRgb kRed{255, 0, 0};
constexpr RoomLightingRgb kGreen{0, 255, 0};
constexpr RoomLightingRgb kBlue{0, 0, 255};
constexpr RoomLightingRgb kFlat{64, 96, 128};
constexpr RoomLightColor kNeutral{128, 128, 128, 0};

// PrimaryTriangle's corners with authored colours.
RoomLightingTriangle AuthoredTriangle(RoomLightingRgb first,
                                      RoomLightingRgb second,
                                      RoomLightingRgb third) {
  return {.corners = {{{0, 0}, {0, 128}, {128, 0}}},
          .colors = {{first, second, third}}};
}

// A floor of PrimaryTriangle's colours, a ceiling of kFlat and the fallback
// (0x11, 0x22, 0x33) with code 0x44.
RoomLighting TwoLayerLighting() {
  return {.fallback = {.rgb = {0x11, 0x22, 0x33}, .code = 0x44},
          .floor = {AuthoredTriangle(kRed, kBlue, kGreen)},
          .ceiling = {AuthoredTriangle(kFlat, kFlat, kFlat)}};
}

VS::Content::RoomDefinition LitRoom(RoomLighting lighting) {
  VS::Content::RoomDefinition room;
  room.effects.lighting = std::move(lighting);
  return room;
}

bool SameColor(const VS::Render::ColorCode& color, RoomLightColor expected) {
  return color.red == expected.red && color.green == expected.green &&
         color.blue == expected.blue && color.code == expected.code;
}
}  // namespace

TEST_CASE("Typed room lighting samples the first triangle holding the point",
          "[render][room-lighting]") {
  RoomLighting lighting = TwoLayerLighting();
  lighting.floor.push_back(AuthoredTriangle(kFlat, kFlat, kFlat));
  const RoomLightColor current{9, 9, 9, 0x5A};
  const auto sample = [&lighting, current](RoomLightPoint point) {
    return VS::Field::SampleRoomLighting(lighting, point,
                                         RoomLightLayer::kFloor, current);
  };
  CHECK(sample({32, 32}) == RoomLightColor{127, 63, 63, 0x5A});
  CHECK(sample({64, 64}) == RoomLightColor{0, 127, 127, 0x5A});
  CHECK(sample({-1, 0}) == RoomLightColor{0x11, 0x22, 0x33, 0x44});
  CHECK(sample({80, 80}) == RoomLightColor{0x11, 0x22, 0x33, 0x44});
  lighting.ceiling.clear();
  CHECK(VS::Field::SampleRoomLighting(lighting, {32, 32},
                                      RoomLightLayer::kCeiling, current) ==
        RoomLightColor{0x11, 0x22, 0x33, 0x44});
  CHECK(VS::Render::UnpackRoomLightPoint(0x8001FFFFu) ==
        RoomLightPoint{-1, -32767});
}

TEST_CASE("Room lighting rejects the original signed32 area overflow",
          "[render][room-lighting]") {
  constexpr RoomLightingRgb kGrey{0x55, 0x66, 0x77};
  const ScopedRoomInstance room(LitRoom(
      {.fallback = {.rgb = {0x11, 0x22, 0x33}, .code = 0},
       .floor =
           {{.corners = {{{-32768, -32768}, {-32768, 32767}, {32767, -32768}}},
             .colors = {{kGrey, kGrey, kGrey}}}},
       .ceiling = {}}));
  VS::Render::ColorCode color{0, 0, 0, 0x5A};
  // Original NCLIP MAC0: 65535 * 65535 wraps to signed -131071.
  VS::Field::SampleLiveRoomLighting(-1, 0, &color);
  CHECK(SameColor(color, {0x11, 0x22, 0x33, 0}));
}

TEST_CASE("Room light triangles interpolate corners and inclusive edges",
          "[render][room-lighting]") {
  const auto sample = GENERATE(
      std::array{0, 0, 255, 0, 0}, std::array{0, 128, 0, 0, 255},
      std::array{128, 0, 0, 255, 0}, std::array{64, 0, 127, 127, 0},
      std::array{32, 32, 127, 63, 63}, std::array{64, 64, 0, 127, 127});
  const auto triangle = PrimaryTriangle();
  const auto rgb = VS::Render::InterpolateRoomLightTriangle(
      {static_cast<std::int16_t>(sample[0]),
       static_cast<std::int16_t>(sample[1])},
      triangle);
  REQUIRE(rgb.has_value());
  CHECK(*rgb == RoomLightRgb{static_cast<std::uint8_t>(sample[2]),
                             static_cast<std::uint8_t>(sample[3]),
                             static_cast<std::uint8_t>(sample[4])});
  CHECK(triangle == PrimaryTriangle());
}

TEST_CASE("Rejected room light triangles yield no colour",
          "[render][room-lighting]") {
  const auto point = GENERATE(std::array{-1, 0}, std::array{0, -1},
                              std::array{129, 0}, std::array{80, 80});
  auto triangle = PrimaryTriangle();
  CHECK_FALSE(VS::Render::InterpolateRoomLightTriangle(
      {static_cast<std::int16_t>(point[0]),
       static_cast<std::int16_t>(point[1])},
      triangle));
  std::swap(triangle.corners[1], triangle.corners[2]);
  CHECK_FALSE(VS::Render::InterpolateRoomLightTriangle({0, 0}, triangle));
  triangle.corners[1] = {64, 0};
  triangle.corners[2] = {128, 0};
  CHECK_FALSE(VS::Render::InterpolateRoomLightTriangle({0, 0}, triangle));
}

TEST_CASE("Room light color weights retain the original unsigned32 overflow",
          "[render][room-lighting]") {
  const RoomLightTriangle triangle{
      {-16000, -16000},
      {16000, 16000},
      {RoomLightPoint{-16000, -16000}, RoomLightPoint{-16000, 16000},
       RoomLightPoint{16000, -16000}},
      {0xFFFFFF, 0xFFFFFF, 0xFFFFFF}};
  CHECK(VS::Render::InterpolateRoomLightTriangle({-1, -1}, triangle) ==
        RoomLightRgb{3, 3, 3});
}

TEST_CASE(
    "Room light interpolation matches original widths across signed16 input",
    "[render][room-lighting]") {
  std::uint32_t random = 0x1932ACB1;
  unsigned accepted = 0;
  unsigned rejected = 0;
  for (int iteration = 0; iteration < 4096; ++iteration) {
    RoomLightTriangle triangle{};
    for (auto& corner : triangle.corners) {
      corner.x = std::bit_cast<std::int16_t>(
          static_cast<std::uint16_t>(NextWord(random) >> 16));
      corner.z = std::bit_cast<std::int16_t>(
          static_cast<std::uint16_t>(NextWord(random) >> 16));
    }
    for (auto& color : triangle.colors) color = NextWord(random);
    const auto point = VS::Render::UnpackRoomLightPoint(NextWord(random));
    const auto expected = OriginalColor(point, triangle);
    expected ? ++accepted : ++rejected;
    REQUIRE(VS::Render::InterpolateRoomLightTriangle(point, triangle) ==
            expected);
  }
  CHECK(accepted > 128);
  CHECK(rejected > 128);
}

TEST_CASE("Room lighting keeps the code byte only for interpolated samples",
          "[render][room-lighting]") {
  const RoomLighting lighting = TwoLayerLighting();
  const RoomLightColor current{9, 9, 9, 0x5A};
  CHECK(VS::Field::SampleRoomLighting(lighting, {32, 32},
                                      RoomLightLayer::kFloor, current) ==
        RoomLightColor{127, 63, 63, 0x5A});
  CHECK(VS::Field::SampleRoomLighting(lighting, {32, 32},
                                      RoomLightLayer::kCeiling, current) ==
        RoomLightColor{64, 96, 128, 0x5A});
  CHECK(VS::Field::SampleRoomLighting(lighting, {200, 200},
                                      RoomLightLayer::kFloor, current) ==
        RoomLightColor{0x11, 0x22, 0x33, 0x44});
  CHECK(VS::Field::SampleRoomLighting(
            std::nullopt, {0, 0}, RoomLightLayer::kFloor, current) == kNeutral);
}

TEST_CASE("Live room lighting ignores unloaded rooms and null colours",
          "[render][room-lighting]") {
  VS::Render::ColorCode color{0, 0, 0, 0xA5};
  {
    const ScopedRoomInstance room(LitRoom(TwoLayerLighting()));
    VS::Field::SampleLiveRoomLighting((32 << 16) | 32, 0, nullptr);
    VS::Field::SampleLiveRoomLighting((32 << 16) | 32, 0, &color);
    CHECK(SameColor(color, {127, 63, 63, 0xA5}));
  }
  REQUIRE(VS::Field::CurrentRoomInstance() == nullptr);
  VS::Field::SampleLiveRoomLighting((32 << 16) | 32, 0, &color);
  CHECK(SameColor(color, kNeutral));
  color.code = 0xA5;
  const ScopedRoomInstance unlit;
  VS::Field::SampleLiveRoomLighting((32 << 16) | 32, 0, &color);
  CHECK(SameColor(color, kNeutral));
}

TEST_CASE("Live room lighting samples a named layer as the original index",
          "[render][room-lighting]") {
  const ScopedRoomInstance room(LitRoom(TwoLayerLighting()));
  constexpr std::uint32_t kPacked = (32U << 16) | 32U;
  VS::Render::ColorCode floor{9, 9, 9, 0x5A};
  VS::Field::SampleLiveRoomLighting(kPacked, RoomLightLayer::kFloor, &floor);
  CHECK(SameColor(floor, {127, 63, 63, 0x5A}));
  VS::Render::ColorCode floor_index{9, 9, 9, 0x5A};
  VS::Field::SampleLiveRoomLighting(static_cast<int>(kPacked), 0, &floor_index);
  CHECK(std::memcmp(&floor, &floor_index, sizeof floor) == 0);

  VS::Render::ColorCode ceiling_color{9, 9, 9, 0x5A};
  VS::Field::SampleLiveRoomLighting(kPacked, RoomLightLayer::kCeiling,
                                    &ceiling_color);
  CHECK(SameColor(ceiling_color, {64, 96, 128, 0x5A}));
  VS::Render::ColorCode ceiling_index{9, 9, 9, 0x5A};
  VS::Field::SampleLiveRoomLighting(static_cast<int>(kPacked), 1,
                                    &ceiling_index);
  CHECK(std::memcmp(&ceiling_color, &ceiling_index, sizeof ceiling_color) == 0);
  VS::Field::SampleLiveRoomLighting(kPacked, RoomLightLayer::kFloor, nullptr);
}

TEST_CASE("Original room light entries have no module address",
          "[render][room-lighting]") {
  const auto symbols = VS::Content::ModuleSymbols();
  CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                          0x80098B38u) == nullptr);
  CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                          0x80098C3Cu) == nullptr);
  // The retired ground colour wrapper (146C.c:16465 func_8008C458).
  CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                          0x8008C458u) == nullptr);
}
