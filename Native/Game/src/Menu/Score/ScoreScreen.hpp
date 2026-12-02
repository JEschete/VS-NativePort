#pragma once
// MENU9.PRG's score screen (src/MENU/MENU9.PRG/238.c): the Gazette's list
// rows, remembered list cursors and the screen's program state.
#include <array>
#include <cstddef>
#include <cstdint>

#include "Core/Gte.hpp"

namespace VS::Menu::Score {  // NOLINT(readability-identifier-naming)
// decomp: GazetteRow (src/MENU/MENU9.PRG/238.c:361-370; was _gazetteRow): one
// row of the Gazette's title, statistics and time trial lists. The original
// compiled its char fields unsigned (-funsigned-char).
struct ListRow {
  std::uint8_t selected = 0;
  // Title list: nonzero when the title is unlocked; the time trials set 1.
  std::uint8_t unlocked = 0;
  std::uint8_t animation_state = 0;
  std::uint8_t disabled = 0;
  std::int16_t x = 0;
  std::int16_t row_index = 0;
  // Text in the module's string tables (Records.hpp).
  std::uint8_t* title = nullptr;
  std::uint8_t* description = nullptr;
};

namespace screen_layout {
inline constexpr std::size_t kCursorMemoryBytes = 8;
}  // namespace screen_layout

// decomp: vs_battle_menu9CursorMemory_t (src/BATTLE/BATTLE.PRG/146C.h:791):
// the Gazette lists' remembered pages and rows, which BATTLE.PRG keeps while
// MENU9.PRG is unloaded.
struct CursorMemory {
  std::uint8_t title_page = 0;
  std::uint8_t title_row = 0;
  std::uint8_t encyclopaedia_page = 0;
  std::uint8_t encyclopaedia_row = 0;
  std::uint8_t record_time_page = 0;
  std::uint8_t record_time_row = 0;
  std::uint8_t gazette_page = 0;
  std::uint8_t gazette_row = 0;
};
static_assert(sizeof(CursorMemory) == screen_layout::kCursorMemoryBytes);

// The string tables' lengths in halfwords (ModuleData.cpp fills them).
inline constexpr std::size_t kMenuTextWords = 34;
inline constexpr std::size_t kRankTextWords = 192;
inline constexpr std::size_t kGazetteRowCount = 32;

// The score screen's statics, MENU9.PRG program state that its reload
// restarts: the program image holds zeros for all of them. The score screen
// recomputes the progress, rank and score fields on every entry
// (CalculateLiveProgress).
struct ScoreScreenState {
  // decomp: _menuState (src/MENU/MENU9.PRG/238.c:427)
  std::int32_t menu_state = 0;
  // decomp: _nextState (src/MENU/MENU9.PRG/238.c:608)
  std::int32_t next_state = 0;
  // decomp: _hideUi (src/MENU/MENU9.PRG/238.c:428)
  std::int32_t hide_ui = 0;
  // decomp: _buttonHeld (src/MENU/MENU9.PRG/238.c:1088)
  std::int32_t button_held = 0;
  // decomp: _selectedEnemy (src/MENU/MENU9.PRG/238.c:1091)
  std::int16_t selected_enemy = 0;
  // decomp: _enemySkipDelay (src/MENU/MENU9.PRG/238.c:1248)
  std::int16_t enemy_skip_delay = 0;
  // decomp: _enemyNavigationState (src/MENU/MENU9.PRG/238.c:1103)
  std::int32_t enemy_navigation_state = 0;
  // decomp: _rotationColor (src/MENU/MENU9.PRG/238.c:1127)
  std::int32_t rotation_color = 0;
  // decomp: _zoomColor (src/MENU/MENU9.PRG/238.c:1128)
  std::int32_t zoom_color = 0;
  // decomp: _cameraAngles (src/MENU/MENU9.PRG/238.c:579)
  VS::Core::Gte::SVECTOR camera_angles{};
  // decomp: _cameraDistance (src/MENU/MENU9.PRG/238.c:576)
  std::int32_t camera_distance = 0;
  // decomp: _cameraHeightOffset (src/MENU/MENU9.PRG/238.c:577)
  std::int16_t camera_height_offset = 0;
  // decomp: _initCameraDistance (src/MENU/MENU9.PRG/238.c:578)
  std::uint16_t init_camera_distance = 0;
  // decomp: _cameraPositionBackup (src/MENU/MENU9.PRG/238.c:463)
  VS::Core::Gte::VECTOR camera_position_backup{};
  // decomp: _cameraAnglesBackup (src/MENU/MENU9.PRG/238.c:466)
  VS::Core::Gte::VECTOR camera_angles_backup{};
  // decomp: _mapCompletion (src/MENU/MENU9.PRG/238.c:434)
  std::uint16_t map_completion = 0;
  // decomp: _openedChestCount (src/MENU/MENU9.PRG/238.c:446)
  std::uint16_t opened_chest_count = 0;
  // decomp: _clearCount (src/MENU/MENU9.PRG/238.c:454)
  std::uint16_t clear_count = 0;
  // decomp: _characterRank (src/MENU/MENU9.PRG/238.c:584)
  std::uint16_t character_rank = 0;
  // decomp: _score (src/MENU/MENU9.PRG/238.c:1701)
  std::uint32_t score = 0;
  // decomp: _gazetteRows (src/MENU/MENU9.PRG/238.c:924)
  std::array<ListRow, kGazetteRowCount> gazette_rows{};
};
[[nodiscard]] ScoreScreenState& ScoreScreen();

// decomp: _menuText (src/MENU/MENU9.PRG/238.c:1446)
extern std::uint16_t menuText[kMenuTextWords];
// decomp: _rankText (src/MENU/MENU9.PRG/238.c:584)
extern std::uint16_t rankText[kRankTextWords];
}  // namespace VS::Menu::Score
