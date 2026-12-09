#pragma once
// Hand-maintained (tools/port/owned.csv).
// The original MENU9.PRG score screen signatures (F04157, F02833, F02835,
// F02832) bound to vs_main_scoredata, vs_main_stateFlags, the room visit
// flags, the action table and the score screen statics.

#include <cstddef>
#include <optional>
#include <span>

#include "Content/EndingResultsCatalog.hpp"
#include "Menu/Score/ScoreRank.hpp"

namespace VS::Menu::Score {  // NOLINT(readability-identifier-naming)
// The open data store's ending results catalog, or null (warned once) when
// none is loaded.
[[nodiscard]] const Content::EndingResultsCatalog* LiveEndingResults();
// That catalog's Riskbreaker ranks in check order; none without a catalog.
[[nodiscard]] std::span<const Content::RiskbreakerRank> LiveRiskbreakerRanks();
// The score screen's rank label for the catalog's rank `rank`; nothing for a
// rank outside the catalog or one the original did not have.
[[nodiscard]] std::optional<std::size_t> LiveRiskbreakerRankLabel(
    std::size_t rank);

// Fresh value views of the live score record and title conditions.
[[nodiscard]] ScoreRecord ReadLiveScoreRecord();
[[nodiscard]] TitleConditions ReadLiveTitleConditions();

// _setTitleFlags: ors the earned titles into vs_main_scoredata.titles.
void AwardLiveTitles();
// _calculateScore: stores the score in _score.
void CalculateLiveScore();
// _determineCharacterRank: stores the rank in _characterRank (kept when no
// row matches).
void DetermineLiveRiskbreakerRank();
// _calculateProgress: always returns 1.
int CalculateLiveProgress();
struct GazetteState;
// The framework-owned score screen's _calculateProgress: its screen reset
// (the phase and hidden UI) applies to `menu` instead of the module's
// statics.
int CalculateLiveProgressFor(GazetteState& menu);
}  // namespace VS::Menu::Score
