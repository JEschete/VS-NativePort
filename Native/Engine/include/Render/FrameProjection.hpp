#pragma once

#include "Core/Math/Projection.hpp"

// The frame's projection (MA-11, EC-03): the screen offset, projection
// distance and depth cue that the display, camera and fog setup choose and
// every frame-space transformer projects through. The original kept these in
// the GTE's control registers; Render owns them as one typed value, so no
// producer or reader touches the libgte bridge (Core/Gte.hpp).
namespace VS::Render {
// The live frame's projection. It starts as the bridge's reset projection:
// no screen offset, distance kDefaultProjectionDistance and no depth cue.
[[nodiscard]] Core::Math::PerspectiveProjection& LiveFrameProjection() noexcept;
}  // namespace VS::Render
