#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Battle/HudLayout.hpp"
#include "Battle/HudRenderingLiveFixture.hpp"
#include "Content/ModuleData.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomGameplay.hpp"
#include "Core/Math/Distance.hpp"
#include "Core/Math/Matrix.hpp"
#include "Core/Math/MatrixLive.hpp"
#include "Core/Math/Projection.hpp"
#include "Core/Math/Records.hpp"
#include "Field/ChestInteractionsLive.hpp"
#include "Field/Doors.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/Map.hpp"
#include "Field/MinimapScene.hpp"
#include "Field/MinimapSceneLive.hpp"
#include "Field/RoomRendering.hpp"
#include "Field/Transitions.hpp"
#include "Render/Display.hpp"
#include "Render/FieldDraws.hpp"
#include "Render/Frame.hpp"
#include "Render/FrameProjection.hpp"
#include "Render/InterfaceArt.hpp"
#include "Render/Render.hpp"
#include "Render/RoomDrawLive.hpp"
#include "State/StateFlags.hpp"
#include "TestSupport/LiveProjection.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/MpdRooms.hpp"
#include "TestSupport/RoomInstances.hpp"

using VS::test_support::SetProjectionDistance;
using VS::test_support::SetScreenOffset;

namespace {
namespace math = VS::Core::Math;
namespace r = VS::Render;
using MinimapRooms = std::vector<VS::Content::RoomMinimapRoom>;

// Two rooms: record 0 (zone 9, map 1) is a 32-unit square with a
// triangle, a quad, a bright and a dim line and a plain door on vertex 0
// linking to door 0; record 1 (zone 9, map 2) is the same square with one
// bright line.
MinimapRooms TypedScene() {
  const std::vector<VS::Content::RoomMinimapVertex> square{
      {.x = -16, .y = -16, .z = 0},
      {.x = 16, .y = -16, .z = 0},
      {.x = 16, .y = 16, .z = 0},
      {.x = -16, .y = 16, .z = 0}};
  VS::Content::RoomMinimapRoom current;
  current.zone = 9;
  current.slot = 0;
  current.vertices = square;
  current.triangles = {{0, 1, 2}};
  current.quads = {{0, 1, 2, 3}};
  current.bright_lines = {{0, 1}};
  current.dim_lines = {{2, 3}};
  current.doors = {VS::Content::RoomMinimapDoor{
      .vertex = 0, .links_to = 0, .state = 0, .gate = 0}};
  VS::Content::RoomMinimapRoom next;
  next.zone = 9;
  next.slot = 1;
  next.vertices = square;
  next.bright_lines = {{0, 1}};
  return {current, next};
}

// A room whose minimap is `rooms`.
VS::Content::RoomDefinition SceneRoomDefinition(MinimapRooms rooms) {
  VS::Content::RoomDefinition room;
  room.gameplay.minimap = std::move(rooms);
  return room;
}

// Restores the entrance door state a test changes.
struct EntranceSaves {
  decltype(VS::Field::enteredDoorId) saved_id = VS::Field::enteredDoorId;
  decltype(VS::Field::entranceDoorRecord) saved_entrance =
      VS::Field::entranceDoorRecord;

  ~EntranceSaves() {
    VS::Field::enteredDoorId = saved_id;
    VS::Field::entranceDoorRecord = saved_entrance;
  }
};

// The typed scene as the current room's minimap, every record visited.
struct SceneDoorFixture {
  EntranceSaves saves;
  VS::test_support::ScopedRoomInstance instance;

  explicit SceneDoorFixture(MinimapRooms rooms = TypedScene())
      : instance(SceneRoomDefinition(std::move(rooms))) {
    instance.MinimapVisited().assign(instance.Minimap().size(), true);
  }

  // Door `index` of the current room's minimap record.
  [[nodiscard]] VS::Content::RoomMinimapDoor& Door(
      std::size_t index = 0) const {
    return instance.Minimap().front().doors.at(index);
  }
};

struct RecordingEntranceDoorHost final : VS::Field::EntranceDoorHost {
  std::optional<std::uint8_t> scene_id;
  std::optional<std::uint8_t> requested_id;

  std::optional<std::uint8_t> SceneDoorId(std::uint8_t door_id) override {
    requested_id = door_id;
    return scene_id;
  }
};

struct RenderFixture {
  hud_rendering_fixture::InterfaceScene scene;
  VS::Render::FrameScratch saved_frame = VS::Render::FrameScratchpad();
  math::PerspectiveProjection saved_projection =
      VS::Render::LiveFrameProjection();
  math::Transform3 view{math::IdentityRotation(), {0, 0, 256}};
  math::PerspectiveProjection projection{};
  std::array<void*, 2> saved_buffers{VS::Render::legacyPrimitiveBuffers[0],
                                     VS::Render::legacyPrimitiveBuffers[1]};
  int saved_framebuffer = VS::Render::frameBuf;
  std::uint16_t saved_ticks = VS::Field::roomAnimationTicks;
  VS::State::StateFlags saved_flags = VS::State::stateFlags;
  std::vector<std::uint32_t> packets =
      std::vector<std::uint32_t>(0x20000 / sizeof(std::uint32_t) + 1);
  std::array<std::uint32_t, 16> ordering{};

  explicit RenderFixture(int framebuffer = 0) {
    SetProjectionDistance(256);
    SetScreenOffset(264, 196);
    projection = VS::Render::LiveFrameProjection();
    VS::Render::frameBuf = framebuffer;
    VS::Render::legacyPrimitiveBuffers[framebuffer] = packets.data();
    VS::Render::packetScratch.primitive_cursor = packets.data();
    VS::Render::packetScratch.ordering_table = ordering.data();
    VS::Field::roomAnimationTicks = 0;
    std::memset(&VS::State::stateFlags, 0, sizeof VS::State::stateFlags);
    scene.Open(ordering, 0);
    packets.back() = 0xDEADBEEF;
  }

  ~RenderFixture() {
    VS::Render::FrameScratchpad() = saved_frame;
    VS::Render::legacyPrimitiveBuffers[0] = saved_buffers[0];
    VS::Render::legacyPrimitiveBuffers[1] = saved_buffers[1];
    VS::Render::frameBuf = saved_framebuffer;
    VS::Field::roomAnimationTicks = saved_ticks;
    VS::State::stateFlags = saved_flags;
    VS::test_support::SetProjection(saved_projection);
  }

  void DrawScene() const { VS::Field::DrawLiveMinimapScene(view, projection); }

  std::vector<render_tests::ListedItem> Draws() const {
    CHECK(r::packetScratch.primitive_cursor == packets.data());
    CHECK(std::ranges::all_of(ordering, [](auto value) { return value == 0; }));
    return render_tests::ListedItems();
  }
};

VS::Field::MinimapScreenPoint ReferenceMinimapPoint(
    const math::Transform3& view, const math::PerspectiveProjection& projection,
    math::Position3 point) {
  math::MATRIX matrix{};
  math::StoreTransform(matrix, view);
  const auto projected =
      VS::test_support::ProjectThrough(matrix, projection, point);
  return {projected.screen_x, projected.screen_y};
}

VS::Field::MinimapQuad ReferenceMinimapQuad(const RenderFixture& fixture) {
  const std::array<math::Position3, 4> corners{
      math::Position3{-16, -16, 0}, {16, -16, 0}, {-16, 16, 0}, {16, 16, 0}};
  VS::Field::MinimapQuad expected{};
  for (std::size_t index = 0; index < corners.size(); ++index) {
    expected[index] =
        ReferenceMinimapPoint(fixture.view, fixture.projection, corners[index]);
  }
  return expected;
}

VS::Field::MinimapQuad DrawnMinimapQuad(RenderFixture& fixture) {
  const auto draws = fixture.Draws();
  REQUIRE(draws.size() == 7);
  VS::Field::MinimapQuad result{};
  for (std::size_t i = 0; i < result.size(); ++i) {
    const auto& point = draws[1].polygon.corners.at(i);
    result.at(i) = {point.x, point.y};
  }
  return result;
}
}  // namespace

TEST_CASE("Current scene room address preserves every signed halfword",
          "[scene-room-address][minimap]") {
  MinimapRooms rooms(1);
  for (std::uint32_t value = 0; value <= UINT16_MAX; ++value) {
    const auto map = std::bit_cast<std::int16_t>(
        static_cast<std::uint16_t>(UINT16_MAX - value));
    rooms.front().zone = value;
    rooms.front().slot = map - 1;
    const auto room = VS::Field::CurrentSceneRoomAddress(rooms);
    REQUIRE(room);
    if (!room) throw std::bad_optional_access();
    CHECK(room->zone_id ==
          std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(value)));
    CHECK(room->map_id == map);
  }
}

TEST_CASE("Current scene room address reads only the first minimap record",
          "[scene-room-address][minimap]") {
  CHECK_FALSE(VS::Field::CurrentSceneRoomAddress({}));
  MinimapRooms rooms = TypedScene();
  rooms.front().zone = UINT16_MAX;
  rooms.front().slot = INT16_MIN - 1;
  CHECK(VS::Field::CurrentSceneRoomAddress(rooms) ==
        VS::Field::SceneRoomAddress{-1, INT16_MIN});
  rooms.erase(rooms.begin());
  CHECK(VS::Field::CurrentSceneRoomAddress(rooms) ==
        VS::Field::SceneRoomAddress{9, 2});
}

TEST_CASE("Scene door identifiers preserve every unsigned byte",
          "[scene-door-core][minimap]") {
  MinimapRooms rooms = TypedScene();
  auto& door = rooms.front().doors.front();
  for (std::uint32_t id = 0; id < UINT8_MAX; ++id) {
    door.links_to = id;
    CHECK(VS::Field::SceneDoorId(rooms, 0) == id);
  }
  door.links_to.reset();
  CHECK(VS::Field::SceneDoorId(rooms, 0) == UINT8_MAX);
  door.links_to = std::uint32_t{UINT8_MAX + 1};
  CHECK_FALSE(VS::Field::SceneDoorId(rooms, 0));
  CHECK_FALSE(VS::Field::SceneDoorId(rooms, -1));
  CHECK_FALSE(VS::Field::SceneDoorId(rooms, 1));
  CHECK_FALSE(VS::Field::SceneDoorId(rooms, INT32_MAX));
  CHECK_FALSE(VS::Field::SceneDoorId({}, 0));
}

TEST_CASE("Scene doors are only the first record's and refuse without change",
          "[scene-door-core][minimap][bounds]") {
  MinimapRooms rooms = TypedScene();
  rooms.back().doors = rooms.front().doors;
  rooms.front().doors.clear();
  const auto saved = rooms;
  CHECK_FALSE(VS::Field::SceneDoorId(rooms, 0));
  CHECK_FALSE(VS::Field::MarkEntranceDoorOnSceneMap(rooms, 0));
  CHECK(rooms == saved);
  MinimapRooms none;
  CHECK_FALSE(VS::Field::MarkEntranceDoorOnSceneMap(none, 0));
}

TEST_CASE("Scene entrance marking sets only the selected door's entered state",
          "[scene-door-core][minimap]") {
  MinimapRooms rooms = TypedScene();
  rooms.front().doors.push_back(rooms.front().doors.front());
  rooms.front().doors.front() = {.vertex = 0,
                                 .links_to = 254,
                                 .state = VS::Content::kMinimapDoorSpecial,
                                 .gate = 0xAB};
  auto expected = rooms;
  expected.front().doors.front().state |= VS::Content::kMinimapDoorEntered;
  CHECK(VS::Field::MarkEntranceDoorOnSceneMap(rooms, 0));
  CHECK(rooms == expected);
  CHECK(VS::Field::SceneDoorId(rooms, 0) == 254);
  CHECK(VS::Field::MarkEntranceDoorOnSceneMap(rooms, 0));
  CHECK(rooms == expected);
  CHECK_FALSE(VS::Field::MarkEntranceDoorOnSceneMap(rooms, -1));
  CHECK_FALSE(VS::Field::MarkEntranceDoorOnSceneMap(rooms, 2));
  CHECK(rooms == expected);
}

TEST_CASE("Live scene room address reads the current room's minimap",
          "[sigil-door-live][minimap]") {
  CHECK_FALSE(VS::Field::LiveCurrentSceneRoomAddress());
  {
    const VS::test_support::ScopedRoomInstance instance(
        VS::test_support::MinimapRoomAt(UINT16_MAX, INT16_MIN - 1));
    CHECK(VS::Field::LiveCurrentSceneRoomAddress() ==
          VS::Field::SceneRoomAddress{-1, INT16_MIN});
  }
  const VS::test_support::ScopedRoomInstance instance;
  CHECK_FALSE(VS::Field::LiveCurrentSceneRoomAddress());
}

TEST_CASE("Entrance state copies complete door and unsigned scene identifier",
          "[entrance-door-core][field]") {
  RecordingEntranceDoorHost host;
  host.scene_id = 254;
  VS::Field::EntranceDoorState state;
  const VS::Field::DoorRecord door{.destination_zone_id = 9,
                                   .destination_room_id = 3,
                                   .required_flag_value = 7,
                                   .required_flag_id = 321,
                                   .door_id = 128,
                                   .reserved = {1, 2, 3}};
  VS::Field::SetEntranceDoorRecord(state, door, host);
  CHECK(state.door == door);
  CHECK(state.entered_door_id == 254);
  CHECK(host.requested_id == 128);
}

TEST_CASE("Entrance state clears absent records without scene lookup",
          "[entrance-door-core][field]") {
  RecordingEntranceDoorHost host;
  VS::Field::EntranceDoorState state;
  state.door.door_id = 128;
  state.entered_door_id = 254;
  VS::Field::SetEntranceDoorRecord(state, std::nullopt, host);
  CHECK(state.door == VS::Field::DoorRecord{});
  CHECK(state.entered_door_id == -1);
  CHECK_FALSE(host.requested_id);
}

TEST_CASE("Entrance state preserves record when scene mapping is absent",
          "[entrance-door-core][field]") {
  RecordingEntranceDoorHost host;
  VS::Field::EntranceDoorState state;
  const VS::Field::DoorRecord door{.door_id = 128};
  VS::Field::SetEntranceDoorRecord(state, door, host);
  CHECK(state.door == door);
  CHECK(state.entered_door_id == -1);
  CHECK(host.requested_id == 128);
}

TEST_CASE("Entrance lookup preserves file order and one-tile boundaries",
          "[entrance-door-core][field]") {
  const std::array<VS::Field::DoorRecord, 3> doors{
      VS::Field::DoorRecord{.tile_x = 3, .tile_z = 3, .floor_layer = 1},
      VS::Field::DoorRecord{.tile_x = 2, .tile_z = 3},
      VS::Field::DoorRecord{.tile_x = 3, .tile_z = 3}};
  CHECK(VS::Field::FindEntranceDoorNearTile(doors, 3, 3, 0) == doors[1]);
  CHECK_FALSE(VS::Field::FindEntranceDoorNearTile(doors, 5, 3, 0));
  CHECK(VS::Field::FindEntranceDoorNearTile(doors, 4, 4, 0) == doors[2]);
  CHECK_FALSE(VS::Field::FindEntranceDoorNearTile({}, 3, 3, 0));
  CHECK_FALSE(VS::Field::FindEntranceDoorNearTile(doors, 3, 3, -1));
  CHECK_FALSE(VS::Field::FindEntranceDoorNearTile(
      doors, std::numeric_limits<std::int32_t>::min(), 3, 0));
  CHECK_FALSE(VS::Field::FindEntranceDoorNearTile(
      doors, std::numeric_limits<std::int32_t>::max(), 3, 0));
}

TEST_CASE("Entrance lookup upper layers ignore coordinates but keep layer",
          "[entrance-door-core][field]") {
  const std::array<VS::Field::DoorRecord, 2> doors{
      VS::Field::DoorRecord{.tile_x = 3, .tile_z = 3, .floor_layer = 3},
      VS::Field::DoorRecord{.tile_x = 7, .tile_z = 7, .floor_layer = 2}};
  CHECK(VS::Field::FindEntranceDoorNearTile(doors, 100, 100, 2) == doors[1]);
  CHECK(VS::Field::FindEntranceDoorNearTile(doors, -100, -100, 3) == doors[0]);
  CHECK_FALSE(VS::Field::FindEntranceDoorNearTile(doors, 3, 3, 4));
}

TEST_CASE("Native entrance lookup accepts bounded scene index 128",
          "[entrance-door-live][scene-door-live][field]") {
  MinimapRooms rooms = TypedScene();
  rooms.front().doors.resize(129);
  rooms.front().doors.back().links_to = 254;
  const SceneDoorFixture fixture(std::move(rooms));
  CHECK(VS::Field::SceneDoorIdEntry(128) == 254);
  VS::Field::MpdDoorRecord door{};
  door.door_id = 128;
  VS::Field::SetEntranceDoorRecordEntry(reinterpret_cast<char (*)[12]>(&door));
  CHECK(VS::Field::enteredDoorId == 254);
  CHECK(VS::Field::entranceDoorRecord.door_id == 128);
  CHECK(VS::Field::SceneDoorIdEntry(129) == -1);
}

TEST_CASE("Typed entrance live lookup keeps order and upper layers",
          "[entrance-door-live][field]") {
  const EntranceSaves saves;
  {
    VS::Content::RoomDefinition room = SceneRoomDefinition(TypedScene());
    room.gameplay.minimap.front().doors.front().links_to = 254;
    room.gameplay.doors.resize(2);
    room.gameplay.doors[0].tile_x = 2;
    room.gameplay.doors[0].tile_z = 3;
    room.gameplay.doors[1].tile_x = 7;
    room.gameplay.doors[1].tile_z = 7;
    room.gameplay.doors[1].floor_layer = 2;
    const VS::test_support::ScopedRoomInstance instance(std::move(room));
    VS::Field::FindEntranceDoorNearTileEntry(3, 3, 0);
    CHECK(VS::Field::enteredDoorId == 254);
    CHECK(VS::Field::entranceDoorRecord.tile_location.tile_x == 2);
    VS::Field::FindEntranceDoorNearTileEntry(50, 50, 2);
    CHECK(VS::Field::enteredDoorId == 254);
    CHECK(VS::Field::entranceDoorRecord.tile_location.tile_x == 7);
  }
  VS::Field::FindEntranceDoorNearTileEntry(3, 3, 0);
  CHECK(VS::Field::enteredDoorId == -1);
  CHECK(VS::Field::entranceDoorRecord.door_id == 0);
}

TEST_CASE("Reload door native store writes only its packed state byte",
          "[entrance-reload-live][field]") {
  const EntranceSaves saves;
  const auto saved = VS::State::stateFlags;
  struct RestoreFlags {
    decltype(VS::State::stateFlags) value;
    ~RestoreFlags() { VS::State::stateFlags = value; }
  } restore{saved};
  auto expected = saved;
  VS::Field::enteredDoorId = 254;
  expected.door_entered = std::bit_cast<char>(std::uint8_t{255});
  VS::Field::StoreEntranceDoorForReloadEntry();
  using FlagBytes = std::array<std::byte, sizeof(expected)>;
  CHECK(std::bit_cast<FlagBytes>(VS::State::stateFlags) ==
        std::bit_cast<FlagBytes>(expected));
  CHECK(VS::Field::enteredDoorId == 254);
  VS::Field::enteredDoorId = -1;
  VS::Field::StoreEntranceDoorForReloadEntry();
  CHECK(std::bit_cast<std::uint8_t>(VS::State::stateFlags.door_entered) == 0);
}

TEST_CASE("Entrance native entries retain original module addresses",
          "[entrance-door-live][entrance-reload-live][field]") {
  const auto symbols = VS::Content::ModuleSymbols();
  CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                          0x8008B8F8) ==
        reinterpret_cast<const void*>(&VS::Field::SetEntranceDoorRecordEntry));
  CHECK(
      VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                        0x8008B960) ==
      reinterpret_cast<const void*>(&VS::Field::FindEntranceDoorNearTileEntry));
  CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                          0x8008AB68) ==
        reinterpret_cast<const void*>(
            &VS::Field::StoreEntranceDoorForReloadEntry));
}

TEST_CASE("Scene door native entries retain original module addresses",
          "[scene-door-live][minimap]") {
  const auto symbols = VS::Content::ModuleSymbols();
  CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                          0x8008D880) ==
        reinterpret_cast<const void*>(&VS::Field::SceneDoorIdEntry));
  CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                          0x8008D948) ==
        reinterpret_cast<const void*>(
            &VS::Field::MarkEntranceDoorOnSceneMapEntry));
}

TEST_CASE("Native entrance lookup uses the bounded unsigned door link",
          "[scene-door-live][minimap]") {
  const SceneDoorFixture fixture;
  VS::Field::MpdDoorRecord door{};
  door.required_flag_id = 321;
  for (std::uint32_t id = 0; id <= UINT8_MAX; ++id) {
    if (id == UINT8_MAX) {
      fixture.Door().links_to.reset();
    } else {
      fixture.Door().links_to = id;
    }
    CHECK(VS::Field::SceneDoorIdEntry(0) == static_cast<int>(id));
    VS::Field::SetEntranceDoorRecordEntry(
        reinterpret_cast<char (*)[12]>(&door));
    CHECK(VS::Field::enteredDoorId == static_cast<std::int16_t>(id));
    CHECK(VS::Field::entranceDoorRecord.required_flag_id == 321);
  }
  fixture.Door().links_to = std::uint32_t{UINT8_MAX + 1};
  CHECK(VS::Field::SceneDoorIdEntry(0) == -1);
  VS::Field::SetEntranceDoorRecordEntry(reinterpret_cast<char (*)[12]>(&door));
  CHECK(VS::Field::enteredDoorId == -1);
  VS::Field::SetEntranceDoorRecordEntry(nullptr);
  CHECK(VS::Field::enteredDoorId == -1);
  CHECK(VS::Field::entranceDoorRecord.required_flag_id == 0);
}

TEST_CASE("Scene native marking preserves records and halfword store semantics",
          "[scene-door-live][minimap]") {
  const EntranceSaves saves;
  {
    const SceneDoorFixture fixture;
    fixture.Door() = {.vertex = 0,
                      .links_to = 254,
                      .state = VS::Content::kMinimapDoorSpecial,
                      .gate = 0xAB};
    auto expected = fixture.instance.Minimap();
    expected.front().doors.front().state |= VS::Content::kMinimapDoorEntered;
    VS::Field::MarkEntranceDoorOnSceneMapEntry(0);
    CHECK(VS::Field::enteredDoorId == 0);
    CHECK(fixture.instance.Minimap() == expected);
    VS::Field::MarkEntranceDoorOnSceneMapEntry(-1);
    CHECK(VS::Field::enteredDoorId == -1);
    CHECK(fixture.instance.Minimap() == expected);
  }
  CHECK(VS::Field::SceneDoorIdEntry(0) == -1);
  for (std::uint32_t bits = 0; bits <= UINT16_MAX; ++bits) {
    VS::Field::MarkEntranceDoorOnSceneMapEntry(static_cast<std::int32_t>(bits));
    CHECK(std::bit_cast<std::uint16_t>(VS::Field::enteredDoorId) == bits);
    CHECK(VS::Field::EnteredDoorReloadByte(VS::Field::enteredDoorId) ==
          static_cast<std::uint8_t>((bits & UINT8_MAX) + 1));
  }
}

TEST_CASE(
    "Geometry Stability retains minimap fractions through lines and doors",
    "[minimap][minimap-stability]") {
  RenderFixture fixture;
  const SceneDoorFixture scene;
  const bool stable = GENERATE(false, true);
  fixture.scene.field.SetTextureStability(stable);
  fixture.projection.offset_x += 1 << (math::kScreenOffsetShift - 1);
  fixture.projection.offset_y += 1 << (math::kScreenOffsetShift - 2);
  fixture.DrawScene();
  const auto draws = fixture.Draws();
  REQUIRE(draws.size() == 7);
  for (const auto& item : draws) {
    const auto& draw = item.polygon;
    for (const auto& detail :
         std::span(draw.projection).first(draw.corner_count)) {
      CHECK(detail.dx == (stable ? 0.5f : 0.0f));
      CHECK(detail.dy == (stable ? 0.25f : 0.0f));
    }
  }
}

TEST_CASE("Resizing the HUD map scales the projected fraction with the map",
          "[minimap][minimap-stability][hud-layout]") {
  RenderFixture fixture;
  fixture.scene.field.SetTextureStability(true);
  VS::Battle::HudEditor editor;
  REQUIRE(editor.Begin());
  editor.Grab(220, 160);
  editor.Resize(1);
  auto marker = r::SolidRectangle({216, 156, 1, 1}, 0xFFFFFF);
  marker.projection.fill({0.5f, 0.25f, 0});
  editor.Transform(VS::Battle::HudItem::kMap, marker);
  const auto bounds = editor.Bounds(VS::Battle::HudItem::kMap);
  const auto& at = marker.corners.front();
  CHECK(at.x + marker.projection.front().dx == bounds.x + 1.875f);
  CHECK(at.y + marker.projection.front().dy == bounds.y + 1.5625f);
}

TEST_CASE("Minimap geometry and visited connections draw behind door markers",
          "[render][minimap]") {
  RenderFixture fixture(GENERATE(0, 1));
  const SceneDoorFixture scene;
  fixture.DrawScene();
  const auto draws = fixture.Draws();
  REQUIRE(draws.size() == 7);
  const std::array<int, 7> corners{3, 4, 2, 2, 2, 4, 4};
  for (std::size_t index = 0; index < draws.size(); ++index) {
    CAPTURE(index);
    const auto& draw = draws.at(index);
    CHECK(draw.slot == (index < 5 ? 5 : 4));
    CHECK(draw.polygon.corner_count == corners.at(index));
    CHECK(draw.polygon.material.semi_transparent == (index < 5));
    CHECK(draw.polygon.material.solid_blend == r::BlendMode::kAverage);
  }
  CHECK(draws[1].polygon.corners ==
        std::array<r::DrawCorner, 4>{{{248, 180, 0, 127, 63},
                                      {280, 180, 0, 127, 63},
                                      {248, 212, 0, 127, 63},
                                      {280, 212, 0, 127, 63}}});
  CHECK(fixture.packets.back() == 0xDEADBEEF);
}

TEST_CASE(
    "Minimap door gates, entry blinking and visited rooms retain semantics",
    "[render][minimap][doors]") {
  enum class Door : std::uint8_t { kPlain, kEntered, kGated };
  const auto door = GENERATE(Door::kPlain, Door::kEntered, Door::kGated);
  const auto ticks = GENERATE(std::uint16_t{0}, std::uint16_t{32});
  const auto gate = GENERATE(char{0}, char{1});
  RenderFixture fixture;
  const SceneDoorFixture scene;
  scene.instance.MinimapVisited().back() = false;
  if (door == Door::kEntered) {
    scene.Door().state = VS::Content::kMinimapDoorEntered;
  }
  if (door == Door::kGated) scene.Door().gate = 1;
  VS::Field::roomAnimationTicks = ticks;
  VS::State::stateFlags.door_lock_states[1] = gate;
  fixture.DrawScene();
  const auto draws = fixture.Draws();
  const bool locked = door == Door::kGated && gate == 0;
  const bool hidden = door == Door::kEntered && ticks == 0;
  const int door_kind = static_cast<int>(door);
  CAPTURE(door_kind, ticks, gate);
  REQUIRE(draws.size() == (hidden ? 4 : locked ? 5 : 6));
  if (hidden) return;
  const auto& marker = draws.back().polygon;
  CHECK(marker.material.textured == locked);
  if (locked) {
    CHECK(marker.material.native_texture ==
          fixture.scene.field.Art().Material(r::InterfaceSheet::kHud,
                                             r::InterfacePalette::kStatus));
    CHECK(marker.corners[0] ==
          r::DrawCorner{245, 176, 128, 128, 128, 216, 152});
    CHECK(marker.corners[3] ==
          r::DrawCorner{253, 184, 128, 128, 128, 224, 160});
  }
}

TEST_CASE("The minimap clips the room but not the door or the pulsing frame",
          "[render][minimap][field-geometry]") {
  RenderFixture fixture(GENERATE(0, 1));
  const SceneDoorFixture scene;
  VS::Field::DrawLiveMinimap(VS::Field::MinimapLayoutFor(1, 0));
  int phase = 0;
  VS::Field::DrawLiveMinimapFrame(
      VS::Field::AdvanceMinimapFrameColors(true, phase, 4));
  const auto draws = fixture.Draws();
  REQUIRE(draws.size() == 11);
  for (std::size_t i = 0; i < 5; ++i) {
    CHECK(draws.at(i).polygon.clip == r::ScreenRect{216, 156, 96, 64});
  }
  for (std::size_t i = 5; i < draws.size(); ++i) {
    CHECK_FALSE(draws.at(i).polygon.clip);
  }
  for (std::size_t i = 7; i < draws.size(); ++i) {
    const auto& line = draws.at(i).polygon;
    CHECK(r::IsFieldLine(line));
    CHECK(line.material.gouraud);
    CHECK(line.material.solid_blend == r::BlendMode::kAddQuarter);
    CHECK(line.material.dither == true);
  }
}

TEST_CASE("Minimap draws use independent transforms and projections",
          "[render][minimap][minimap-explicit-projection]") {
  RenderFixture fixture;
  const SceneDoorFixture scene;
  const auto distance = GENERATE(0, 256, 65535);
  fixture.projection.distance = static_cast<std::uint16_t>(distance);
  const math::PerspectiveProjection independent{
      .offset_x = 12345, .offset_y = -6789, .distance = 1000};
  for (const int yaw : {0, 1024}) {
    CAPTURE(distance, yaw);
    fixture.view.rotation.m = VS::Field::BuildMinimapRotation(yaw);
    fixture.view.translation.x = -yaw / 4;
    fixture.projection.offset_x = math::ScreenOffsetFixed(264 + yaw / 16);
    const auto expected = ReferenceMinimapQuad(fixture);
    VS::test_support::SetProjection(independent);
    const VS::test_support::FrameViewProbe before;
    VS::Render::packetScratch.primitive_cursor = fixture.packets.data();
    fixture.scene.Open(fixture.ordering, 0);
    fixture.DrawScene();
    CHECK(DrawnMinimapQuad(fixture) == expected);
    before.Check();
  }
}

TEST_CASE("Minimap checks native capacity before drawing any room or door",
          "[render][minimap][bounds]") {
  RenderFixture fixture;
  const SceneDoorFixture scene;
  const auto remaining = GENERATE(6U, 7U);
  const auto fill = r::SolidRectangle({0, 0, 1, 1}, 0);
  REQUIRE(r::SubmitSceneOverlay(
      1, std::vector<r::DrawPolygon>(r::FrameDrawList::kCapacity - remaining,
                                     fill)));
  const auto saved = fixture.ordering;
  const VS::test_support::FrameViewProbe before;
  if (remaining == 6) {
    CHECK_THROWS_AS(fixture.DrawScene(), std::runtime_error);
    CHECK(r::RemainingFieldDraws() == 6);
  } else {
    fixture.DrawScene();
    CHECK(r::RemainingFieldDraws() == 0);
  }
  CHECK(fixture.ordering == saved);
  CHECK(fixture.packets.back() == 0xDEADBEEF);
  before.Check();
}

TEST_CASE("Live minimap draws refuse a missing room or minimap before drawing",
          "[render][minimap][bounds]") {
  RenderFixture fixture;
  const auto saved = fixture.ordering;
  const VS::test_support::FrameViewProbe before;
  CHECK_THROWS_AS(fixture.DrawScene(), std::runtime_error);
  {
    const VS::test_support::ScopedRoomInstance instance;
    CHECK_THROWS_AS(fixture.DrawScene(), std::runtime_error);
  }
  {
    const SceneDoorFixture scene;
    scene.instance.MinimapVisited().pop_back();
    CHECK_THROWS_AS(fixture.DrawScene(), std::runtime_error);
  }
  CHECK(fixture.ordering == saved);
  CHECK(VS::Render::packetScratch.primitive_cursor == fixture.packets.data());
  before.Check();
}

TEST_CASE(
    "Projection offsets restore the original center for independent draws",
    "[render][minimap][projection]") {
  const VS::Render::ScreenOffset original{160, 112};
  const VS::Render::ScreenOffset map{264, 196};
  VS::Render::SetLiveProjectionScreenOffset(original);
  VS::Render::ScreenOffset observed =
      VS::Render::GetLiveProjectionScreenOffset();
  CHECK(observed.x == 160);
  CHECK(observed.y == 112);
  VS::Render::SetLiveProjectionScreenOffset(map);
  observed = VS::Render::GetLiveProjectionScreenOffset();
  CHECK(observed.x == 264);
  CHECK(observed.y == 196);
  VS::Render::SetLiveProjectionScreenOffset(original);
  observed = VS::Render::GetLiveProjectionScreenOffset();
  CHECK(observed.x == 160);
  CHECK(observed.y == 112);
}

TEST_CASE("Projection centers preserve the original high-halfword semantics",
          "[render][minimap][projection]") {
  const int x = GENERATE(-32768, -1, 0, 32767, 65535);
  const VS::Render::ScreenOffset offset{x, 1 - x};
  VS::Render::SetLiveProjectionScreenOffset(offset);
  const VS::Render::ScreenOffset observed =
      VS::Render::GetLiveProjectionScreenOffset();
  CHECK(observed.x == static_cast<std::uint16_t>(offset.x));
  CHECK(observed.y == static_cast<std::uint16_t>(offset.y));
}

TEST_CASE("Live projection offsets leave the GTE projection alone",
          "[render][minimap][projection]") {
  const math::PerspectiveProjection saved = VS::Render::LiveFrameProjection();
  math::PerspectiveProjection expected = saved;
  expected.SetScreenOffset(264, 196);
  VS::Render::SetLiveProjectionScreenOffset({264, 196});
  const VS::Render::ScreenOffset observed =
      VS::Render::GetLiveProjectionScreenOffset();
  CHECK(observed.x == 264);
  CHECK(observed.y == 196);
  // Only the offset changes; the distance and depth cue stay as they were.
  CHECK(VS::Render::LiveFrameProjection() == expected);
  VS::test_support::SetProjection(saved);
}

TEST_CASE("Every extracted room's minimap records fit the native field",
          "[content][minimap][disc]") {
  if (VS::test_support::ExtractedRooms().empty()) {
    SKIP("Extracted game data is not configured");
  }
  size_t scene_count = 0;
  for (const VS::test_support::ExtractedRoom& extracted :
       VS::test_support::ExtractedRooms()) {
    if (!extracted.file.room) continue;
    CAPTURE(extracted.name);
    VS::Content::RoomDefinition room =
        VS::test_support::Required(
            VS::Content::DecodeRoom(extracted.file,
                                    VS::test_support::ExtractedBackgroundIds()))
            .room;
    if (room.gameplay.minimap.empty()) continue;
    const auto& current = room.gameplay.minimap.front();
    std::size_t geometry = current.triangles.size() + current.quads.size() +
                           current.dim_lines.size();
    for (const auto& record : room.gameplay.minimap) {
      geometry += record.bright_lines.size();
    }
    RenderFixture fixture;
    const SceneDoorFixture scene(std::move(room.gameplay.minimap));
    fixture.DrawScene();
    const auto draws = fixture.Draws();
    CHECK(std::ranges::count(draws, 5U, &render_tests::ListedItem::slot) ==
          static_cast<std::ptrdiff_t>(geometry));
    CHECK(draws.size() <= r::FrameDrawList::kCapacity);
    CHECK(fixture.packets.back() == 0xDEADBEEF);
    ++scene_count;
  }
  CHECK(scene_count > 0);
}

namespace {
using VS::Field::MinimapColor;
using VS::Field::MinimapPrimitiveCounts;
using VS::Field::MinimapScreenPoint;
using VS::Field::MinimapVertex;

struct RecordingMinimapRenderer final : VS::Field::MinimapRenderer {
  MinimapPrimitiveCounts counts;
  std::vector<std::string> calls;
  std::vector<MinimapColor> colors;
  std::vector<std::array<MinimapScreenPoint, 4>> quads;
  std::vector<MinimapScreenPoint> markers;
  bool locked = false;
  int begins = 0;

  void Begin(const MinimapPrimitiveCounts& reserved) override {
    counts = reserved;
    ++begins;
  }
  MinimapScreenPoint Project(const MinimapVertex& vertex) override {
    return {vertex.x, vertex.y};
  }
  bool IsDoorGateLocked(std::uint8_t /*gate*/) override { return locked; }
  void DrawTriangle(const std::array<MinimapScreenPoint, 3>& /*corners*/,
                    MinimapColor color) override {
    calls.emplace_back("triangle");
    colors.push_back(color);
  }
  void DrawQuad(const std::array<MinimapScreenPoint, 4>& corners,
                MinimapColor color) override {
    calls.emplace_back("quad");
    colors.push_back(color);
    quads.push_back(corners);
  }
  void DrawLine(MinimapScreenPoint /*from*/, MinimapScreenPoint /*to*/,
                MinimapColor color) override {
    calls.emplace_back("line");
    colors.push_back(color);
  }
  void DrawLockedDoor(MinimapScreenPoint position) override {
    calls.emplace_back("locked");
    markers.push_back(position);
  }
  void DrawDoorCross(MinimapScreenPoint position, MinimapColor color) override {
    calls.emplace_back("cross");
    colors.push_back(color);
    markers.push_back(position);
  }
  void Finish() override { calls.emplace_back("finish"); }
};

std::vector<bool> AllVisited(const MinimapRooms& rooms) {
  return std::vector<bool>(rooms.size(), true);
}

// A change that makes a minimap record malformed.
struct BrokenRecord {
  const char* name;
  void (*breaks)(MinimapRooms& rooms);
};
}  // namespace

TEST_CASE("Typed minimap scenes draw rooms in order through a renderer",
          "[render][minimap][typed]") {
  const MinimapRooms rooms = TypedScene();
  RecordingMinimapRenderer renderer;
  VS::Field::DrawMinimapScene(rooms, AllVisited(rooms), false, renderer);
  CHECK(renderer.begins == 1);
  CHECK(renderer.counts == MinimapPrimitiveCounts{1, 1, 3, 1});
  const std::vector<std::string> calls{"triangle", "quad", "line",  "line",
                                       "cross",    "line", "finish"};
  CHECK(renderer.calls == calls);
  const std::vector<MinimapColor> colors{{0, 127, 63},    {0, 127, 63},
                                         {0, 127, 255},   {0, 95, 47},
                                         {127, 127, 127}, {0, 127, 255}};
  CHECK(renderer.colors == colors);
  REQUIRE(renderer.quads.size() == 1);
  const std::array<MinimapScreenPoint, 4> strip{
      {{-16, -16}, {16, -16}, {-16, 16}, {16, 16}}};
  CHECK(renderer.quads[0] == strip);
}

TEST_CASE("Typed minimap draws skip unvisited records",
          "[render][minimap][typed]") {
  const MinimapRooms rooms = TypedScene();
  RecordingMinimapRenderer renderer;
  VS::Field::DrawMinimapScene(rooms, {false, true}, false, renderer);
  CHECK(renderer.counts == MinimapPrimitiveCounts{0, 0, 1, 0});
  const std::vector<std::string> calls{"line", "finish"};
  CHECK(renderer.calls == calls);
  CHECK(renderer.colors == std::vector<MinimapColor>{{0, 127, 255}});
}

TEST_CASE("Typed minimap doors follow gates, entry pulses and special flags",
          "[render][minimap][typed][doors]") {
  MinimapRooms rooms = TypedScene();
  const std::vector<bool> visited = AllVisited(rooms);
  VS::Content::RoomMinimapDoor& door = rooms.front().doors.front();
  door.gate = 1;
  RecordingMinimapRenderer locked;
  locked.locked = true;
  VS::Field::DrawMinimapScene(rooms, visited, false, locked);
  REQUIRE(locked.markers.size() == 1);
  CHECK(locked.markers[0] == MinimapScreenPoint{-16 - 3, -16 - 4});

  door.gate = 0;
  door.state = VS::Content::kMinimapDoorEntered;
  RecordingMinimapRenderer hidden;
  VS::Field::DrawMinimapScene(rooms, visited, false, hidden);
  CHECK(hidden.markers.empty());
  RecordingMinimapRenderer pulsing;
  VS::Field::DrawMinimapScene(rooms, visited, true, pulsing);
  REQUIRE(pulsing.markers.size() == 1);
  CHECK(pulsing.colors[4] == MinimapColor{255, 0, 127});

  door.state = VS::Content::kMinimapDoorSpecial;
  RecordingMinimapRenderer special;
  VS::Field::DrawMinimapScene(rooms, visited, false, special);
  CHECK(special.colors[4] == MinimapColor{0, 127, 255});

  door.state = VS::Content::kMinimapDoorHidden1;
  RecordingMinimapRenderer other;
  VS::Field::DrawMinimapScene(rooms, visited, false, other);
  CHECK(other.markers.empty());
}

TEST_CASE(
    "Typed minimap door markers color open gates and hide every hidden state",
    "[render][minimap][typed][doors]") {
  MinimapRooms rooms = TypedScene();
  const std::vector<bool> visited = AllVisited(rooms);
  VS::Content::RoomMinimapDoor& door = rooms.front().doors.front();
  door.gate = 1;
  RecordingMinimapRenderer open;
  VS::Field::DrawMinimapScene(rooms, visited, false, open);
  REQUIRE(open.markers.size() == 1);
  CHECK(open.colors[4] == MinimapColor{127, 127, 127});

  door.gate = 0;
  for (const std::uint32_t state :
       {VS::Content::kMinimapDoorHidden1, VS::Content::kMinimapDoorHidden2,
        VS::Content::kMinimapDoorHidden8}) {
    CAPTURE(state);
    door.state = state;
    RecordingMinimapRenderer other;
    VS::Field::DrawMinimapScene(rooms, visited, true, other);
    CHECK(other.markers.empty());
  }
}

TEST_CASE("Typed minimap draws refuse malformed records before rendering",
          "[render][minimap][typed][bounds]") {
  const std::array<BrokenRecord, 9> broken{{
      {"triangle index",
       [](MinimapRooms& rooms) { rooms.front().triangles.front()[2] = 4; }},
      {"quad index",
       [](MinimapRooms& rooms) { rooms.front().quads.front()[3] = 4; }},
      {"unvisited bright line index",
       [](MinimapRooms& rooms) { rooms.back().bright_lines.front()[1] = 4; }},
      {"dim line index",
       [](MinimapRooms& rooms) { rooms.front().dim_lines.front()[0] = 4; }},
      {"door vertex",
       [](MinimapRooms& rooms) { rooms.front().doors.front().vertex = 4; }},
      {"door gate",
       [](MinimapRooms& rooms) { rooms.front().doors.front().gate = 256; }},
      {"vertex count",
       [](MinimapRooms& rooms) { rooms.back().vertices.resize(257); }},
      {"vertex x",
       [](MinimapRooms& rooms) {
         rooms.front().vertices.front().x =
             std::numeric_limits<std::int16_t>::max() + 1;
       }},
      {"vertex z",
       [](MinimapRooms& rooms) {
         rooms.back().vertices.back().z =
             std::numeric_limits<std::int16_t>::min() - 1;
       }},
  }};
  for (const BrokenRecord& record : broken) {
    CAPTURE(record.name);
    MinimapRooms rooms = TypedScene();
    record.breaks(rooms);
    RecordingMinimapRenderer renderer;
    CHECK_THROWS_AS(
        VS::Field::DrawMinimapScene(rooms, {true, false}, false, renderer),
        std::runtime_error);
    CHECK(renderer.begins == 0);
    CHECK(renderer.calls.empty());
  }
}

TEST_CASE("Typed minimap draws refuse no records or unmatched visit marks",
          "[render][minimap][typed][bounds]") {
  const MinimapRooms rooms = TypedScene();
  RecordingMinimapRenderer renderer;
  CHECK_THROWS_AS(VS::Field::DrawMinimapScene({}, {}, false, renderer),
                  std::runtime_error);
  CHECK_THROWS_AS(VS::Field::DrawMinimapScene(rooms, {true}, false, renderer),
                  std::runtime_error);
  CHECK_THROWS_AS(
      VS::Field::DrawMinimapScene(rooms, {true, true, true}, false, renderer),
      std::runtime_error);
  CHECK(renderer.begins == 0);
  CHECK(renderer.calls.empty());
}
