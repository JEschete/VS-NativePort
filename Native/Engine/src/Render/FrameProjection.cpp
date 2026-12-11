#include "Render/FrameProjection.hpp"

#include "Core/Math/Projection.hpp"

namespace VS::Render {
Core::Math::PerspectiveProjection& LiveFrameProjection() noexcept {
  static Core::Math::PerspectiveProjection projection;
  return projection;
}
}  // namespace VS::Render
