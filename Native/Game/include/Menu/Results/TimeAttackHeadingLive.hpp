#pragma once
// Hand-maintained (tools/port/owned.csv).
// The MENUF.PRG time-attack heading, countdown and palette pulse, bound to
// kDisMap, the time-attack course, its best times and the live atlas draws.
// The pulse blends the results screen's palette (clutBuf), which the caller
// passes. A course digit, boss name or countdown number outside the atlas, or
// a course without a best time, draws nothing and logs a throttled warning.

#include <cstdint>
#include <span>

#include "Menu/Results/ResultsPalette.hpp"
#include "Menu/Results/TimeAttackHeading.hpp"

namespace VS::Menu::Results {
// The stateless host these entries draw through, for the other time-attack
// Live bindings.
TimeAttackDrawHost& LiveTimeAttackDrawHost();

void LiveDrawTimeAttackHeading(int x, int y, int timer);
void LiveDrawCourseNumber(int x, int y, int timer);
void LiveDrawBossName(int x, int y, int timer);
void LiveDrawBestTime(int x, int y, int timer);
void LiveDrawStartCountdown(int x, int y, int timer);
void LivePulseTimeAttackClutWith(
    std::span<std::uint16_t, kResultsClutWords> clut, int blend_weight);
}  // namespace VS::Menu::Results
