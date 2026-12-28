#pragma once
// Hand-maintained (tools/port/owned.csv).

#include "Effects/ScreenDistortion/RadialWarp.hpp"

// Binding from the screen effect overlay to the typed radial warp.
namespace VS::Effects::ScreenDistortion {
// Apply the active screen effect's radius map to the field scene.
void WarpLivePolygonVertices();
}  // namespace VS::Effects::ScreenDistortion
