#pragma once
// Renderer-ready palettes published with the other battle effect styles.

#include "Effects/BoneTrail.hpp"

namespace VS::Effects {
// decomp: D_800EC2E8 (src/BATTLE/BATTLE.PRG/5BF94.c:398): the colours a
// textured trail adds or subtracts, by colour number.
extern decltype(TrailPalettes::additive) trailAdditiveColors;
// decomp: D_800EC308 (src/BATTLE/BATTLE.PRG/5BF94.c:399): the colours of a
// distortion trail, by colour number.
extern decltype(TrailPalettes::distortion) trailColors;
}  // namespace VS::Effects
