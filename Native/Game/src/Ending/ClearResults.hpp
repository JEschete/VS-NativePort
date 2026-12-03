#pragma once
// ENDING.PRG's clear results: the draws' color pairs from the module image.
// The results screen's score, rank and count-up state is the core's
// ResultsState, owned by each results run (EndingLive.cpp).
#include <cstddef>
#include <cstdint>

#include "Ending/ClearResultsCore.hpp"
#include "Render/TextureRegionDraw.hpp"

namespace VS::Ending {
// Each draw reads its table's first two colors; the congratulations pop-in
// also draws from the second entry (src/ENDING/ENDING.PRG/D4.c:1970), so its
// table holds three. decomp: D_800DBA7C (D_800DBA7C@ENDING/ENDING.PRG)
extern Render::RegionColor congratulationsTint[kCongratulationsTints];
// decomp: D_800DBA88 (D_800DBA88@ENDING/ENDING.PRG)
extern RegionColorPair scoreTint;
// decomp: D_800DBA90 (D_800DBA90@ENDING/ENDING.PRG)
extern RegionColorPair countingScoreTint;
// decomp: D_800DBA98 (D_800DBA98@ENDING/ENDING.PRG)
extern RegionColorPair mapCompletionTint;
// decomp: D_800DBAA0 (D_800DBAA0@ENDING/ENDING.PRG)
extern RegionColorPair countingMapCompletionTint;
// decomp: D_800DBAA8 (D_800DBAA8@ENDING/ENDING.PRG)
extern RegionColorPair rankHeadingTint;
// decomp: D_800DBAB0 (D_800DBAB0@ENDING/ENDING.PRG)
extern RegionColorPair rankLabelTint;
}  // namespace VS::Ending
