// Copied from the decomp by tools/port/copy_to_native.py; see each item's
// decomp line.
#include "Render/ScreenTransition.hpp"

#include <cstddef>
#include <cstdint>

namespace VS::Render {
namespace {
constexpr std::int16_t kWidth = 320;
constexpr std::int16_t kHeight = 240;
constexpr std::uint8_t kLit = 255;

// decomp: vs_battle_screenTransitionDrMode
// (vs_battle_screenTransitionDrMode@BATTLE/BATTLE.PRG)
DrawPolygon Quad(BlendMode blend, bool translucent, bool shaded) {
  return {.material = {.gouraud = shaded,
                       .semi_transparent = translucent,
                       .solid_blend = blend,
                       .dither = true},
          .corner_count = kDrawQuadCorners};
}
}  // namespace

// decomp: vs_battle_screenTransitionWipePolyF4
// (vs_battle_screenTransitionWipePolyF4@BATTLE/BATTLE.PRG)
// decomp: vs_battle_screenTransitionEdgePolyG4
// (vs_battle_screenTransitionEdgePolyG4@BATTLE/BATTLE.PRG)
WipePolygons TransitionWipe(const ScreenTransitionWipe& wipe) {
  WipePolygons polygons;
  for (std::size_t i = 0; i < polygons.size(); ++i) {
    const auto& left = wipe.columns.at(i);
    const auto& right = wipe.columns.at(i + 1);
    const bool gradient = i + 1 == polygons.size();
    auto& quad = polygons.at(i);
    quad = Quad(wipe.blend, gradient, gradient);
    const auto lit = [gradient](ScreenVertex point) -> DrawCorner {
      if (!gradient) return {point.x, point.y, 0, 0, 1};
      return {point.x, point.y, kLit, kLit, kLit};
    };
    quad.corners = {lit(left.top), DrawCorner{right.top.x, right.top.y},
                    lit(left.bottom),
                    DrawCorner{right.bottom.x, right.bottom.y}};
  }
  return polygons;
}

// decomp: vs_battle_screenTransitionPolyF4
// (vs_battle_screenTransitionPolyF4@BATTLE/BATTLE.PRG)
DrawPolygon TransitionFade(const ScreenTransitionFade& fade) {
  auto quad = Quad(fade.blend, fade.semi_transparent, false);
  quad.corners = {DrawCorner{0, 0, fade.level, fade.level, fade.level},
                  DrawCorner{kWidth, 0}, DrawCorner{0, kHeight},
                  DrawCorner{kWidth, kHeight}};
  return quad;
}
}  // namespace VS::Render
