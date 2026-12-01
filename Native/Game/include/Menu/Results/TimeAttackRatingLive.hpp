#pragma once
// Hand-maintained (tools/port/owned.csv).
// The original MENUF.PRG time-attack results signatures bound to
// kDisMap, the completed time (_timeTrialTime), the new record's
// rank (_newTimeSlot), the time-attack course and its trial scores and the
// live atlas draws. A course past the eight trial-score rows or a leaderboard
// slot outside the three ranks draws nothing and logs a throttled warning.

#include <cstdint>

namespace VS::Menu::Results {
void LiveDrawTimeAttackResultsHeading(int x, int y, int timer);
void LiveDrawTimeAttackRating(int x, int y, int fade_timer);
void LiveDrawTimeAttackRatingWipe(int x, int y, int timer);
void LiveDrawTimeAttackTime(int x, int y, int fade_timer);
void LiveDrawCountingTimeAttackTime(int x, int y, int timer);
void LiveDrawNewRecord(int x, int y, int timer);
void LiveDrawLeaderboard(int x, int y, int timer);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
void LiveDrawLeaderboardEntry(int x, int y, int slot, int timer);

// The draws above with a caller's completed time or new record rank.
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
