#pragma once
// The status screen's module statics (src/MENU/MENU4.PRG/120.c). The
// terminal, actor-switching, limb and detail controllers' Live hosts load them
// into their typed frames and store the results back. The original compiled
// its char statics unsigned (-funsigned-char).
#include <cstddef>
#include <cstdint>

namespace VS::Menu::Status {  // NOLINT(readability-identifier-naming)
inline constexpr std::size_t kStatusStringWords = 1760;

// decomp: statusStrings (src/MENU/MENU4.PRG/120.c:25): halfword offsets, then
// the strings; ModuleData.cpp fills it from the disc.
extern std::uint16_t statusStrings[kStatusStringWords];

// The screen's preview, actor, animation and cursor statics, MENU4.PRG program
// state that its reload restarts: 120.c initializes all but the last two to
// zero, and those two are zeros in the program image.
struct StatusScreenState {
  // decomp: screenXPos (src/MENU/MENU4.PRG/120.c:515): the actor preview's yaw.
  std::int32_t screen_x_pos = 0;
  // decomp: screenYPos (src/MENU/MENU4.PRG/120.c:516): the actor preview's
  // pitch.
  std::int32_t screen_y_pos = 0;
  // decomp: previousActor (src/MENU/MENU4.PRG/120.c:517)
  std::int32_t previous_actor = 0;
  // decomp: selectedActor (src/MENU/MENU4.PRG/120.c:518): the shown actor's
  // slot plus one.
  std::int32_t selected_actor = 0;
  // decomp: drawBackgroundFirst (src/MENU/MENU4.PRG/120.c:519)
  std::int32_t draw_background_first = 0;
  // decomp: fadeScreen (src/MENU/MENU4.PRG/120.c:520)
  std::int32_t fade_screen = 0;
  // decomp: screenAnimationStep (src/MENU/MENU4.PRG/120.c:521)
  std::int32_t screen_animation_step = 0;
  // decomp: renderBasicStatsState (src/MENU/MENU4.PRG/120.c:522)
  std::uint8_t render_basic_stats_state = 0;
  // decomp: basicStatsAnimState (src/MENU/MENU4.PRG/120.c:523)
  std::uint8_t basic_stats_anim_state = 0;
  // decomp: basicStatsAnimDelay (src/MENU/MENU4.PRG/120.c:524)
  std::uint8_t basic_stats_anim_delay = 0;
  // decomp: initializedActor (src/MENU/MENU4.PRG/120.c:525)
  std::uint8_t initialized_actor = 0;
  // decomp: delayScreenUpdate (src/MENU/MENU4.PRG/120.c:571)
  std::uint8_t delay_screen_update = 0;
  // decomp: selectedElement (src/MENU/MENU4.PRG/120.c:958)
  std::uint8_t selected_element = 0;
  std::size_t first_limb = 0;
  // decomp: selectedStatRow (src/MENU/MENU4.PRG/120.c:2264)
  std::uint8_t selected_stat_row = 0;
};
[[nodiscard]] StatusScreenState& StatusScreen();
}  // namespace VS::Menu::Status
