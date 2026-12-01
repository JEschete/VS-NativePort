#pragma once
// Hand-maintained (tools/port/owned.csv).
// Binds MapNavigation.hpp to the generated map menu: the ARM scene buffer
// (VS::Battle::sceneBuffer, sized by kSceneArmFiles) or the room's
// minimap scene, centerPoint, currentRoomIndex,
// isCurrentScene and the legacy roomNamesTable. Owned Map navigation receives
// its center offset and room-name records from its screen instance. Each legacy
// entry keeps its original call shape. A scene that is neither buffer, a room
// record or vertex block outside it and a room index outside the scene are
// refused and logged, where the original reads or writes unchecked.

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
// A missing or empty minimap scene is refused and matches no room.
int LiveInitialRoomIndex(Field::MapScene* scene);
// A refused step leaves currentRoomIndex unchanged.
void LiveSelectAdjacentVisitedRoom(int search_forward);
void LiveSelectAdjacentVisitedRoomOwned(int search_forward,
                                        Field::MapRoomName* room_names);
}  // namespace VS::Menu::map
