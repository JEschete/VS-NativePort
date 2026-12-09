#pragma once

#include <cstdint>
#include <span>
#include <string_view>

#include "Menu/Score/GazetteEncyclopedia.hpp"
#include "Menu/Score/GazetteTerminal.hpp"

namespace VS::Menu::Framework {
struct Context;
}  // namespace VS::Menu::Framework

namespace VS::Menu::Score {  // NOLINT(readability-identifier-naming)
// MENU9's terminal entries. The encyclopedia owns native catalog/text
// snapshots and derived UI state; no MON.BIN bytes enter the runtime.
// The camera, rows, preview, times and statistics use
// their existing typed Live APIs.
void ShowLiveEnemyDescription();
void DrawLiveEnemyNumber(int x, int y, int number, int dimmed);
void InitializeLiveEnemyList();
void RenderLiveEnemyList(int step);
void RenderLiveEnemyViewer(int step, int transition);
void DrawLiveEnemyNavigation(int direction);
int UpdateLiveGazette();
int UpdateLiveGazetteScreen(std::uint8_t* phase);

// The menu framework's score screen: vs_menu9_exec and menuInput on `owned`
// instead of the module's statics and MENU9.PRG's program state, which it
// leaves untouched. The screen runs on `framework`'s State. BATTLE's cursor
// memory and the native bestiary snapshot are shared with the registered
// entries.
int UpdateLiveOwnedGazetteScreen(Framework::Context& framework,
                                 std::uint8_t& phase,
                                 GazetteScreenInstance& owned);

// Releases the native snapshot and any frame-owned text. The separate model
// preview owner must still be cancelled before its compatibility heap resets.
// The terminal's state and the snapshot are MENU9.PRG program state, which the
// program's reload ends (Framework::EndProgramState).
[[nodiscard]] bool ReleaseLiveGazetteEnemyData();

[[nodiscard]] std::uint64_t LiveGazetteTerminalRefusals() noexcept;
// The overview's rank label: MENU9's _rankText label of the catalog rank that
// ScoreScreen().character_rank names. A rank MENU9 has no label for (an
// authored rank ID, or no open catalog) gets an empty label, so the overview
// still opens; a label outside the table is empty and the overview refuses.
[[nodiscard]] GazetteText LiveRiskbreakerRankText();
[[nodiscard]] bool BeginLiveBestiary();
[[nodiscard]] bool FinishLiveBestiary();
[[nodiscard]] std::uint64_t LiveBestiaryGeneration();
[[nodiscard]] std::span<const GazetteEnemy> LiveBestiaryEnemies();
[[nodiscard]] std::string_view LiveBestiaryDescription();
[[nodiscard]] bool LiveBestiaryInformationVisible();
}  // namespace VS::Menu::Score
