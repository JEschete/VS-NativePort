#pragma once

#include <cstdint>
#include <functional>

#include "Render/FrameWarp.hpp"

// The radial screen warp scales every polygon vertex queued for the frame
// toward or away from the screen centre by a factor that depends on its
// distance from the centre. The warp is a point mapping handed to the
// Engine's frame warp (Render/FrameWarp.hpp).
namespace VS::Effects::ScreenDistortion {
// The overlay's two warp words: the starting scale (0x1000 is 1.0) and the
// per-radius growth added to 1.0 for each step outward.
struct RadialWarpSettings {
  std::uint16_t scale{};
  std::int16_t growth{};
};

// Build one radius table for the entire scene (func_800F9BD8).
void WarpPolygonVertices(
    RadialWarpSettings settings,
    const std::function<void(const Render::ScreenPointWarp&)>& apply);
}  // namespace VS::Effects::ScreenDistortion
