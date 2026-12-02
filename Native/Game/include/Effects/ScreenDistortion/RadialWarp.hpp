#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "Render/DisplayControl.hpp"
#include "Render/FrameWarp.hpp"

// The radial screen warp scales every polygon vertex queued for the frame
// toward or away from the screen centre by a factor that depends on its
// distance from the centre. The warp is a point mapping handed to the
// Engine's frame warp (Render/FrameWarp.hpp), which decodes the packets; the
// root lookup is passed in, so the warp reads no ordering table, packet word,
// overlay controller or PS1 address.
namespace VS::Effects::ScreenDistortion {
// The overlay's two warp words: the starting scale (0x1000 is 1.0) and the
// per-radius growth added to 1.0 for each step outward.
struct RadialWarpSettings {
  std::uint16_t scale{};
  std::int16_t growth{};
};

// The resident arctangent/root lookup image the original indexed for radii.
inline constexpr std::size_t kRadialWarpRootTableBytes = 1296;
// Radii past the last entry use it.
inline constexpr std::size_t kRadialWarpScaleEntries = 444;

// One frame's warp: the per-radius scales built from the settings, over the
// root lookup (which must outlive it).
class RadialWarpField final : public Render::ScreenPointWarp {
 public:
  RadialWarpField(RadialWarpSettings settings,
                  std::span<const std::uint8_t> root_table);

  // Aborts with a diagnostic when the radius lookup leaves the root table.
  [[nodiscard]] Render::ScreenVertex Warp(
      Render::ScreenVertex point) const override;

 private:
  std::array<std::uint16_t, kRadialWarpScaleEntries> scales_{};
  std::span<const std::uint8_t> root_table_;
};

// Warps the first polygon command of every packet (func_800F9BD8). Aborts
// with a diagnostic when a polygon's vertices run past its packet or the
// radius lookup leaves the root table.
void WarpPolygonVertices(const RadialWarpField& field,
                         Render::PrimitivePacketCursor& packets);
}  // namespace VS::Effects::ScreenDistortion
