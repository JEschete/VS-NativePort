#pragma once
// MENU5.PRG's area map state and tables (src/MENU/MENU5.PRG/4D8.c). The map
// terminal, loading, navigation, drawing and marker bindings (Map*Live.cpp)
// share them as the original's functions did; ModuleData.cpp fills the three
// name tables from the module image.
#include <array>
#include <cstddef>
#include <cstdint>

#include "Content/DiscQueue.hpp"
#include "Core/Math/Matrix.hpp"
#include "Field/MinimapScene.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/MapDrawing.hpp"
#include "Menu/MapLoading.hpp"
#include "Menu/MapMarkers.hpp"

namespace VS::Menu::map {
// The module's string tables: halfword offsets, then the strings.
inline constexpr std::size_t kMapNameWords = 282;
inline constexpr std::size_t kConnectingMapWords = 320;
inline constexpr std::size_t kDoorNameWords = 522;

// decomp: sceneArmFiles (src/MENU/MENU5.PRG/4D8.c:380): each scene's ARM map.
extern const VS::Content::DiscFile kSceneArmFiles[kSceneCount];
using AshleyBrightness = std::array<std::int32_t, kAshleyBrightnessSteps>;
// decomp: ashleyIconBrightness (src/MENU/MENU5.PRG/4D8.c:413): the position
// marker's pulse, one colour word per step.
inline constexpr AshleyBrightness kAshleyIconBrightness{
    0x00404040, 0x00505050, 0x00606060, 0x00707070, 0x00808080, 0x00808080,
    0x00808080, 0x00808080, 0x00808080, 0x00808080, 0x00808080, 0x00808080,
    0x00707070, 0x00606060, 0x00505050, 0x00404040,
};
// decomp: mapNames (src/MENU/MENU5.PRG/4D8.c:421)
extern std::uint16_t mapNames[kMapNameWords];
// decomp: connectingMaps (src/MENU/MENU5.PRG/4D8.c:902)
extern std::uint16_t connectingMaps[kConnectingMapWords];
// decomp: doors (src/MENU/MENU5.PRG/4D8.c:905)
extern std::uint16_t doors[kDoorNameWords];

// The area map's statics, MENU5.PRG program state that its reload restarts:
// the program image holds currentMapRow's -1 and zeros for the rest.
struct AreaMapState {
  // decomp: currentMapRow (src/MENU/MENU5.PRG/4D8.c:128): -1 until an area row
  // is chosen.
  std::int32_t current_map_row = -1;
  // decomp: menuState (src/MENU/MENU5.PRG/4D8.c:425)
  std::int32_t menu_state = 0;
  // decomp: currentRoomIndex (src/MENU/MENU5.PRG/4D8.c:426)
  std::int32_t current_room_index = 0;
  // decomp: backgroundBrightness (src/MENU/MENU5.PRG/4D8.c:427)
  std::int32_t background_brightness = 0;
  // decomp: menuFramesCounter (src/MENU/MENU5.PRG/4D8.c:428)
  std::int32_t menu_frames_counter = 0;
  // decomp: geomOffsetX (src/MENU/MENU5.PRG/4D8.c:429)
  std::int32_t geom_offset_x = 0;
  // decomp: geomOffsetY (src/MENU/MENU5.PRG/4D8.c:430)
  std::int32_t geom_offset_y = 0;
  // decomp: isCurrentScene (src/MENU/MENU5.PRG/4D8.c:431)
  std::int32_t is_current_scene = 0;
  // decomp: cameraDistance (src/MENU/MENU5.PRG/4D8.c:432)
  std::int32_t camera_distance = 0;
  // decomp: currentScene (src/MENU/MENU5.PRG/4D8.c:433)
  std::int32_t current_scene = 0;
  // decomp: chosenMap (src/MENU/MENU5.PRG/4D8.c:434)
  std::int32_t chosen_map = 0;
  // decomp: isPaling (src/MENU/MENU5.PRG/4D8.c:435)
  std::int32_t is_paling = 0;
  // decomp: triggerHideUi (src/MENU/MENU5.PRG/4D8.c:436)
  std::int32_t trigger_hide_ui = 0;
  // decomp: currentSceneRow (src/MENU/MENU5.PRG/4D8.c:437)
  std::int32_t current_scene_row = 0;
  // decomp: hideUi (src/MENU/MENU5.PRG/4D8.c:438)
  std::int32_t hide_ui = 0;
  // decomp: roomNamesTable (src/MENU/MENU5.PRG/4D8.c:439)
  Field::MapRoomName* room_names_table = nullptr;
  // decomp: menuCommandsState (src/MENU/MENU5.PRG/4D8.c:440)
  std::int16_t menu_commands_state = 0;
  // decomp: uiAnimationState (src/MENU/MENU5.PRG/4D8.c:441)
  std::int16_t ui_animation_state = 0;
  // decomp: cameraAngles (src/MENU/MENU5.PRG/4D8.c:443)
  VS::Core::Math::SVECTOR camera_angles{};
  // decomp: cameraPos (src/MENU/MENU5.PRG/4D8.c:444)
  VS::Core::Math::SVECTOR camera_pos{};
  // decomp: centerPoint (src/MENU/MENU5.PRG/4D8.c:445)
  VS::Core::Math::SVECTOR center_point{};
  // decomp: sceneCdQueueSlot (src/MENU/MENU5.PRG/4D8.c:446)
  VS::Content::DiscQueueSlot* scene_cd_queue_slot = nullptr;
  // decomp: armFileBuff (src/MENU/MENU5.PRG/4D8.c:447)
  void* arm_file_buff = nullptr;
  // decomp: sceneRowIdMap (src/MENU/MENU5.PRG/4D8.c:448)
  std::array<std::int32_t, kSceneCount> scene_row_id_map{};
  // decomp: quitState (src/MENU/MENU5.PRG/4D8.c:449)
  std::int32_t quit_state = 0;
  // decomp: mapLabelY (src/MENU/MENU5.PRG/4D8.c:450)
  std::int32_t map_label_y = 0;
  // decomp: compassBounds (src/MENU/MENU5.PRG/4D8.c:1069): the compass
  // needle's last corners.
  std::array<CompassPoint, kQuadCorners> compass_bounds{};
  // decomp: mapLabels (src/MENU/MENU5.PRG/4D8.c:1074)
  std::array<MapLabel, kMapLabelCapacity> map_labels{};
  // decomp: mapLabelCount (src/MENU/MENU5.PRG/4D8.c:1081)
  std::int32_t map_label_count = 0;
  // The legend's slide offset (uiXOffset), which _drawUIControls moves.
  std::int32_t legend_offset = 0;
  // The view _setCamera last built, which the rooms project through.
  Core::Math::Transform3 camera_transform{};
};
[[nodiscard]] AreaMapState& AreaMap();

// decomp: iconRects (src/MENU/MENU5.PRG/4D8.c:2158): the feature icons'
// texture rectangles.
inline constexpr std::array<MarkerRect, 4> kIconRects{{
    {.x = 104, .y = 144, .w = 18, .h = 8},
    {.x = 144, .y = 216, .w = 44, .h = 7},
    {.x = 128, .y = 56, .w = 22, .h = 8},
    {.x = 218, .y = 144, .w = 36, .h = 8},
}};
// decomp: D_80108D04 (src/MENU/MENU5.PRG/4D8.c:2160): the door-state
// marker's upper rectangle for each of its two variants.
inline constexpr std::array<MarkerRect, 2> kDoorMarkerUpperRects{{
    {.x = 160, .y = 144, .w = 16, .h = 16},
    {.x = 176, .y = 144, .w = 16, .h = 16},
}};
// decomp: D_80108D14 (src/MENU/MENU5.PRG/4D8.c:2161): the door-state
// marker's lower rectangle for each of its two variants.
inline constexpr std::array<MarkerRect, 2> kDoorMarkerLowerRects{{
    {.x = 192, .y = 144, .w = 26, .h = 8},
    {.x = 216, .y = 160, .w = 39, .h = 8},
}};
}  // namespace VS::Menu::map
