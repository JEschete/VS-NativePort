#pragma once
// Hand-maintained (tools/port/owned.csv).
// Binds MapNavigation.hpp to the generated map menu: the ARM scene buffer
// (VS::Battle::sceneBuffer, sized by kSceneArmFiles, or the bound extent of
// the loaded ARM file), the current room's minimap address and the area
// map's center_point, current_room_index, is_current_scene and legacy
// room_names_table (Menu/Map.hpp). Owned Map navigation receives its center
// offset, current room and room-name records from its screen instance. Each
// legacy entry keeps its original call shape. A scene that is not the loaded
// ARM scene, a room record or vertex block outside it and a room index
// outside the scene are refused and logged, where the original reads or
// writes unchecked.

#include <optional>

#include "Menu/MapNavigation.hpp"

namespace VS::Field {
struct MapScene;
struct MapRoomName;
}  // namespace VS::Field

namespace VS::Menu::map {
void LiveMarkAllRoomsVisited(int* scene);
void LiveCenterOnRoom(Field::MapScene* scene, int room_id);
void LiveCenterOnRoomOwned(Field::MapScene* scene, int room_id,
                           MapPoint& center);
void LiveSetRoomCenterTarget(Field::MapScene* scene, int room_id);
void LiveSetRoomCenterTargetOwned(Field::MapScene* scene, int room_id,
                                  MapPoint& center);
void LiveAnimateCentering(Field::MapScene* scene);
void LiveAnimateCenteringOwned(Field::MapScene* scene, MapPoint& center);
void LiveScaleRoomVertices(Field::MapScene* scene, int factor);
// A room without a minimap is refused and matches no room.
int LiveInitialRoomIndex(Field::MapScene* scene);
// The owned result leaves the current-scene room match in caller state.
[[nodiscard]] std::int32_t LiveInitialRoomIndexOwned(
    Field::MapScene* scene, std::int32_t& current_scene_room);
// The legacy adapter reads and updates currentRoomIndex.
void LiveSelectAdjacentVisitedRoom(int search_forward);
// The owned step returns its selection and does not read or write
// currentRoomIndex.
[[nodiscard]] std::optional<std::int32_t> LiveSelectAdjacentVisitedRoomOwned(
    Field::MapScene* scene, std::int32_t current_room,
    std::int32_t search_forward, Field::MapRoomName* room_names);
}  // namespace VS::Menu::map
