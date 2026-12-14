// Hand-maintained (tools/port/owned.csv).
#include "Menu/MapNavigationLive.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "Audio/SfxLive.hpp"
#include "Core/Log.hpp"
#include "Field/MapLive.hpp"
#include "Field/MinimapScene.hpp"
#include "Field/MinimapSceneLive.hpp"
#include "Menu/AreaScene.hpp"
#include "Menu/MapNavigation.hpp"

namespace VS::Menu::map {
namespace {
std::uint64_t refusedCalls = 0;

void Refuse(std::string_view call, std::string_view reason) {
  if (std::has_single_bit(++refusedCalls)) {
    VS::Core::LogWarn("menu", "map navigation: {} refused: {} ({} refusals)",
                      call, reason, refusedCalls);
  }
}

[[nodiscard]] bool HasRoom(const AreaScene& scene, std::int32_t room) {
  return room >= 0 && static_cast<std::size_t>(room) < scene.Rooms().size();
}

class LiveMapNavigationHost final : public MapNavigationHost {
 public:
  void PlaySound(std::int32_t sound, std::int32_t volume) override {
    Audio::LivePlaySfxCentered(sound, volume);
  }
};
}  // namespace

// decomp: MENU5.PRG snapMapToRoom (src/MENU/MENU5.PRG/4D8.c:1516; was
// _snapMapToRoom).
void CenterSceneOnRoom(AreaScene& scene, std::int32_t room, MapPoint& center) {
  MapPoint target = center;
  if (!HasRoom(scene, room) ||
      !CenterOnRoom(scene.Vertices(), static_cast<std::size_t>(room), target)) {
    Refuse("CenterOnRoom", "room outside the area");
    return;
  }
  center = target;
}

// decomp: BATTLE.PRG vs_battle_setRoomsUnk0
// (src/BATTLE/BATTLE.PRG/146C.c:15884)
void RestoreSceneVisits(AreaScene& scene) {
  const std::vector<std::uint32_t> visits =
      Field::RestoreLiveSceneRoomVisits(scene.Area().rooms);
  const std::span<MapRoom> rooms = scene.Rooms();
  for (std::size_t room = 0; room < rooms.size() && room < visits.size();
       ++room) {
    rooms[room].visited = static_cast<std::int32_t>(visits[room]);
  }
}

// decomp: MENU5.PRG setCenterpoint (src/MENU/MENU5.PRG/4D8.c:1583; was
// _setCenterpoint).
void SetSceneCenterTarget(const AreaScene& scene, std::int32_t room,
                          MapPoint& center) {
  if (!HasRoom(scene, room)) {
    Refuse("SetRoomCenterTarget", "room outside the area");
    return;
  }
  center = RoomCenterOf(scene.Vertices()[static_cast<std::size_t>(room)]);
}

// decomp: MENU5.PRG smoothMapToCenterpoint (src/MENU/MENU5.PRG/4D8.c:1634; was
// _smoothMapToCenterpoint).
void AnimateSceneCentering(AreaScene& scene, MapPoint& center) {
  AnimateCentering(scene.Vertices(), center);
}

// decomp: MENU5.PRG scaleRoomVertices (src/MENU/MENU5.PRG/4D8.c:1733; was
// _scaleRoomVertices).
void ScaleSceneRooms(AreaScene& scene, std::int32_t factor) {
  ScaleRoomVertices(scene.Vertices(), factor);
}

// decomp: MENU5.PRG getCurrentRoomIndex (src/MENU/MENU5.PRG/4D8.c:1839; was
// _getCurrentRoomIndex).
std::int32_t SceneInitialRoom(const AreaScene& scene,
                              std::int32_t& current_scene_room) {
  const std::optional<Field::SceneRoomAddress> current =
      Field::LiveCurrentSceneRoomAddress();
  if (!current.has_value()) Refuse("InitialRoomIndex", "no minimap scene");
  const InitialRoom initial = InitialRoomOf(scene.Rooms(), current);
  current_scene_room = initial.current;
  return initial.selected;
}

// decomp: MENU5.PRG updateRoomIndex (src/MENU/MENU5.PRG/4D8.c:1867; was
// _updateRoomIndex).
std::optional<std::int32_t> SelectSceneRoom(const AreaScene& scene,
                                            std::int32_t current_room,
                                            std::int32_t search_forward) {
  LiveMapNavigationHost host;
  const auto selected = SelectAdjacentVisitedRoom(
      host, scene.Links(), scene.Rooms(), current_room, search_forward);
  if (!selected.has_value()) {
    Refuse("SelectAdjacentVisitedRoom",
           "a link leaves the rooms or no room is visited");
  }
  return selected;
}
}  // namespace VS::Menu::map
