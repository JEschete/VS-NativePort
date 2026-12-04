// Hand-maintained (tools/port/owned.csv).
#include "Render/RoomLighting.hpp"

#include <bit>
#include <climits>
#include <limits>

#include "Core/Math/ScalarMath.hpp"

namespace VS::Render {
namespace {

constexpr std::size_t kColorChannels = 3;
constexpr unsigned kChannelBits = CHAR_BIT;
constexpr std::uint32_t kChannelMask = std::numeric_limits<std::uint8_t>::max();
constexpr std::size_t kHalfBytes = sizeof(std::int16_t);

// The original NCLIP: MAC0 keeps the low 32 bits of the cross product.
std::int32_t TriangleArea(RoomLightPoint first, RoomLightPoint second,
                          RoomLightPoint third) {
  const std::int64_t area =
      static_cast<std::int64_t>(second.x - first.x) * (third.z - first.z) -
      static_cast<std::int64_t>(second.z - first.z) * (third.x - first.x);
  return std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(area));
}

}  // namespace

RoomLightPoint UnpackRoomLightPoint(std::uint32_t packed) {
  return {Core::Math::WrapSigned16(packed),
          Core::Math::WrapSigned16(packed >> (kHalfBytes * CHAR_BIT))};
}

// decomp: BATTLE.PRG func_80098C3C (src/BATTLE/BATTLE.PRG/2EA3C.s:1760).
std::optional<RoomLightRgb> InterpolateRoomLightTriangle(
    RoomLightPoint point, const RoomLightTriangle& triangle) {
  const auto& corners = triangle.corners;
  const std::int32_t area = TriangleArea(corners[0], corners[2], corners[1]);
  if (area <= 0) return std::nullopt;
  const std::int32_t first = TriangleArea(point, corners[2], corners[1]);
  const std::int32_t second = TriangleArea(point, corners[1], corners[0]);
  const auto third = std::bit_cast<std::int32_t>(
      static_cast<std::uint32_t>(area) - static_cast<std::uint32_t>(first) -
      static_cast<std::uint32_t>(second));
  if (first < 0 || second < 0 || third < 0) return std::nullopt;
  std::array<std::uint8_t, kColorChannels> channels{};
  for (std::size_t channel = 0; channel < kColorChannels; ++channel) {
    const auto shift = static_cast<unsigned>(channel * kChannelBits);
    // The original multiplies and sums in unsigned 32-bit registers.
    const std::uint32_t total = ((triangle.colors[0] >> shift) & kChannelMask) *
                                    static_cast<std::uint32_t>(first) +
                                ((triangle.colors[2] >> shift) & kChannelMask) *
                                    static_cast<std::uint32_t>(second) +
                                ((triangle.colors[1] >> shift) & kChannelMask) *
                                    static_cast<std::uint32_t>(third);
    std::uint32_t value = total / static_cast<std::uint32_t>(area);
    if (value >
        static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max())) {
      value = 0;
    }
    channels[channel] =
        static_cast<std::uint8_t>(value > kChannelMask ? kChannelMask : value);
  }
  return RoomLightRgb{channels[0], channels[1], channels[2]};
}

}  // namespace VS::Render
