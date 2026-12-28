#pragma once
#include <array>

#include "Render/DrawPolygon.hpp"
#include "Render/ScreenOverlay.hpp"

namespace VS::Render {
// decomp: vs_battle_screenTransitionWipePoly
// (src/BATTLE/BATTLE.PRG/146C.h:802)
// Submission order: covered side, solid front, shaded edge.
using WipePolygons = std::array<DrawPolygon, kScreenTransitionWipeColumns - 1>;
[[nodiscard]] WipePolygons TransitionWipe(const ScreenTransitionWipe& wipe);
[[nodiscard]] DrawPolygon TransitionFade(const ScreenTransitionFade& fade);
}  // namespace VS::Render
