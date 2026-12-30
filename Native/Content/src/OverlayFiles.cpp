// Hand-maintained (tools/port/owned.csv).
#include "Content/OverlayFiles.hpp"

#include <cstdint>

#include "Content/CdDrive.hpp"

namespace VS::Content {

OverlayLoadResult OverlayReadStatus(DiscRequestState state) noexcept {
  switch (state) {
    case DiscRequestState::kEnqueued:
    case DiscRequestState::kReading:
      return OverlayLoadResult::kPending;
    case DiscRequestState::kLoaded:
      return OverlayLoadResult::kReady;
    default:
      return OverlayLoadResult::kFailed;
  }
}

// decomp: BATTLE.PRG vs_battle_getMainMenuLba
// (src/BATTLE/BATTLE.PRG/6F014.c:804)
std::int32_t MainMenuOverlayDiscSector() noexcept {
  return kMainMenuOverlaySector;
}

}  // namespace VS::Content
