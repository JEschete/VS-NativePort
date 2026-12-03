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
}  // namespace VS::Ending::Credits
