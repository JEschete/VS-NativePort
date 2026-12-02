// Hand-maintained (tools/port/owned.csv).
#include "Effects/ScreenDistortion/RadialWarp.hpp"

#include <array>
#include <bit>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

#include "Core/Log.hpp"
#include "Core/Math/ScalarMath.hpp"

namespace VS::Effects::ScreenDistortion {
namespace {
constexpr unsigned kWordShiftMask = 31;
constexpr unsigned kRootNormalizeShift = 24;
constexpr std::ptrdiff_t kRootIndexBias = 64;
constexpr std::ptrdiff_t kRootTableOffset = 516;
constexpr std::ptrdiff_t kRootEntryBytes = sizeof(std::uint16_t);
constexpr int kCenterX = 160;
constexpr int kCenterY = 112;
constexpr int kFixedOne = 4096;
constexpr unsigned kFixedFractionBits = 12;
constexpr unsigned kInitialScaleShift = 4;
constexpr unsigned kStoredScaleShift = 3;
constexpr unsigned kVertexScaleShift = 13;
using RadialScales = std::array<std::uint16_t, kRadialWarpScaleEntries>;

[[noreturn]] void InvalidWarp(const char* reason) {
  VS::Core::LogError("effects", "screen radial warp: {}", reason);
  std::abort();
}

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

unsigned RadiusIndex(std::span<const std::uint8_t> root_table, std::int32_t x,
                     std::int32_t y) {
  const std::int32_t ir_x =
      Core::Math::WrapSigned16(static_cast<std::uint32_t>(x));
  const std::int32_t ir_y =
      Core::Math::WrapSigned16(static_cast<std::uint32_t>(y));
  const auto square = static_cast<std::uint32_t>(ir_x * ir_x) +
                      static_cast<std::uint32_t>(ir_y * ir_y);
  if (square == 0) return 0;
  const unsigned leading = SignedWord(square) < 0 ? std::countl_one(square)
                                                  : std::countl_zero(square);
  const unsigned even_leading = leading & ~1u;
  const unsigned shift = (kRootNormalizeShift - even_leading) & kWordShiftMask;
  const auto normalized = SignedWord(square) >> shift;
  const auto offset =
      kRootTableOffset +
      (static_cast<std::ptrdiff_t>(normalized) - kRootIndexBias) *
          kRootEntryBytes;
  if (root_table.size() < sizeof(std::uint16_t) || offset < 0 ||
      static_cast<std::size_t>(offset) >
          root_table.size() - sizeof(std::uint16_t)) {
    InvalidWarp("root lookup is outside its imported resident region");
  }
  // 3D8.s uses a masked right shift even for small radii. The resulting
  // prefix lookup is inside the existing arctangent/root import, not ideal
  // sqrt.
  const auto index = static_cast<std::size_t>(offset);
  const auto sample =
      static_cast<std::uint32_t>(root_table[index]) |
      (static_cast<std::uint32_t>(root_table[index + 1]) << CHAR_BIT);
  const unsigned exponent =
      ((kWordShiftMask - even_leading) >> 1) & kWordShiftMask;
  const auto radius = SignedWord(sample << exponent) >> kFixedFractionBits;
  return static_cast<unsigned>(radius) >= kRadialWarpScaleEntries
             ? static_cast<unsigned>(kRadialWarpScaleEntries - 1)
             : static_cast<unsigned>(radius);
}

Render::ScreenVertex WarpPoint(Render::ScreenVertex point,
                               const RadialScales& scales,
                               std::span<const std::uint8_t> root_table) {
  const std::int32_t x = std::int32_t{point.x} - kCenterX;
  const std::int32_t y = std::int32_t{point.y} - kCenterY;
  const auto scale = scales[RadiusIndex(root_table, x, y)];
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

RadialWarpField::RadialWarpField(RadialWarpSettings settings,
                                 std::span<const std::uint8_t> root_table)
    : scales_(BuildScales(settings)), root_table_(root_table) {}

Render::ScreenVertex RadialWarpField::Warp(Render::ScreenVertex point) const {
  return ScreenDistortion::WarpPoint(point, scales_, root_table_);
}

// decomp: SCREFF2.PRG func_800F9BD8 (src/GIM/SCREFF2.PRG/0.c:126).
void WarpPolygonVertices(const RadialWarpField& field,
                         Render::PrimitivePacketCursor& packets) {
  while (packets.Advance()) Render::WarpPacketPolygon(field, packets);
}
}  // namespace VS::Effects::ScreenDistortion
