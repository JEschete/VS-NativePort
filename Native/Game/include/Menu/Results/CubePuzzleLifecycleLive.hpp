#pragma once
// Hand-maintained (tools/port/owned.csv).
// The cube-puzzle start, results and quit screens run on the framework's owned
// results screen: its record (screen, palette, par time and rank cap) and its
// IQ.DIS and ESC.DIS loads. They also bind vs_battle_submenuState, the puzzle
// clock, the score, Circle, sound effects and native draws. Missing artwork,
// palettes, challenge records and invalid ranks receive a throttled warning.

#include "Menu/Results/ResultsScreenLive.hpp"

namespace VS::Menu::Results {
int LiveInitializeCubePuzzleStartFor(ResultsScreen& owned);
int LiveInitializeCubePuzzleResultsFor(ResultsScreen& owned);
int LiveInitializeCubePuzzleQuitFor(ResultsScreen& owned);
int LiveUpdateCubePuzzleStartFor(ResultsScreen& owned);
int LiveUpdateCubePuzzleResultsFor(ResultsScreen& owned);
int LiveUpdateCubePuzzleQuitFor(ResultsScreen& owned);
}  // namespace VS::Menu::Results
