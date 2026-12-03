#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Ending/EndingLive.hpp"
#include "Legacy/Psx.hpp"
#include "Render/Frame.hpp"
#include "Render/Render.hpp"
#include "Render/UiPrimitives.hpp"

using VS::Legacy::ClearOTagR;
using VS::Legacy::nextPrim;
using VS::Legacy::POLY_FT4;

namespace {
struct EndingFrameFixture {
  VS::Render::FrameScratch saved_frame = VS::Render::FrameScratchpad();
  std::array<void*, 2> saved_primitives =
      std::to_array(VS::Render::legacyPrimitiveBuffers);
  std::array<void*, 2> saved_ordering =
      std::to_array(VS::Render::legacyOrderingTables);
  std::vector<std::uint32_t> packets = std::vector<std::uint32_t>(
      5 * sizeof(POLY_FT4) / sizeof(std::uint32_t) + 2, 0xDEADBEEF);
  // AllocateRenderBuffers' 0x2088-byte ordering table.
  std::array<std::uint32_t, 0x822> ordering{};

  EndingFrameFixture() {
    ClearOTagR(ordering.data(), static_cast<int>(ordering.size()));
    std::ranges::fill(VS::Render::legacyPrimitiveBuffers, packets.data());
    std::ranges::fill(VS::Render::legacyOrderingTables, ordering.data());
    VS::Render::FrameScratchpad().primitive_cursor = packets.data() + 1;
    VS::Render::FrameScratchpad().ordering_table = ordering.data();
  }
  ~EndingFrameFixture() {
    VS::Render::FrameScratchpad() = saved_frame;
    std::ranges::copy(saved_primitives, VS::Render::legacyPrimitiveBuffers);
    std::ranges::copy(saved_ordering, VS::Render::legacyOrderingTables);
  }
};

void CheckRankStrip(const POLY_FT4& strip, int index, int brightness,
                    void* previous) {
  CHECK(strip.x0 == index * 64);
  CHECK(strip.x1 == (index + 1) * 64);
  CHECK(strip.y0 == 8);
  CHECK(strip.y2 == 232);
  CHECK(strip.r0 == brightness);
  CHECK(nextPrim(&strip) == previous);
}
}  // namespace

TEST_CASE("Clear results retain five strips in the native penultimate bucket",
          "[ending][render][ending-results]") {
  const int fade = GENERATE(1, 32, 64, 100);
  EndingFrameFixture fixture;
  const auto original_ordering = fixture.ordering;
  auto* strips = reinterpret_cast<POLY_FT4*>(fixture.packets.data() + 1);
  void* previous = nextPrim(&fixture.ordering[0x7FE]);
  VS::Ending::LiveDrawRankBackground(fade);
  CHECK(fixture.packets.front() == 0xDEADBEEF);
  CHECK(fixture.packets.back() == 0xDEADBEEF);
  CHECK(VS::Render::FrameScratchpad().primitive_cursor == strips + 5);
  CHECK(nextPrim(&fixture.ordering[0x7FE]) == strips + 4);
  for (int index = 0; index < 5; ++index) {
    CheckRankStrip(strips[index], index, std::clamp(fade, 0, 64) * 2,
                   index == 0 ? previous : &strips[index - 1]);
  }
  for (std::size_t index = 0; index < fixture.ordering.size(); ++index) {
    if (index != 0x7FE) {
      CHECK(fixture.ordering[index] == original_ordering[index]);
    }
  }
}

TEST_CASE(
    "Invisible clear-results backgrounds leave the native frame untouched",
    "[ending][render][ending-results]") {
  const int fade = GENERATE(-1, 0);
  EndingFrameFixture fixture;
  const auto original_ordering = fixture.ordering;
  const void* original_cursor = VS::Render::FrameScratchpad().primitive_cursor;
  VS::Ending::LiveDrawRankBackground(fade);
  CHECK(fixture.packets.front() == 0xDEADBEEF);
  CHECK(fixture.packets.back() == 0xDEADBEEF);
  CHECK(VS::Render::FrameScratchpad().primitive_cursor == original_cursor);
  CHECK(fixture.ordering == original_ordering);
}
