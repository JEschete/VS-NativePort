// Hand-maintained (tools/port/owned.csv).
#include "Render/FrameWarp.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include "Core/Log.hpp"
#include "Render/FrameWarpLive.hpp"

namespace VS::Render {
namespace {
constexpr unsigned kCommandGroupShift = 26;
constexpr unsigned kFirstDrawGroup = 8;
constexpr unsigned kEndDrawGroup = 56;
constexpr unsigned kPolygonGroups = 8;
constexpr unsigned kCoordinateBits = 16;
constexpr unsigned kTriangleVertices = 3;

ScreenVertex Position(std::uint32_t word) {
  return {.x = static_cast<std::int16_t>(static_cast<std::uint16_t>(word)),
          .y = static_cast<std::int16_t>(
              static_cast<std::uint16_t>(word >> kCoordinateBits))};
}

std::uint32_t PositionWord(ScreenVertex point) {
  return std::uint32_t{static_cast<std::uint16_t>(point.x)} |
         (std::uint32_t{static_cast<std::uint16_t>(point.y)}
          << kCoordinateBits);
}
}  // namespace

void WarpPolygon(const ScreenPointWarp& warp, DrawPolygon& polygon) {
  if (!polygon.HasValidCornerCount()) return;
  for (std::size_t i = 0; i < polygon.corner_count; ++i) {
    DrawCorner& corner = polygon.corners[i];
    const ScreenVertex warped = warp.Warp({.x = corner.x, .y = corner.y});
    corner.x = warped.x;
    corner.y = warped.y;
  }
}

void WarpPacketPolygon(const ScreenPointWarp& warp,
                       PrimitivePacketCursor& packet) {
  const std::size_t words = packet.WordCount();
  std::size_t command = 0;
  unsigned group = 0;
  for (; command < words; ++command) {
    group = packet.Word(command) >> kCommandGroupShift;
    if (group >= kFirstDrawGroup && group < kEndDrawGroup) break;
  }
  if (command == words || group - kFirstDrawGroup >= kPolygonGroups) {
    return;
  }
  // Group bits: bit 0 textured, bit 1 quad, bit 2 shaded; a position follows
  // the colour of shaded corners and precedes the texture word.
  const unsigned kind = group - kFirstDrawGroup;
  const unsigned vertices = kTriangleVertices + ((kind >> 1) & 1);
  const std::size_t stride = 1 + (kind & 1) + ((kind >> 2) & 1);
  const std::size_t first = command + 1;
  if (first >= words || (vertices - 1) * stride >= words - first) {
    VS::Core::LogError(
        "render",
        "frame warp: polygon coordinates exceed the declared packet length");
    std::abort();
  }
  for (unsigned vertex = 0; vertex < vertices; ++vertex) {
    const std::size_t index = first + std::size_t{vertex} * stride;
    packet.SetWord(index,
                   PositionWord(warp.Warp(Position(packet.Word(index)))));
  }
}
}  // namespace VS::Render
