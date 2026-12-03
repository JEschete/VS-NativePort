#pragma once
// ENDING.PRG's staff roll globals that outlive one staff roll. The
// illustration hold frames that seed Credits::State are the credits
// timeline's (Content/CreditsTimeline.hpp); the finished and skip flags are
// the run's (EndingLive.hpp's LiveEndingInspection).
#include <cstddef>
#include <cstdint>

#include "Ending/Credits/StaffRollCore.hpp"

namespace VS::Ending::Credits {
// decomp: vs_main_frameDuration (vs_main_frameDuration@SLUS_010.40)
extern std::uint32_t xaResumeFrameCount;
}  // namespace VS::Ending::Credits
