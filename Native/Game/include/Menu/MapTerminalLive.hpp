#pragma once
// Binds MapTerminal.hpp to the menu framework: each map screen owns its
// background, its open area (AreaScene.hpp) and the area it switches to.

#include <array>
#include <cstdint>
#include <optional>
#include <span>

#include "Content/DiscQueue.hpp"
#include "Menu/AreaScene.hpp"
#include "Menu/MapTerminal.hpp"

namespace VS::Content {
struct DiscQueueSlot;
}

namespace VS::Menu::Framework {
struct Context;
template <class T>
class OwnedScreen;
}  // namespace VS::Menu::Framework

namespace VS::Menu::map {
struct MapBackgroundLoad {
  VS::Content::DiscFile file{};
  VS::Content::DiscQueueSlot* request = nullptr;
  std::uint64_t generation = 0;
  void* image = nullptr;
  std::int32_t step = 0;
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
  ~MapScreenInstance() = default;

  MapScreenState screen;
  MapScreenResources resources;
  MapMenuState menu;
  AreaSelection area_selection;
  std::array<std::int32_t, kSceneCount> scene_rows{};
  std::int32_t current_map_row = -1;
  MapBackgroundLoad background_load;
  // The shown area and the one the area chooser opened beside it.
  std::optional<AreaScene> scene;
  std::optional<AreaScene> pending_scene;
  bool menu_state_initialized = false;
  std::uint8_t step = 0;
};

void LiveApplyCamera();
void LiveDarkenBackground();
void LiveDrawPalingDistortion();
int LiveUpdateOwnedScreen(MapScreenInstance& instance);
int RunLiveScreen(Framework::Context& context,
                  Framework::OwnedScreen<MapScreenInstance>& screen,
                  int state_index);

[[nodiscard]] bool ReleaseMapScreenInstance(MapScreenInstance& instance);
[[nodiscard]] bool ReleaseMapScreenInstance(MapScreenInstance& instance,
                                            Framework::Context& context);
// Drain before replacing the game heap or abandoning a map. Failed
// cancellation retains the destination and must block the caller's teardown.
[[nodiscard]] bool DrainMapTerminalLive();
[[nodiscard]] bool DrainMapTerminalLive(MapScreenInstance& instance);
// Cold session: drain the legacy background, end MENU5.PRG's program state
// (as its reload does) and invalidate the cached caption bytes.
[[nodiscard]] bool ResetMapTerminalColdState();
[[nodiscard]] std::span<const std::uint8_t> LiveMapPalingText();
[[nodiscard]] std::uint64_t MapTerminalLiveRefusalCount() noexcept;
}  // namespace VS::Menu::map
