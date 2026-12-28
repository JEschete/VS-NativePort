#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "Render/DisplayControl.hpp"
#include "Render/FrameWarp.hpp"

// The radial screen warp scales every polygon vertex queued for the frame
// toward or away from the screen centre by a factor that depends on its
// distance from the centre. The warp is a point mapping handed to the
// Engine's frame warp (Render/FrameWarp.hpp), which decodes the packets.
namespace VS::Effects::ScreenDistortion {
// The overlay's two warp words: the starting scale (0x1000 is 1.0) and the
// per-radius growth added to 1.0 for each step outward.
struct RadialWarpSettings {
  std::uint16_t scale{};
  std::int16_t growth{};
};

// Radii past the last entry use it.
inline constexpr std::size_t kRadialWarpScaleEntries = 444;

// One frame's warp: the per-radius scales built from the settings.
class RadialWarpField final : public Render::ScreenPointWarp {
 public:
  explicit RadialWarpField(RadialWarpSettings settings);

  [[nodiscard]] Render::ScreenVertex Warp(
      Render::ScreenVertex point) const override;

 private:
  std::array<std::uint16_t, kRadialWarpScaleEntries> scales_{};
};

// Warps the first polygon command of every packet (func_800F9BD8). Aborts
// with a diagnostic when a polygon's vertices run past its packet.
void WarpPolygonVertices(const RadialWarpField& field,
                         Render::PrimitivePacketCursor& packets);
}  // namespace VS::Effects::ScreenDistortion
