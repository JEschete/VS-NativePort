// Hand-maintained (tools/port/owned.csv).
#pragma once

#include <optional>

#include "Ending/ClearResultsCore.hpp"

// Live binding for ENDING.PRG's staff roll (Credits/StaffRollCore.hpp) and
// clear results (ClearResultsCore.hpp): the game's score, playthrough and room
// records, the module image's script, art and results tables, the disc queue,
// the game heap and the current frame's GPU buffers (EndingLive.cpp).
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
// func_8006C3CC: the rank screen's panels at `fade_frame`, queued into the
// current frame's ordering table.
void LiveDrawRankBackground(int fade_frame);
}  // namespace VS::Ending
