#pragma once
// Hand-maintained (tools/port/owned.csv).
#include <cstdint>

// Binds MapDrawing.hpp to the generated map menu: the GTE projection and
// depth cue, the frame's primitive cursor and ordering table, the map
// markers (MapMarkersLive.hpp), text box 0, the button and caption glyphs
// and MENU5.PRG's area map state (Menu/Map.hpp). Legacy entries keep their
// original call shape; owned helpers receive screen state and the open area
// (AreaScene.hpp) explicitly. A room outside the open area, a room index
// naming no vertex, a scene outside the state flags, an over-full label
// queue, an oversized backdrop and a primitive buffer or ordering-table entry
// without room are refused and logged, where the original reads or writes
// unchecked.

namespace VS::Menu::Framework {
struct Context;
}

namespace VS::Menu::map {
class AreaScene;
struct SceneMapView;

// `context` is the owned screen's framework context for the labels' row.
void LiveDrawVisitedRoomsOwned(const AreaScene& scene, const SceneMapView& view,
                               Framework::Context* context = nullptr);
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
