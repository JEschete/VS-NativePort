// Hand-maintained (tools/port/owned.csv).
#include <cstddef>

#include "Render/DrawList.hpp"
#include "Render/FrameWarp.hpp"

namespace VS::Render {
namespace {
constexpr std::size_t kLastSceneBucket = 2046;
}  // namespace

void FrameDrawList::WarpFieldItems(const ScreenPointWarp& warp) {
  for (auto& item : items_) {
    if (item.slot > origin_ && item.slot - origin_ <= kLastSceneBucket) {
      WarpPolygon(warp, item.polygon);
    }
  }
}

void WarpFieldScene(const ScreenPointWarp& warp) {
  GameFrameDrawList().WarpFieldItems(warp);
}
}  // namespace VS::Render
