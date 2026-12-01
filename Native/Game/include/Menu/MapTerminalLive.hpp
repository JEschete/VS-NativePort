#pragma once

#include <cstdint>
#include <span>

#include "Menu/MapTerminal.hpp"

namespace VS::Content {
struct DiscQueueSlot;
}

namespace VS::Menu::map {
struct PendingSceneRead {
  VS::Content::DiscQueueSlot* request = nullptr;
  std::uint64_t generation = 0;
  void* destination = nullptr;
  DiscFileRange file{};
  bool read_completed = false;
};

struct MapScreenResources {
  void* background = nullptr;
  bool field_hidden = false;
  std::int32_t projection_x = 0;
  std::int32_t projection_y = 0;
};

struct MapScreenInstance {
  MapScreenInstance() = default;
  // Copying would duplicate live heap and queue ownership.
  MapScreenInstance(const MapScreenInstance&) = delete;
  MapScreenInstance& operator=(const MapScreenInstance&) = delete;
  MapScreenInstance(MapScreenInstance&&) = delete;
  MapScreenInstance& operator=(MapScreenInstance&&) = delete;

  MapScreenState screen;
  MapScreenResources resources;
  PendingSceneRead pending_scene;
  MapMenuState menu;
  bool menu_state_initialized = false;
  std::uint8_t step = 0;
};

void LiveDrawFrame();
void LiveApplyCamera();
void LiveDarkenBackground();
void LiveDrawPalingDistortion();
int LiveUpdateScreen(unsigned char* step);
int LiveUpdateOwnedScreen(MapScreenInstance& instance);
int LiveUpdateMapMenu();

[[nodiscard]] bool ReleaseMapScreenInstance(MapScreenInstance& instance);
// Drain before replacing the game heap or abandoning a map. Failed
// cancellation retains the destination and must block the caller's teardown.
[[nodiscard]] bool DrainMapTerminalLive();
[[nodiscard]] bool DrainMapTerminalLive(MapScreenInstance& instance);
// Completed MENU5 reload: drain owners, restore its physical image state.
// Progression, camera ownership outside MENU5, and immutable text survive.
[[nodiscard]] bool ResetMapTerminalModuleData();
// Cold session: additionally invalidate immutable cached caption bytes.
[[nodiscard]] bool ResetMapTerminalColdState();
[[nodiscard]] const MapScreenState& LiveMapScreenState() noexcept;
[[nodiscard]] std::span<const std::uint8_t> LiveMapPalingText();
[[nodiscard]] std::uint64_t MapTerminalLiveRefusalCount() noexcept;
}  // namespace VS::Menu::map
