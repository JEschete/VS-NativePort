#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include <catch2/catch_test_macros.hpp>

#include "Effects/ScreenDistortion/ScreenOverlays.hpp"
#include "Effects/ScreenDistortion/ScreenOverlaysLive.hpp"
#include "Legacy/Psx.hpp"
#include "Render/Display.hpp"
#include "Render/Frame.hpp"
#include "Render/FrameDrawListProbe.hpp"
#include "Render/PolygonPackets.hpp"
#include "Render/Render.hpp"
#include "Render/UiPacketsLive.hpp"

using VS::Legacy::GpuHandle;
using VS::Legacy::kGpuLinkEnd;
using VS::Legacy::nextPrim;

namespace {
constexpr int kGuard = 0x13572468;
constexpr std::size_t kTriangleWords = 7;
constexpr std::size_t kRingWords = 10;
constexpr std::size_t kTriangleCount = 16;
constexpr std::size_t kRingCount = 64;
constexpr std::size_t kCornerWords = kTriangleCount * kTriangleWords;
constexpr std::size_t kPacketWords = kCornerWords + kRingCount * kRingWords;

struct VignetteFixture {
  VS::Render::FrameScratch* frame = &VS::Render::FrameScratchpad();
  VS::Render::FrameScratch saved = *frame;
  void* const saved_ordering =
      VS::Render::legacyOrderingTables[VS::Render::frameBuf & 1];
  void* const saved_primitives =
      VS::Render::legacyPrimitiveBuffers[VS::Render::frameBuf & 1];
  alignas(8) std::array<std::uint32_t, 8> ordering{};
  std::array<int, kPacketWords + 2> packets{};
  std::uint32_t tail = kGpuLinkEnd;

  VignetteFixture() {
    ordering.fill(static_cast<std::uint32_t>(kGuard));
    packets.fill(kGuard);
    ordering[2] = GpuHandle(&tail);
    *frame = {};
    frame->primitive_cursor = packets.data() + 1;
    frame->overlay_ordering_table = ordering.data() + 2;
    VS::Render::legacyOrderingTables[VS::Render::frameBuf & 1] =
        ordering.data();
    VS::Render::legacyPrimitiveBuffers[VS::Render::frameBuf & 1] =
        packets.data() + 1;
    REQUIRE(VS::Render::GameFrameDrawList().Open(
        ordering, {.surface = &VS::Render::GamePages()}));
  }

  ~VignetteFixture() {
    static_cast<void>(VS::Render::GameFrameDrawList().Abandon());
    *frame = saved;
    VS::Render::legacyOrderingTables[VS::Render::frameBuf & 1] = saved_ordering;
    VS::Render::legacyPrimitiveBuffers[VS::Render::frameBuf & 1] =
        saved_primitives;
  }

  int* Triangle(std::size_t index) {
    return packets.data() + 1 + index * kTriangleWords;
  }

  int* Ring(std::size_t index) {
    return packets.data() + 1 + kCornerWords + index * kRingWords;
  }

  void CheckBounds() {
    REQUIRE(ordering[3] == static_cast<std::uint32_t>(kGuard));
    CHECK(ordering[1] == static_cast<std::uint32_t>(kGuard));
    CHECK(packets.front() == kGuard);
    CHECK(packets.back() == kGuard);
    CHECK(frame->primitive_cursor == packets.data() + 1);
    CHECK(nextPrim(&ordering[2]) == &tail);
  }

  void EncodeReference() {
    VS::Render::LivePacketQueue queue(&ordering[2]);
    const auto items = render_tests::ListedItems();
    REQUIRE(items.size() == kTriangleCount + kRingCount);
    for (const auto& item : items) {
      CHECK(item.slot == 2);
      const auto& style = item.polygon.material;
      CHECK(style.solid_blend == VS::Render::BlendMode::kAdd);
      CHECK(style.dither == true);
      std::optional<VS::Render::DrawModeSetting> mode;
      if (item.polygon.corner_count == 4) {
        mode =
            VS::Render::DrawModeSetting{.page = {.word = 0x20}, .dither = true};
      }
      REQUIRE(VS::Render::QueuePolygon(queue, item.polygon, mode));
    }
    REQUIRE(frame->primitive_cursor == packets.data() + 1 + kPacketWords);
  }
};

int Ellipse(int angle, int radius) {
  return static_cast<int>(
      VS::Effects::ScreenDistortion::EllipsePoint(angle, radius));
}

}  // namespace

TEST_CASE(
    "Vignette native draws precede the overlay without changing its chain",
    "[render][effects][vignette]") {
  VignetteFixture fixture;
  VS::Effects::ScreenDistortion::DrawLiveVignette();

  fixture.CheckBounds();
  const auto items = render_tests::ListedItems();
  REQUIRE(items.size() == kRingCount + kTriangleCount);
  std::size_t remaining = items.size();
  VS::Render::GameFrameDrawList().ForEachItemBefore(
      fixture.ordering[2], {&fixture.ordering[2]},
      [&](const VS::Render::DrawPolygon& polygon, std::size_t slot,
          bool field) {
        REQUIRE(remaining != 0);
        CHECK(field);
        CHECK(slot == 2);
        --remaining;
        CHECK(polygon == items.at(remaining).polygon);
        CHECK(polygon.corner_count == (remaining < kTriangleCount ? 3 : 4));
      });
  CHECK(remaining == 0);
}

TEST_CASE("Vignette retains every original corner and elliptical ring packet",
          "[render][effects][vignette]") {
  VignetteFixture fixture;
  VS::Effects::ScreenDistortion::DrawLiveVignette();
  fixture.CheckBounds();
  fixture.EncodeReference();
  REQUIRE(fixture.ordering[3] == static_cast<std::uint32_t>(kGuard));
  constexpr std::array kCorners{0xE00140, 0xE00000, 0, 0x140};
  for (std::size_t index = 0; index < kTriangleCount; ++index) {
    const int angle = static_cast<int>((index / 4) * 16 + 6 + index % 4);
    const int* packet = fixture.Triangle(index);
    const std::array actual{packet[1], packet[2], packet[3],
                            packet[4], packet[5], packet[6]};
    const std::array expected{0x32FFFFFF, kCorners[index / 4],
                              0xA0A0A0,   Ellipse(angle + 1, 0x80),
                              0xA0A0A0,   Ellipse(angle, 0x80)};
    CHECK(actual == expected);
  }
  for (std::size_t index = 0; index < kRingCount; ++index) {
    const int angle = static_cast<int>(index);
    const int* packet = fixture.Ring(index);
    const std::array actual{packet[1], packet[2], packet[3],
                            packet[4], packet[5], packet[6],
                            packet[7], packet[8], packet[9]};
    const std::array expected{static_cast<int>(0xE1000220u), 0x3AA0A0A0,
                              Ellipse(angle + 1, 0x80),      0xA0A0A0,
                              Ellipse(angle, 0x80),          0,
                              Ellipse(angle + 1, 0x60),      0,
                              Ellipse(angle, 0x60)};
    CHECK(actual == expected);
  }
}

TEST_CASE(
    "Vignette ellipse cardinals retain original angle and radius arithmetic",
    "[render][effects][vignette]") {
  constexpr std::array kAngles{0, 16, 32, 48};
  constexpr std::array kOuter{0x00700150u, 0x00F000A0u, 0x0070FFF0u,
                              0xFFF000A0u};
  constexpr std::array kInner{0x00700124u, 0x00D000A0u, 0x0070001Cu,
                              0x001000A0u};
  for (std::size_t index = 0; index < kAngles.size(); ++index) {
    CHECK(VS::Effects::ScreenDistortion::EllipsePoint(kAngles[index], 0x80) ==
          kOuter[index]);
    CHECK(VS::Effects::ScreenDistortion::EllipsePoint(kAngles[index], 0x60) ==
          kInner[index]);
  }
}
