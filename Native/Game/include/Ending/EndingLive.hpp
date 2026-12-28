// Hand-maintained (tools/port/owned.csv).
#pragma once

#include <array>
#include <optional>

#include "Core/Math/Projection.hpp"
#include "Ending/ClearResultsCore.hpp"
#include "Ending/Credits/StaffRollCore.hpp"
#include "Ending/DisplayHost.hpp"

// Live binding for ENDING.PRG's staff roll (Credits/StaffRollCore.hpp) and
// clear results (ClearResultsCore.hpp): the game's score, playthrough and room
// records, the native timeline, art and results tables, and the shared
// presentation targets (EndingLive.cpp).
namespace VS::Ending {
// The last ending run's progress, for the scene inspection and the Combat
// Lab's scene trials. Each LiveRunStaffRoll starts it over; it is kept after
// the run, through the title's session reset.
struct EndingInspection {
  bool credits_finished = false;
  bool credits_skip_requested = false;
  int results_frame = 0;
  bool results_leaving = false;
};

[[nodiscard]] EndingInspection LiveEndingInspection();
// vs_ending_exec: the staff roll, then the clear-progress commit and the
// results screen. The committed clear's results, or nothing when the clear
// was refused and nothing was committed.
[[nodiscard]] std::optional<ClearResults> LiveRunStaffRoll();
// _do_updateClearGameStats over the game's records: resolves the clear from
// them and, when it is valid, writes the committed records back in one step.
// The results to show, or nothing when the clear was refused (logged) and the
// records are untouched.
[[nodiscard]] std::optional<ClearResults> LiveCommitClearProgress();

// The staff roll's ripple projection: Begin captures an unrotated view
// `depth` in front of the eye and the shared projection; Project applies
// them to a quad's corners.
class LiveRippleProjection {
 public:
  void Begin(int depth);
  [[nodiscard]] std::array<ScreenPoint, kQuadCorners> Project(
      const std::array<Credits::ModelVertex, kQuadCorners>& vertices) const;

 private:
  Core::Math::Transform3 view_{};
  Core::Math::PerspectiveProjection projection_{};
};
}  // namespace VS::Ending
