#pragma once
// Hand-maintained (tools/port/owned.csv).
// The MENUF.PRG time-attack results draws, bound to kDisMap, the time-attack
// course and its trial scores and the live atlas draws. The With forms draw
// the results screen's completed time (_timeTrialTime) or new record rank
// (_newTimeSlot), which the caller passes. A course past the eight trial-score
// rows or a leaderboard slot outside the three ranks draws nothing and logs a
// throttled warning.

#include <cstdint>

namespace VS::Menu::Results {
void LiveDrawTimeAttackResultsHeading(int x, int y, int timer);
void LiveDrawNewRecord(int x, int y, int timer);

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
void LiveDrawTimeAttackRatingWith(int x, int y, int fade_timer,
                                  std::int32_t time);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
void LiveDrawTimeAttackRatingWipeWith(int x, int y, int timer,
                                      std::int32_t time);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
void LiveDrawTimeAttackTimeWith(int x, int y, int fade_timer,
                                std::int32_t time);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
void LiveDrawCountingTimeAttackTimeWith(int x, int y, int timer,
                                        std::int32_t time);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
void LiveDrawLeaderboardWith(int x, int y, int timer, std::int32_t new_slot);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
void LiveDrawLeaderboardEntryWith(int x, int y, int slot, int timer,
                                  std::int32_t new_slot);
}  // namespace VS::Menu::Results
