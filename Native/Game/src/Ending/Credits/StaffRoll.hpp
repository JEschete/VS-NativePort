#pragma once
// ENDING.PRG's staff roll globals that outlive one staff roll: the module
// image's illustration hold frames, which seed Credits::State. The finished
// and skip flags are the run's (EndingLive.hpp's LiveEndingInspection).
#include <cstddef>
#include <cstdint>

#include "Ending/Credits/StaffRollCore.hpp"

namespace VS::Ending::Credits {
// decomp: _illustrationTimers (_illustrationTimers@ENDING/ENDING.PRG)
extern std::uint16_t illustrationHoldFrames[kIllustrationCount];
// decomp: vs_main_frameDuration (vs_main_frameDuration@SLUS_010.40)
extern std::uint32_t xaResumeFrameCount;
}  // namespace VS::Ending::Credits
