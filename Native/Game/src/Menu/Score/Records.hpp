#pragma once
// MENU9.PRG's Gazette records (src/MENU/MENU9.PRG/238.c): the title,
// statistics and time trial string tables. The list rows, clear count and
// score are the score screen's program state (ScoreScreen.hpp).
#include <string_view>

#include "Content/ScoreText.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Score/ScoreScreen.hpp"

namespace VS::Menu::Score {  // NOLINT(readability-identifier-naming)
// decomp: _miscInfo (src/MENU/MENU9.PRG/238.c:1421)
// decomp: _statDescriptions (src/MENU/MENU9.PRG/238.c:2209)
// decomp: _statHeaders (src/MENU/MENU9.PRG/238.c:2208)
// decomp: _timeAttackDescriptions (src/MENU/MENU9.PRG/238.c:2477)
// decomp: _timeAttacks (src/MENU/MENU9.PRG/238.c:2475)
// decomp: _titleDescriptions (src/MENU/MENU9.PRG/238.c:1739)
// decomp: _titleText (src/MENU/MENU9.PRG/238.c:1738)
[[nodiscard]] std::string_view RecordText(std::string_view id);
[[nodiscard]] int RecordAdvance(Framework::Context& context,
                                std::string_view id);
[[nodiscard]] Framework::MenuRow* RecordLabel(
    Framework::Context& context, const Framework::RowPlacement& placement,
    std::string_view id, int width = 0, int indent = 0);
[[nodiscard]] bool RecordHelp(std::string_view id);
}  // namespace VS::Menu::Score
