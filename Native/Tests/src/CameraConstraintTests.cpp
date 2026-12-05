#include <array>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorRecord.hpp"
#include "Actors/Location.hpp"
#include "Core/Log.hpp"
#include "Field/CameraLive.hpp"
#include "Field/CameraLiveState.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/Room.hpp"
#include "Legacy/Psx.hpp"
#include "Render/Render.hpp"
#include "Render/RoomDraw.hpp"
#include "Render/UiPrimitives.hpp"
#include "TestSupport/RoomInstances.hpp"

namespace {
struct CameraConstraintFixture {
  VS::Field::RoomDataRecord saved_room = VS::Field::roomData;
  VS::Actors::ActorRecord* saved_actor = VS::Actors::actorRecords[0];
  VS::Core::LogObserver saved_observer = VS::Core::SetLogObserver({});
  VS::Actors::ActorRecord actor{};
  // A 3x3 room of open cells, every sample code 0.
  VS::test_support::ScopedRoomInstance room{VS::test_support::CollisionRoom(
      VS::test_support::FlatCollision(3, 3, 0, 0, 0))};
  std::vector<std::string> warnings;

  CameraConstraintFixture() {
    VS::Field::roomData = {};
    // One geometry group, disabled as a previous view trigger left it.
    room.Room().geometry.groups.resize(1);
    room.Instance().group_states.resize(1);
    Group().flags.disabled = true;
    VS::Actors::actorRecords[0] = &actor;
    VS::Core::SetLogObserver([this](const VS::Core::LogRecord& record) {
      if (record.channel == "field.camera") {
        CHECK(record.level == VS::Core::LogLevel::Warn);
        warnings.emplace_back(record.message);
      }
    });
  }
  ~CameraConstraintFixture() {
    VS::Field::roomData = saved_room;
    VS::Actors::actorRecords[0] = saved_actor;
    VS::Core::SetLogObserver(std::move(saved_observer));
  }
  [[nodiscard]] VS::Render::RoomGroupState& Group() const {
    return room.Instance().group_states.at(0);
  }
};
}  // namespace

TEST_CASE("Camera queries outside authored collision have no tile occlusion",
          "[field][camera][camera-constraint]") {
  CameraConstraintFixture fixture;
  const auto coordinate = GENERATE(3U, 31U, 255U);
  VS::Actors::TileTarget target{};
  target.tile_x = 1;
  target.tile_z = coordinate;
  VS::Field::LiveUpdateCameraTileConstraint(0, &target);
  CHECK_FALSE(fixture.Group().flags.disabled);
  REQUIRE(fixture.warnings.size() == 1);
  CHECK(fixture.warnings[0].find("collision") != std::string::npos);
  CHECK(target.tile_x == 1);
  CHECK(target.tile_z == coordinate);
}

TEST_CASE("Valid camera cells without authored occlusion retain clearing",
          "[field][camera][camera-constraint]") {
  CameraConstraintFixture fixture;
  VS::Actors::TileTarget target{};
  target.tile_x = 1;
  target.tile_z = 1;
  VS::Field::LiveUpdateCameraTileConstraint(0, &target);
  CHECK_FALSE(fixture.Group().flags.disabled);
  CHECK(fixture.warnings.empty());
}

TEST_CASE("Valid authored view triggers still hide the selected geometry group",
          "[field][camera][camera-constraint]") {
  CameraConstraintFixture fixture;
  const auto saved_yaw = VS::Render::FrameScratchpad().camera.angles.vy;
  VS::Render::FrameScratchpad().camera.angles.vy = 0;
  fixture.room.Room().navigation.view_occlusion = {
      {.tile = {.x = 1, .z = 1},
       .facing = 4,
       .far_camera = VS::Field::sphericalCamera.preferred_distance == 0x900,
       .hide_groups = {0}}};
  constexpr std::size_t kCenterTile = 4;
  fixture.room.Cells()[kCenterTile].occludes_view = true;
  fixture.Group().flags.disabled = false;
  VS::Actors::TileTarget target{};
  target.tile_x = 1;
  target.tile_z = 1;
  VS::Field::LiveUpdateCameraTileConstraint(0, &target);
  CHECK(fixture.Group().flags.disabled);
  CHECK(fixture.warnings.empty());
  VS::Render::FrameScratchpad().camera.angles.vy = saved_yaw;
}
