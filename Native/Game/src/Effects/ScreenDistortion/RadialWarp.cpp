// Hand-maintained (tools/port/owned.csv).
#include "Effects/ScreenDistortion/RadialWarp.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>

#include "Core/Math/FixedPoint.hpp"
#include "Core/Math/ScalarMath.hpp"

namespace VS::Effects::ScreenDistortion {
namespace {
constexpr int kCenterX = 160;
constexpr int kCenterY = 112;
constexpr int kFixedOne = 4096;
constexpr unsigned kFixedFractionBits = 12;
constexpr unsigned kInitialScaleShift = 4;
constexpr unsigned kStoredScaleShift = 3;
constexpr unsigned kVertexScaleShift = 13;
using RadialScales = std::array<std::uint16_t, kRadialWarpScaleEntries>;

std::int32_t SignedWord(std::uint32_t value) {
  return std::bit_cast<std::int32_t>(value);
}

RadialScales BuildScales(RadialWarpSettings settings) {
  RadialScales scales{};
  std::int32_t amplitude = static_cast<std::int32_t>(settings.scale)
                           << kInitialScaleShift;
  const std::int32_t factor = settings.growth + kFixedOne;
  for (auto& scale : scales) {
    scale = static_cast<std::uint16_t>(amplitude >> kStoredScaleShift);
    const auto low_product =
        static_cast<std::uint32_t>(std::int64_t{amplitude} * factor);
    amplitude = SignedWord(low_product) >> kFixedFractionBits;
  }
  return scales;
}

Render::ScreenVertex WarpPoint(Render::ScreenVertex point,
                               const RadialScales& scales) {
  const std::int32_t x = std::int32_t{point.x} - kCenterX;
  const std::int32_t y = std::int32_t{point.y} - kCenterY;
  const auto radius = Core::Math::MaskedVectorLength(
      Core::Math::WrapSigned16(static_cast<std::uint32_t>(x)),
      Core::Math::WrapSigned16(static_cast<std::uint32_t>(y)));
  const auto scale = scales[std::min<std::size_t>(radius, scales.size() - 1)];
  const auto scaled_x =
      SignedWord(static_cast<std::uint32_t>(std::int64_t{x} * scale)) >>
      kVertexScaleShift;
  const auto scaled_y =
      SignedWord(static_cast<std::uint32_t>(std::int64_t{y} * scale)) >>
      kVertexScaleShift;
  return {.x = Core::Math::WrapSigned16(
              static_cast<std::uint32_t>(scaled_x + kCenterX)),
          .y = Core::Math::WrapSigned16(
              static_cast<std::uint32_t>(scaled_y + kCenterY))};
}
}  // namespace

RadialWarpField::RadialWarpField(RadialWarpSettings settings)
    : scales_(BuildScales(settings)) {}

Render::ScreenVertex RadialWarpField::Warp(Render::ScreenVertex point) const {
  return ScreenDistortion::WarpPoint(point, scales_);
}

// decomp: SCREFF2.PRG func_800F9BD8 (src/GIM/SCREFF2.PRG/0.c:126).
void WarpPolygonVertices(const RadialWarpField& field,
                         Render::PrimitivePacketCursor& packets) {
  while (packets.Advance()) Render::WarpPacketPolygon(field, packets);
}
}  // namespace VS::Effects::ScreenDistortion
