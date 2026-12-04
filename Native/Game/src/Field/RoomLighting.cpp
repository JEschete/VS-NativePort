// Hand-maintained (tools/port/owned.csv).
#include "Field/RoomLighting.hpp"

#include <algorithm>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "Content/RoomEffects.hpp"
#include "Render/RoomLighting.hpp"

namespace VS::Field {
namespace {

constexpr std::uint8_t kNeutralChannel = 0x80;
constexpr unsigned kGreenShift = CHAR_BIT;
constexpr unsigned kBlueShift = 2 * CHAR_BIT;

Render::RoomLightPoint PointOf(const Content::RoomLightingPoint& point) {
  return {point.x, point.z};
}

// The packed 0x00BBGGRR colour InterpolateRoomLightTriangle weights.
std::uint32_t ColorWord(const Content::RoomLightingRgb& rgb) {
  return static_cast<std::uint32_t>(rgb.red) |
         (static_cast<std::uint32_t>(rgb.green) << kGreenShift) |
         (static_cast<std::uint32_t>(rgb.blue) << kBlueShift);
}

// The triangle with its corners' bounding box, which the original's record
// stores beside the corners.
Render::RoomLightTriangle TriangleOf(
    const Content::RoomLightingTriangle& authored) {
  Render::RoomLightTriangle triangle;
  triangle.minimum = PointOf(authored.corners.front());
  triangle.maximum = triangle.minimum;
  for (std::size_t corner = 0; corner < Render::kRoomLightTriangleVertices;
       ++corner) {
    const Render::RoomLightPoint point = PointOf(authored.corners.at(corner));
    triangle.corners.at(corner) = point;
    triangle.colors.at(corner) = ColorWord(authored.colors.at(corner));
    triangle.minimum = {std::min(triangle.minimum.x, point.x),
                        std::min(triangle.minimum.z, point.z)};
    triangle.maximum = {std::max(triangle.maximum.x, point.x),
                        std::max(triangle.maximum.z, point.z)};
  }
  return triangle;
}

bool BoxHolds(const Render::RoomLightTriangle& triangle,
              Render::RoomLightPoint point) {
  return point.x >= triangle.minimum.x && point.x <= triangle.maximum.x &&
         point.z >= triangle.minimum.z && point.z <= triangle.maximum.z;
}

}  // namespace

// decomp: BATTLE.PRG func_80098B38 (src/BATTLE/BATTLE.PRG/2EA3C.s:1688).
Render::RoomLightColor SampleRoomLighting(
    const std::optional<Content::RoomLighting>& lighting,
    Render::RoomLightPoint point, Render::RoomLightLayer layer,
    Render::RoomLightColor current) {
  if (!lighting) {
    return {kNeutralChannel, kNeutralChannel, kNeutralChannel, 0};
  }
  const std::vector<Content::RoomLightingTriangle>& triangles =
      layer == Render::RoomLightLayer::kCeiling ? lighting->ceiling
                                                : lighting->floor;
  for (const Content::RoomLightingTriangle& authored : triangles) {
    const Render::RoomLightTriangle triangle = TriangleOf(authored);
    if (!BoxHolds(triangle, point)) continue;
    if (const auto rgb =
            Render::InterpolateRoomLightTriangle(point, triangle)) {
      return {rgb->red, rgb->green, rgb->blue, current.code};
    }
  }
  const Content::RoomLightingFallback& fallback = lighting->fallback;
  return {fallback.rgb.red, fallback.rgb.green, fallback.rgb.blue,
          fallback.code};
}

}  // namespace VS::Field
