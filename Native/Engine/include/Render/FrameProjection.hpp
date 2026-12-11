#pragma once

#include "Core/Math/Projection.hpp"

// The frame's projection (MA-11, EC-03): the screen offset, projection
// distance and depth cue that the display, camera and fog setup choose and
// every frame-space transformer projects through. The original kept these in
// the GTE's control registers; Render owns them as one typed value that the
// producers set and the readers pass to Core::Math::ProjectVertex.
namespace VS::Render {
// The live frame's projection. It starts as the default projection:
// no screen offset, distance kDefaultProjectionDistance and no depth cue.
[[nodiscard]] Core::Math::PerspectiveProjection& LiveFrameProjection() noexcept;
}  // namespace VS::Render
