#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Content/AreaMap.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/MinimapScene.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/AreaScene.hpp"
#include "Menu/Map.hpp"
#include "Menu/MapNavigation.hpp"
#include "Menu/MapNavigationLive.hpp"
#include "TestSupport/AreaScenes.hpp"
#include "TestSupport/RoomInstances.hpp"

using VS::Core::Math::SVECTOR;

namespace {
namespace nav = VS::Menu::map;
using nav::MapPoint;
using nav::MapRoom;
using nav::MapVertex;
using nav::RoomLink;
using nav::RoomVertices;

class FakeMapNavigationHost final : public nav::MapNavigationHost {
 public:
  void PlaySound(std::int32_t sound, std::int32_t volume) override {
    sounds.push_back({sound, volume});
  }
  std::vector<std::array<std::int32_t, 2>> sounds;
};

TEST_CASE("Marking every room visited sets each visited word to 1",
          "[map-navigation]") {
  std::array<MapRoom, 3> rooms{{{.visited = 0, .zone_id = 1, .map_id = 2},
                                {.visited = -5, .zone_id = 3, .map_id = 4},
                                {.visited = 1, .zone_id = 5, .map_id = 6}}};
  nav::MarkAllRoomsVisited(rooms);
  CHECK(rooms[0] == MapRoom{.visited = 1, .zone_id = 1, .map_id = 2});
  CHECK(rooms[1] == MapRoom{.visited = 1, .zone_id = 3, .map_id = 4});
  CHECK(rooms[2].visited == 1);
  nav::MarkAllRoomsVisited({});
}

TEST_CASE("A room center rounds its half sums toward zero and keeps the floor",
          "[map-navigation]") {
  const std::array<MapVertex, 3> vertices{{{.x = -3, .y = 10, .z = 4},
                                           {.x = 0, .y = -20, .z = -7},
                                           {.x = 1, .y = 30, .z = 3}}};
  // x: (-3 + 1) / 2 = -1. z: (-7 + 4) / 2 = -1.5, rounded to -1.
  CHECK(nav::RoomCenterOf(vertices) == MapPoint{.x = -1, .y = 30, .z = -1});
  const std::array<MapVertex, 2> odd{
      {{.x = 2, .y = 0, .z = 0x7FFF}, {.x = 5, .y = -1, .z = 0x7FFF}}};
  CHECK(nav::RoomCenterOf(odd) == MapPoint{.x = 3, .y = 0, .z = 0x7FFF});
  const std::array<MapVertex, 2> extremes{
      {{.x = -0x8000, .y = -0x8000, .z = -0x8000},
       {.x = 0x7FFF, .y = -0x8000, .z = -0x8000}}};
  CHECK(nav::RoomCenterOf(extremes) ==
        MapPoint{.x = 0, .y = -0x8000, .z = -0x8000});
}

TEST_CASE("A room without vertices centers on the empty box",
          "[map-navigation]") {
  CHECK(nav::RoomCenterOf({}) == MapPoint{.x = 0, .y = -0x8000, .z = 0});
}

TEST_CASE("Centering on a room moves every room and clears the center",
          "[map-navigation]") {
  std::vector<MapVertex> first{{.x = 10, .y = 4, .z = -6},
                               {.x = 20, .y = 8, .z = 6}};
  std::vector<MapVertex> second{{.x = -0x8000, .y = 0, .z = 0x7FFF}};
  const std::array<RoomVertices, 2> rooms{first, second};
  MapPoint center{.x = 9, .y = 9, .z = 9};
  REQUIRE(nav::CenterOnRoom(rooms, 0, center));
  CHECK(center == MapPoint{});
  CHECK(first[0] == MapVertex{.x = -5, .y = -4, .z = -6});
  CHECK(first[1] == MapVertex{.x = 5, .y = 0, .z = 6});
  // -0x8000 - 15 wraps to 0x7FF1.
  CHECK(second[0] == MapVertex{.x = 0x7FF1, .y = -8, .z = 0x7FFF});
}

TEST_CASE("Centering on a room outside the map changes nothing",
          "[map-navigation]") {
  std::vector<MapVertex> only{{.x = 1, .y = 2, .z = 3}};
  const std::array<RoomVertices, 1> rooms{only};
  MapPoint center{.x = 4, .y = 5, .z = 6};
  CHECK_FALSE(nav::CenterOnRoom(rooms, 1, center));
  CHECK(center == MapPoint{.x = 4, .y = 5, .z = 6});
  CHECK(only[0] == MapVertex{.x = 1, .y = 2, .z = 3});
}

TEST_CASE("The centering step takes the remainder 8 or an eighth",
          "[map-navigation]") {
  CHECK(nav::CenteringStepOf({.x = 7, .y = -7, .z = 0}) ==
        MapPoint{.x = 7, .y = -7, .z = 0});
  CHECK(nav::CenteringStepOf({.x = 8, .y = -8, .z = 128}) ==
        MapPoint{.x = 8, .y = -8, .z = 8});
  CHECK(nav::CenteringStepOf({.x = -128, .y = 129, .z = -129}) ==
        MapPoint{.x = -8, .y = 16, .z = -16});
  CHECK(nav::CenteringStepOf({.x = -0x8000, .y = 0x7FFF, .z = -135}) ==
        MapPoint{.x = -0x1000, .y = 0xFFF, .z = -16});
}

TEST_CASE("Animating the centering moves the map one step toward the center",
          "[map-navigation]") {
  std::vector<MapVertex> room{{.x = 100, .y = -0x8000, .z = 0}};
  const std::array<RoomVertices, 1> rooms{room};
  MapPoint center{.x = 200, .y = 3, .z = -20};
  nav::AnimateCentering(rooms, center);
  CHECK(center == MapPoint{.x = 175, .y = 0, .z = -12});
  CHECK(room[0] == MapVertex{.x = 75, .y = 0x7FFD, .z = 8});
  MapPoint done{};
  nav::AnimateCentering(rooms, done);
  CHECK(done == MapPoint{});
  CHECK(room[0] == MapVertex{.x = 75, .y = 0x7FFD, .z = 8});
}

TEST_CASE("Scaling keeps each product's low halfword", "[map-navigation]") {
  std::vector<MapVertex> room{{.x = 0x2000, .y = -3, .z = 0x4001},
                              {.x = -0x8000, .y = 1, .z = 0}};
  const std::array<RoomVertices, 1> rooms{room};
  nav::ScaleRoomVertices(rooms, 4);
  CHECK(room[0] == MapVertex{.x = -0x8000, .y = -12, .z = 4});
  CHECK(room[1] == MapVertex{.x = 0, .y = 4, .z = 0});
  nav::ScaleRoomVertices(rooms, -0x10001);
  CHECK(room[0] == MapVertex{.x = -0x8000, .y = 12, .z = -4});
}

TEST_CASE("The initial room prefers Ashley's room then the first visited",
          "[map-navigation]") {
  const std::array<MapRoom, 4> rooms{
      {{.visited = 0, .zone_id = 1, .map_id = 1},
       {.visited = 1, .zone_id = 1, .map_id = 2},
       {.visited = 1, .zone_id = 2, .map_id = 3},
       {.visited = 0, .zone_id = 2, .map_id = 3}}};
  using VS::Field::SceneRoomAddress;
  CHECK(nav::InitialRoomOf(rooms, SceneRoomAddress{2, 3}) ==
        nav::InitialRoom{.selected = 2, .current = 2});
  CHECK(nav::InitialRoomOf(rooms, SceneRoomAddress{1, 3}) ==
        nav::InitialRoom{.selected = 1, .current = -1});
  CHECK(nav::InitialRoomOf(rooms, std::nullopt) ==
        nav::InitialRoom{.selected = 1, .current = -1});
  const std::array<MapRoom, 1> unvisited{{{.visited = 0}}};
  CHECK(nav::InitialRoomOf(unvisited, SceneRoomAddress{5, 5}) ==
        nav::InitialRoom{.selected = 0, .current = -1});
  CHECK(nav::InitialRoomOf({}, SceneRoomAddress{0, 0}) ==
        nav::InitialRoom{.selected = 0, .current = -1});
}

TEST_CASE("Stepping rooms follows the links to the next visited room",
          "[map-navigation]") {
  const std::array<RoomLink, 4> links{{{.previous = 3, .next = 1},
                                       {.previous = 0, .next = 2},
                                       {.previous = 1, .next = 3},
                                       {.previous = 2, .next = 0}}};
  const std::array<MapRoom, 4> rooms{
      {{.visited = 1}, {.visited = 0}, {.visited = 0}, {.visited = 2}}};
  FakeMapNavigationHost host;
  const auto forward = nav::SelectAdjacentVisitedRoom(host, links, rooms, 0, 1);
  REQUIRE(forward.has_value());
  CHECK(*forward == 3);
  const auto backward =
      nav::SelectAdjacentVisitedRoom(host, links, rooms, 3, 0);
  REQUIRE(backward.has_value());
  CHECK(*backward == 0);
  CHECK(host.sounds ==
        std::vector<std::array<std::int32_t, 2>>{{0x7E, 0xB}, {0x7E, 0xB}});
}

TEST_CASE("Stepping back to the same room plays no sound", "[map-navigation]") {
  const std::array<RoomLink, 2> links{
      {{.previous = 0, .next = 1}, {.previous = 0, .next = 0}}};
  const std::array<MapRoom, 2> rooms{{{.visited = 1}, {.visited = 0}}};
  FakeMapNavigationHost host;
  const auto selected =
      nav::SelectAdjacentVisitedRoom(host, links, rooms, 0, 1);
  REQUIRE(selected.has_value());
  CHECK(*selected == 0);
  const auto self = nav::SelectAdjacentVisitedRoom(host, links, rooms, 0, -1);
  REQUIRE(self.has_value());
  CHECK(*self == 0);
  CHECK(host.sounds.empty());
}

TEST_CASE("Stepping rooms refuses broken links and unvisited cycles",
          "[map-navigation]") {
  const std::array<RoomLink, 2> links{
      {{.previous = -1, .next = 1}, {.previous = 0, .next = 0}}};
  const std::array<MapRoom, 2> unvisited{{{.visited = 0}, {.visited = 0}}};
  FakeMapNavigationHost host;
  CHECK_FALSE(
      nav::SelectAdjacentVisitedRoom(host, links, unvisited, 0, 1).has_value());
  const std::array<MapRoom, 2> visited{{{.visited = 1}, {.visited = 1}}};
  CHECK_FALSE(
      nav::SelectAdjacentVisitedRoom(host, links, visited, 0, 0).has_value());
  CHECK_FALSE(
      nav::SelectAdjacentVisitedRoom(host, links, visited, 2, 1).has_value());
  CHECK_FALSE(
      nav::SelectAdjacentVisitedRoom(host, links, visited, -1, 1).has_value());
  CHECK(host.sounds.empty());
}

using VS::test_support::OpenArea;
using VS::test_support::TestArea;
using VS::test_support::TestAreaRoom;

// Room 0 has the vertices (10, 4, -6) and (20, 8, 6), room 1 (100, 0, 0).
nav::AreaScene TwoRoomArea() {
  return OpenArea(TestArea(
      1, {TestAreaRoom(1, 0,
                       {{.x = 10, .y = 4, .z = -6}, {.x = 20, .y = 8, .z = 6}}),
          TestAreaRoom(1, 1, {{.x = 100, .y = 0, .z = 0}})}));
}

MapVertex VertexAt(const nav::AreaScene& scene, std::size_t room,
                   std::size_t vertex) {
  return scene.Vertices()[room][vertex];
}

// Restores the map globals a test changes.
struct LiveMapState {
  LiveMapState()
      : center(nav::AreaMap().center_point),
        room(nav::AreaMap().current_room_index),
        current(nav::AreaMap().is_current_scene) {}
  LiveMapState(const LiveMapState&) = delete;
  LiveMapState& operator=(const LiveMapState&) = delete;
  LiveMapState(LiveMapState&&) = delete;
  LiveMapState& operator=(LiveMapState&&) = delete;
  ~LiveMapState() {
    nav::AreaMap().center_point = center;
    nav::AreaMap().current_room_index = room;
    nav::AreaMap().is_current_scene = current;
  }

  SVECTOR center;
  int room;
  int current;
};

TEST_CASE("The live map centers on an open area's room",
          "[map-navigation][map-navigation-live]") {
  nav::AreaScene scene = TwoRoomArea();
  MapPoint center{.x = 1, .y = 2, .z = 3};
  nav::SetSceneCenterTarget(scene, 1, center);
  CHECK(center == MapPoint{.x = 100, .y = 0, .z = 0});

  nav::CenterSceneOnRoom(scene, 0, center);
  CHECK(center == MapPoint{});
  CHECK(VertexAt(scene, 0, 0) == MapVertex{.x = -5, .y = -4, .z = -6});
  CHECK(VertexAt(scene, 1, 0) == MapVertex{.x = 85, .y = -8, .z = 0});
}

TEST_CASE("The live map eases and scales an open area",
          "[map-navigation][map-navigation-live]") {
  nav::AreaScene scene = TwoRoomArea();
  MapPoint remaining{.x = 15, .y = 0, .z = 0};
  nav::AnimateSceneCentering(scene, remaining);
  CHECK(remaining == MapPoint{.x = 7, .y = 0, .z = 0});
  CHECK(VertexAt(scene, 1, 0) == MapVertex{.x = 92, .y = 0, .z = 0});

  nav::ScaleSceneRooms(scene, 4);
  CHECK(VertexAt(scene, 1, 0) == MapVertex{.x = 368, .y = 0, .z = 0});
}

TEST_CASE("The live map refuses rooms outside the open area",
          "[map-navigation][map-navigation-live]") {
  nav::AreaScene scene =
      OpenArea(TestArea(1, {TestAreaRoom(1, 0, {{.x = 10, .y = 4, .z = -6}})}));
  MapPoint center{.x = 1, .y = 2, .z = 3};
  nav::CenterSceneOnRoom(scene, 1, center);
  nav::SetSceneCenterTarget(scene, -1, center);
  CHECK(center == MapPoint{.x = 1, .y = 2, .z = 3});
  CHECK(VertexAt(scene, 0, 0) == MapVertex{.x = 10, .y = 4, .z = -6});
}

TEST_CASE("The live initial room matches the room's first minimap record",
          "[map-navigation][map-navigation-live]") {
  const LiveMapState state;
  // The current room is zone 7 map 9 (slot 8), the area's third room.
  const VS::test_support::ScopedRoomInstance room(
      VS::test_support::MinimapRoomAt(7, 8));
  nav::AreaScene scene = OpenArea(TestArea(
      1, {TestAreaRoom(7, 7), TestAreaRoom(1, 0), TestAreaRoom(7, 8)}));
  scene.Rooms()[1].visited = 1;
  nav::AreaMap().is_current_scene = 5;
  std::int32_t current_scene_room = 6;
  CHECK(nav::SceneInitialRoom(scene, current_scene_room) == 2);
  CHECK(current_scene_room == 2);
  CHECK(nav::AreaMap().is_current_scene == 5);

  // The minimap's first room moves to map 4, which the area lacks.
  room.Minimap().front().slot = 3;
  CHECK(nav::SceneInitialRoom(scene, current_scene_room) == 1);
  CHECK(current_scene_room == -1);

  room.Minimap().clear();
  current_scene_room = 5;
  CHECK(nav::SceneInitialRoom(scene, current_scene_room) == 1);
  CHECK(current_scene_room == -1);
}

TEST_CASE("The live room step follows the area's NEXT order",
          "[map-navigation][map-navigation-live]") {
  std::vector<VS::Content::AreaMapRoom> rooms{
      TestAreaRoom(1, 0), TestAreaRoom(1, 1), TestAreaRoom(1, 2)};
  rooms[0].next = 1;
  rooms[1].next = 2;
  rooms[2].next = 0;
  nav::AreaScene scene = OpenArea(TestArea(1, std::move(rooms)));
  CHECK(scene.Links()[0].previous == 2);
  CHECK(scene.Links()[0].next == 1);
  scene.Rooms()[0].visited = 1;
  scene.Rooms()[2].visited = 1;
  CHECK(nav::SelectSceneRoom(scene, 0, 1) == std::optional<std::int32_t>{2});
  CHECK(nav::SelectSceneRoom(scene, 2, 0) == std::optional<std::int32_t>{0});

  // Every room unvisited: the original never returns.
  scene.Rooms()[0].visited = 0;
  scene.Rooms()[2].visited = 0;
  CHECK_FALSE(nav::SelectSceneRoom(scene, 0, 1).has_value());
}

TEST_CASE("An open area holds rooms past the disc format's limits",
          "[map-navigation][area-scene]") {
  // SMALL/*.ARM held at most 256 vertices in a room and 32-byte names.
  constexpr std::size_t kVertices = 300;
  constexpr std::size_t kDiscNameBytes = 32;
  std::vector<VS::Content::AreaMapVertex> vertices(kVertices);
  for (std::size_t index = 0; index < kVertices; ++index) {
    vertices[index].x = static_cast<std::int32_t>(index);
  }
  VS::Content::AreaMapRoom room = TestAreaRoom(3, 4, std::move(vertices));
  room.name = "A Long Hall Whose Name Runs Past Thirty-Two Bytes";
  room.next = 0;
  nav::AreaScene scene = OpenArea(TestArea(1, {std::move(room)}));
  REQUIRE(scene.Vertices().size() == 1);
  CHECK(scene.Vertices()[0].size() == kVertices);
  CHECK(VertexAt(scene, 0, kVertices - 1).x ==
        static_cast<std::int16_t>(kVertices - 1));
  CHECK(scene.Rooms()[0] == MapRoom{.visited = 0, .zone_id = 3, .map_id = 5});
  CHECK(scene.NameBytes().size() > kDiscNameBytes);
  CHECK(std::to_integer<std::uint8_t>(scene.NameBytes().back()) == 0xE7);
  CHECK(scene.Name(0) != nullptr);
  CHECK(scene.Name(1) == nullptr);
}

TEST_CASE("An area scene refuses what the terminal cannot show",
          "[map-navigation][area-scene]") {
  const auto refusal = [](VS::Content::AreaMapRoom room) {
    auto built = nav::AreaScene::Build(
        VS::test_support::AreaCatalogOf({TestArea(1, {std::move(room)})}), 1);
    if (built) return std::string{};
    return built.error();
  };
  CHECK(refusal(TestAreaRoom(1, 0, {{.x = 0x8000, .y = 0, .z = 0}})) ==
        "area.test1 room 0: a vertex lies outside 16 bits");
  CHECK(refusal(TestAreaRoom(0x8000, 0)) ==
        "area.test1 room 0: zone or slot outside 16 bits");
  CHECK(refusal(TestAreaRoom(1, 0x7FFF)) ==
        "area.test1 room 0: zone or slot outside 16 bits");
  VS::Content::AreaMapRoom unencodable = TestAreaRoom(1, 0);
  unencodable.name = "A\xF0\x9F\x98\x80";
  unencodable.next = 0;
  CHECK(refusal(std::move(unencodable)).starts_with("area.test1 room 0"));

  const auto catalog =
      VS::test_support::AreaCatalogOf({TestArea(1, {TestAreaRoom(1, 0)})});
  const auto missing = nav::AreaScene::Build(catalog, 2);
  CHECK((!missing && missing.error() == "area scene: no area 2"));
  const auto none = nav::AreaScene::Build(nullptr, 1);
  CHECK((!none && none.error() == "area scene: no catalog"));
}
}  // namespace
