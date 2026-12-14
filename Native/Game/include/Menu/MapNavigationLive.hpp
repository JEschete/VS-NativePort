#pragma once
// Hand-maintained (tools/port/owned.csv).
// Binds MapNavigation.hpp to the map terminal's open area (AreaScene.hpp):
// its rooms, vertices and NEXT order, the current room's minimap address and
// the room-change sound. The screen keeps its center offset and current
// room. A room outside the area is refused and logged.

#include <cstdint>
#include <optional>

#include "Menu/MapNavigation.hpp"

namespace VS::Menu::map {
class AreaScene;

void CenterSceneOnRoom(AreaScene& scene, std::int32_t room, MapPoint& center);
// Marks each room with its visit bit from the visit progress.
void RestoreSceneVisits(AreaScene& scene);
void SetSceneCenterTarget(const AreaScene& scene, std::int32_t room,
                          MapPoint& center);
void AnimateSceneCentering(AreaScene& scene, MapPoint& center);
void ScaleSceneRooms(AreaScene& scene, std::int32_t factor);
// Leaves the room Ashley is in (-1 when she is not in the area) in
// `current_scene_room`. A room without a minimap is refused and matches no
// room.
[[nodiscard]] std::int32_t SceneInitialRoom(const AreaScene& scene,
                                            std::int32_t& current_scene_room);
[[nodiscard]] std::optional<std::int32_t> SelectSceneRoom(
    const AreaScene& scene, std::int32_t current_room,
    std::int32_t search_forward);
}  // namespace VS::Menu::map
