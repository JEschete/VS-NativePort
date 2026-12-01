#pragma once
// Hand-maintained (tools/port/owned.csv).
// The MENUF.PRG game-clear draws, bound to kDisMap and the live atlas draws
// and sound effects. The With forms draw the results screen's score, map
// completion, rank and counting readouts, which the caller passes. A value
// that prints negative, a rank outside the table or a rank word outside the
// atlas draws nothing and logs a throttled warning.

#include <cstdint>

#include "Menu/Results/GameClearScore.hpp"

namespace VS::Menu::Results {
void LiveDrawCongratulations(int x, int y, int timer);
void LiveDrawRiskbreakerRankHeading(int x, int y, int timer);

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
void LiveDrawScoreWith(int x, int y, int timer, std::uint32_t points);
void LiveDrawCountingScoreWith(int x, int y, int timer, std::uint32_t points,
                               CountingReadout& readout);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
void LiveDrawMapCompletionWith(int x, int y, int timer,
                               std::uint32_t completion);
void LiveDrawCountingMapCompletionWith(int x, int y, int timer,
                                       std::uint32_t completion,
                                       CountingReadout& readout);
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the original order.
void LiveDrawRiskbreakerRankWith(int x, int y, int timer,
                                 std::int32_t rank_row);
}  // namespace VS::Menu::Results
