// Hand-maintained (tools/port/owned.csv).
#include "Effects/ScreenDistortion/RadialWarp.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <functional>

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
constexpr std::size_t kRadialWarpScaleEntries = 444;

std::int32_t SignedWord(std::uint32_t value) {
  return std::bit_cast<std::int32_t>(value);
}

struct RadialWarpField final : Render::ScreenPointWarp {
  std::array<std::uint16_t, kRadialWarpScaleEntries> scales{};
  [[nodiscard]] Render::ScreenVertex Warp(
      Render::ScreenVertex point) const override;
};

Render::ScreenVertex RadialWarpField::Warp(Render::ScreenVertex point) const {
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

// decomp: SCREFF2.PRG func_800F9BD8 (src/GIM/SCREFF2.PRG/0.c:126).
void WarpPolygonVertices(
    RadialWarpSettings settings,
    const std::function<void(const Render::ScreenPointWarp&)>& apply) {
  RadialWarpField field;
  std::int32_t amplitude = static_cast<std::int32_t>(settings.scale)
                           << kInitialScaleShift;
  const std::int32_t factor = settings.growth + kFixedOne;
  for (auto& scale : field.scales) {
    scale = static_cast<std::uint16_t>(amplitude >> kStoredScaleShift);
    const auto low_product =
        static_cast<std::uint32_t>(std::int64_t{amplitude} * factor);
    amplitude = SignedWord(low_product) >> kFixedFractionBits;
  }
  apply(field);
}
}  // namespace VS::Effects::ScreenDistortion
