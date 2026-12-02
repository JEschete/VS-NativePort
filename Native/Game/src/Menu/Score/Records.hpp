#pragma once
// MENU9.PRG's Gazette records (src/MENU/MENU9.PRG/238.c): the title,
// statistics and time trial string tables. The list rows, clear count and
// score are the score screen's program state (ScoreScreen.hpp).
#include <cstddef>
#include <cstdint>

#include "Menu/Score/ScoreScreen.hpp"

namespace VS::Menu::Score {  // NOLINT(readability-identifier-naming)
// The string tables' lengths in halfwords (ModuleData.cpp fills them).
inline constexpr std::size_t kMiscInfoWords = 1646;
inline constexpr std::size_t kStatDescriptionWords = 460;
inline constexpr std::size_t kStatHeaderWords = 274;
inline constexpr std::size_t kTimeAttackDescriptionWords = 232;
inline constexpr std::size_t kTimeAttackWords = 58;
inline constexpr std::size_t kTitleDescriptionWords = 784;
inline constexpr std::size_t kTitleTextWords = 364;

// decomp: _miscInfo (src/MENU/MENU9.PRG/238.c:1421)
extern std::uint16_t miscInfo[kMiscInfoWords];
// decomp: _statDescriptions (src/MENU/MENU9.PRG/238.c:2209)
extern std::uint16_t statDescriptions[kStatDescriptionWords];
// decomp: _statHeaders (src/MENU/MENU9.PRG/238.c:2208)
extern std::uint16_t statHeaders[kStatHeaderWords];
// decomp: _timeAttackDescriptions (src/MENU/MENU9.PRG/238.c:2477)
extern std::uint16_t timeAttackDescriptions[kTimeAttackDescriptionWords];
// decomp: _timeAttacks (src/MENU/MENU9.PRG/238.c:2475)
extern std::uint16_t timeAttacks[kTimeAttackWords];
// decomp: _titleDescriptions (src/MENU/MENU9.PRG/238.c:1739)
extern std::uint16_t titleDescriptions[kTitleDescriptionWords];
// decomp: _titleText (src/MENU/MENU9.PRG/238.c:1738)
extern std::uint16_t titleText[kTitleTextWords];
}  // namespace VS::Menu::Score
