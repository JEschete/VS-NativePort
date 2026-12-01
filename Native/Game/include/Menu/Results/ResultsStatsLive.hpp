#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <optional>

#include "Menu/Results/ResultsStats.hpp"

namespace VS::Menu::Results {
// Fresh value view of VS::Battle::characterState->stats; nothing (after a
// warning) when the character or its stat record is missing.
[[nodiscard]] std::optional<AshleyResultStats> ReadLiveAshleyResultStats();
// Stores the view back; refuses with a warning when the record is missing.
void WriteLiveAshleyResultStats(const AshleyResultStats& stats);

// The game-clear bonus reel's stat awards, bound to
// VS::Battle::characterState. A missing character or stat record logs and
// refuses, and the bonus writes nothing.
void ApplyLiveStrengthBonus(int amount);
void ApplyLiveIntelligenceBonus(int amount);
void ApplyLiveAgilityBonus(int amount);
void ApplyLiveHpBonus(int amount);
void ApplyLiveMpBonus(int amount);
}  // namespace VS::Menu::Results
