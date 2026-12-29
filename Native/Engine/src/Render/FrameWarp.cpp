// Hand-maintained (tools/port/owned.csv).
#include "Render/FrameWarp.hpp"

#include <cstddef>

namespace VS::Render {
void WarpPolygon(const ScreenPointWarp& warp, DrawPolygon& polygon) {
  if (!polygon.HasValidCornerCount()) return;
  for (std::size_t i = 0; i < polygon.corner_count; ++i) {
    DrawCorner& corner = polygon.corners[i];
    const ScreenVertex warped = warp.Warp({.x = corner.x, .y = corner.y});
    corner.x = warped.x;
    corner.y = warped.y;
  }
}

}  // namespace VS::Render
