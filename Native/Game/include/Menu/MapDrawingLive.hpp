#pragma once
// Hand-maintained (tools/port/owned.csv).
#include <cstdint>

// Binds MapDrawing.hpp to the generated map menu: the GTE projection and
// depth cue, the frame's primitive cursor and ordering table, the map
// markers (MapMarkersLive.hpp), text box 0, the button and caption glyphs
// and MENU5.PRG's area map state (Menu/Map.hpp). Legacy entries keep their
// original call shape; owned helpers receive screen state explicitly. A room
// outside the menu's loaded scene, a malformed room, a scene
// outside the state flags, an over-full label queue, an oversized backdrop
// and a primitive buffer or ordering-table entry without room are refused
// and logged, where the original reads or writes unchecked.

namespace VS::Field {
struct MapScene;
}  // namespace VS::Field

namespace VS::Menu::Framework {
struct Context;
}

namespace VS::Menu::map {
struct SceneMapView;

void LiveDrawVisitedRooms(Field::MapScene* scene);
// `context` is the owned screen's framework context for the labels' row.
void LiveDrawVisitedRoomsOwned(Field::MapScene* scene, const SceneMapView& view,
                               Framework::Context* context = nullptr);
// `room_data` must lie in the ARM scene the menu loaded or the current
// room's minimap scene; 1 when drawn, 0 otherwise.
int LiveDrawRoom(int room_index, void* room_data, int zone_id, int map_id);
void LiveDrawControlBackdrop(int x, int y, int w, int h);
void LiveDrawControls();
void LiveDrawControlsContext(Framework::Context& context);
void LiveDrawControlsOwned(Framework::Context* context, SceneMapView& view);
void LiveDrawCompass(int x, int y, int angle);
// Leaves the corners in the area map's compass_bounds (Menu/Map.hpp).
void LiveComputeCompassCorners(int center_x, int center_y, int width,
                               int height, int angle);
void LiveDrawLabels();
// Hides the legend (_drawUIControls' slide offset) and clears _renderRoom's
// projected vertex rows, which the original kept in the scratchpad. A MENU5
// reload restores only the slide offset: the workspace is not part of the
// program image.
void ResetMapDrawingLive();
}  // namespace VS::Menu::map
