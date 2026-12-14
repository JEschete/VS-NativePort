#pragma once
// Hand-maintained (tools/port/owned.csv).
// Binds MapLoading.hpp to the generated map menu: the area chooser over
// VS::State::roomVisitProgress.area_flags, the area map's scene rows and
// current row (Menu/Map.hpp), mapNames and the framework's menu rows; the
// background over its own disc request and image; and the area map over the
// content catalog (AreaScene.hpp) and MapNavigationLive.hpp's room rules.
// Owned screens hold the loader view and the open area; legacy entry points
// keep their background and chooser in MENU5.PRG program state, which a
// reload drains and restarts. Each entry keeps the original call shape.
// Missing menu text or names, a name offset or scene outside its table, a
// missing disc request and a missing menu row are refused and logged, where the
// original reads or writes unchecked.

#include <cstdint>
#include <optional>

#include "Menu/AreaScene.hpp"

namespace VS::Menu::map {
struct SceneMapView;
struct MapScreenInstance;
}  // namespace VS::Menu::map

namespace VS::Menu::Framework {
struct Context;
}

namespace VS::Menu::map {
// Shared by the loader and terminal; callbacks can update the same view.
[[nodiscard]] SceneMapView ReadLiveMapView();
void WriteLiveMapView(const SceneMapView& view);
void LiveConfigureAreaList(int row_count, int current_map, char* menu_text[]);
int LivePollAreaSelection();
void LiveShowAreaName(char* map_name, char font_color);
void LiveShowAreaNameContext(Framework::Context& context, int scene,
                             char font_color);
void LivePollMenuReady();
// The background's image is freed once; later calls in the shown step log
// the repeated free the original made and still return 1.
int LiveLoadBackground(int begin_background_load);
int LiveLoadBackgroundContext(Framework::Context& context,
                              MapScreenInstance& screen,
                              int begin_background_load);
// Area `scene` from the loaded data's catalog; refused and logged when the
// scene, the data or its area is missing.
[[nodiscard]] std::optional<AreaScene> OpenLiveAreaScene(std::int32_t scene);
int LiveLoadSceneMapOwned(Framework::Context* context,
                          MapScreenInstance& screen);
int LiveUpdateAreaSelection(int initialize);
// The area chooser over `screen`'s selection and rows, drawn through
// `context` or, without one, the legacy menu rows.
int LiveUpdateOwnedAreaSelection(Framework::Context* context,
                                 MapScreenInstance& screen, int initialize);
// Cancel writes before freeing their buffers; false retains ownership.
// Call before a MENU5 reload or heap replacement, not after heap reset.
[[nodiscard]] bool DrainMapLoadingLive();
[[nodiscard]] bool DrainMapScreenLoadingLive(MapScreenInstance& screen);
}  // namespace VS::Menu::map
