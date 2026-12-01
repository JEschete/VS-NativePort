#pragma once
// Hand-maintained (tools/port/owned.csv).
// The cube-puzzle start, results and quit screens run on the framework's owned
// results screen: its record (screen, palette, par time and rank cap) and its
// IQ.DIS and ESC.DIS loads. They also bind vs_battle_submenuState, the puzzle
// clock, the score, Circle, the disc queue, the heap, LoadImage, the texture
// pages, the sound effects and the live cube-puzzle draws. A TIM, palette or
// record table the asset cannot hold, a missing minimap room, a missing
// request or buffer and a rank outside the points table are refused with a
// throttled warning.

#include "Menu/Results/ResultsScreenLive.hpp"

namespace VS::Menu::Results {
int LiveInitializeCubePuzzleStartFor(ResultsScreen& owned);
int LiveInitializeCubePuzzleResultsFor(ResultsScreen& owned);
int LiveInitializeCubePuzzleQuitFor(ResultsScreen& owned);
int LiveUpdateCubePuzzleStartFor(ResultsScreen& owned);
int LiveUpdateCubePuzzleResultsFor(ResultsScreen& owned);
int LiveUpdateCubePuzzleQuitFor(ResultsScreen& owned);
}  // namespace VS::Menu::Results
