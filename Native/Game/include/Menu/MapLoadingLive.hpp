#pragma once
// Hand-maintained (tools/port/owned.csv).
// Binds MapLoading.hpp to the generated map menu: the area chooser over
// VS::State::roomVisitProgress.area_flags, sceneRowIdMap, currentMapRow,
// mapNames and the framework's menu rows; the background over its own disc
// request and image; and the ARM scene map over VS::Battle::sceneBuffer and
// MapNavigationLive.hpp's room rules. Owned screens hold the loader view,
// room-name alias and initial ARM read; legacy entry points retain the module
// queue slot and view aliases. Each entry keeps the original call shape.
// Missing menu text or names, a name offset or scene outside its table, a
// missing disc request and a missing menu row are refused and logged, where the
// original reads or writes unchecked.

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
int LiveLoadSceneMap();
int LiveLoadSceneMapOwned(Framework::Context* context,
                          MapScreenInstance& screen);
int LiveUpdateAreaSelection(int initialize);
int LiveUpdateAreaSelectionContext(Framework::Context& context,
                                   MapScreenInstance& screen, int initialize);
// Cancel writes before freeing their buffers; false retains ownership.
// Call before a MENU5 reload or heap replacement, not after heap reset.
[[nodiscard]] bool DrainMapLoadingLive();
[[nodiscard]] bool DrainMapScreenLoadingLive(MapScreenInstance& screen);
// Requires successful drainage; restores the file-backed chooser/background
// controllers without touching progression, text or the active scene owner.
[[nodiscard]] bool ResetMapLoadingModuleData();
}  // namespace VS::Menu::map
