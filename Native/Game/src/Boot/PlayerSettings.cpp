#include "Boot/PlayerSettings.hpp"

#include "Input/ControllerLive.hpp"

// Shared defaults from TITLE.PRG _initEnvironment,
// src/TITLE/TITLE.PRG/22C.c:4463. Title presentation and retained
// audio/vibration preferences stay with callers.
void VS::Boot::InitializePlayerSettings(void) {
  enum { kInitialMenuFlags = 0x2D8, kInitialMapMode = 3 };
  VS::Input::LiveSettings() = {};
  VS::Input::LiveSettings().menu_flags = kInitialMenuFlags;
  VS::Input::LiveSettings().information = 1;
  VS::Input::LiveSettings().simple_map = kInitialMapMode;
  VS::Input::LiveSettings().container_empty = 1;
  VS::Input::LiveSettings().ability_timing_display = 1;
  VS::Input::LiveSettings().cursor_memory = 1;
}
