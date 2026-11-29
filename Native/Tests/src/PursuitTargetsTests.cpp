#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorRecord.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/AiViews.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/Movement.hpp"
#include "Battle/Ai/MovementBehaviorLive.hpp"
#include "Battle/Ai/Navigation.hpp"
#include "Battle/Damage.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/Mpd.hpp"
#include "Field/PlatformPlacementLive.hpp"
#include "Field/Room.hpp"
#include "Legacy/Psx.hpp"

namespace {
struct PursuitFixture {
  decltype(VS::Actors::actorRecords) saved_models = VS::Actors::actorRecords;
  decltype(VS::Battle::actors) saved_actors = VS::Battle::actors;
  VS::Battle::Ai::FrameContext frame{};
  decltype(VS::Field::roomData.moving_platforms) saved_platforms =
      VS::Field::roomData.moving_platforms;
  decltype(VS::Field::roomData.header.moving_platforms_length)
      saved_platform_bytes = VS::Field::roomData.header.moving_platforms_length;
  decltype(VS::Battle::Ai::routeGates) saved_gates = VS::Battle::Ai::routeGates;
  std::array<VS::Actors::ActorRecord, 2> models{};
  std::array<VS::Battle::Actor, 2> actors{};
  std::array<VS::Battle::Ai::ActorAiState, 2> states{};
  std::array<VS::Field::MpdMovingPlatform, 4> platforms{};
  std::array<VS::Battle::Ai::RouteGateEndRecord, 16> gates{};

  PursuitFixture() {
    std::fill_n(VS::Actors::actorRecords.begin(), saved_models.size(), nullptr);
    std::fill_n(VS::Battle::actors.begin(), saved_actors.size(), nullptr);
    std::fill_n(frame.actors, VS::Battle::Ai::kFrameActorSlots, nullptr);
    for (unsigned index = 0; index < states.size(); ++index) {
      VS::Actors::actorRecords[index] = &models[index];
      VS::Battle::actors[index] = &actors[index];
      frame.actors[index] = &states[index];
      actors[index].id = static_cast<int>(index);
      states[index].actor_id = static_cast<std::uint8_t>(index);
      states[index].actor =
          reinterpret_cast<VS::Battle::Ai::EngagementData*>(&actors[index]);
      states[index].model = reinterpret_cast<VS::Battle::Ai::ModelStatePrefix*>(
          &models[index].instance);
      frame.actor_inputs[index] =
          VS::Battle::Ai::CaptureFrameActorInputs(&states[index]);
    }
    VS::Field::roomData.moving_platforms = platforms.data();
    VS::Field::roomData.header.moving_platforms_length = sizeof platforms;
    VS::Battle::Ai::routeGates = gates.data();
    auto& model = models[1].instance;
    model.current_tile_x = 4;
    model.current_tile_z = 6;
    model.current_tile_spare = 0x22;
    model.previous_tile_x = 9;
    model.previous_tile_z = 10;
    model.previous_tile_spare = 0x33;
    model.position.vx = 1234;
    model.position.vz = -129;
    model.grounded_xy = 0x1234FFBF;
    model.grounded_z = 193;
    Approach().target_id = 1;
    CaptureModels();
  }

  ~PursuitFixture() {
    std::copy(saved_models.begin(), saved_models.end(),
              VS::Actors::actorRecords.begin());
    std::copy(saved_actors.begin(), saved_actors.end(),
              VS::Battle::actors.begin());
    VS::Field::roomData.moving_platforms = saved_platforms;
    VS::Field::roomData.header.moving_platforms_length = saved_platform_bytes;
    VS::Battle::Ai::routeGates = saved_gates;
  }

  VS::Battle::Ai::TargetApproachView& Approach() {
    return *reinterpret_cast<VS::Battle::Ai::TargetApproachView*>(&states[0]);
  }

  void UseVisibleInactiveTarget() {
    Approach().relations[1].opaque0_bit1 = 1;
    Approach().relations[1].visible = 1;
  }

  void CaptureModels() {
    frame.models = VS::Battle::Ai::CaptureLiveFrameModelInputs();
  }

  void SetPlatform(unsigned group) {
    platforms[group].current_waypoint = 3;
    platforms[group].waypoints[3].vx = 4 << 19;
    platforms[group].waypoints[3].vz = 6 << 19;
    gates[group * 4 + 3].tile_x = 4;
    gates[group * 4 + 3].tile_z = 6;
    gates[group * 4 + 2].tile_x = static_cast<std::uint8_t>(12 + group);
    gates[group * 4 + 2].tile_z = static_cast<std::uint8_t>(9 + group);
    frame.route_gate_ends = VS::Battle::Ai::DecodeRouteGateEnds(gates);
    frame.moving_platforms = VS::Field::CaptureLiveMovingPlatformQueryInputs();
  }
};
}  // namespace

TEST_CASE("Pursuit refresh reads signed position halfwords in subtile units",
          "[ai][pursuit-targets]") {
  const bool planned = GENERATE(false, true);
  PursuitFixture fixture;
  fixture.models[1].instance.movement_mode = planned ? 1 : 0;
  fixture.CaptureModels();
  fixture.Approach().reserved_f5[0] = 0x55;
  fixture.Approach().reserved_f7[0] = 0x66;
  VS::Battle::Ai::RefreshLiveAiTargetTile(fixture.frame, &fixture.Approach());
  CHECK(fixture.Approach().target_tile_x == (planned ? 254 : 19));
  CHECK(fixture.Approach().target_tile_z == (planned ? 3 : 253));
  CHECK(fixture.Approach().reserved_f5[0] == 0x55);
  CHECK(fixture.Approach().reserved_f7[0] == 0x66);
}

TEST_CASE("Pursuit model captures stay independent after source destruction",
          "[ai][pursuit-targets][frame-model][issue-57]") {
  PursuitFixture fixture;
  std::array<VS::Battle::Ai::FrameContext, 2> frames{fixture.frame,
                                                     fixture.frame};
  {
    auto source = std::make_unique<VS::Actors::ActorRecord>();
    VS::Actors::actorRecords[1] = source.get();
    source->instance.position = {-129, 0, 193, 0};
    frames[0].models = VS::Battle::Ai::CaptureLiveFrameModelInputs();
    source->instance.movement_mode = 1;
    source->instance.grounded_xy = 0x1234FFC0;
    source->instance.grounded_z = -65;
    frames[1].models = VS::Battle::Ai::CaptureLiveFrameModelInputs();
    VS::Actors::actorRecords[1] = nullptr;
  }
  VS::Battle::Ai::RefreshLiveAiTargetTile(frames[0], &fixture.Approach());
  CHECK(fixture.Approach().target_tile_x == 253);
  CHECK(fixture.Approach().target_tile_z == 3);
  VS::Battle::Ai::RefreshLiveAiTargetTile(frames[1], &fixture.Approach());
  CHECK(fixture.Approach().target_tile_x == 255);
  CHECK(fixture.Approach().target_tile_z == 254);
  VS::Battle::Ai::RefreshLiveAiTargetTile(frames[0], &fixture.Approach());
  CHECK(fixture.Approach().target_tile_x == 253);
  CHECK(fixture.Approach().target_tile_z == 3);
}

TEST_CASE(
    "Pursuit refresh preserves coordinates when the cached target is gone",
    "[ai][pursuit-targets]") {
  PursuitFixture fixture;
  fixture.Approach().target_tile_x = 17;
  fixture.Approach().target_tile_z = 18;
  fixture.frame.actors[1] = nullptr;
  VS::Battle::Ai::RefreshLiveFrameActorInputs(fixture.frame, 1);
  VS::Actors::actorRecords[1] = nullptr;
  VS::Battle::Ai::RefreshLiveAiTargetTile(fixture.frame, &fixture.Approach());
  CHECK(fixture.Approach().target_tile_x == 17);
  CHECK(fixture.Approach().target_tile_z == 18);
}

TEST_CASE("Conditional target refresh tests the requested movement mode",
          "[ai][pursuit-targets]") {
  const int mode = GENERATE(0, 1, 2, 3, 4, 5, 6);
  PursuitFixture fixture;
  fixture.states[0].requested_movement_mode = static_cast<std::uint8_t>(mode);
  fixture.states[0].current_movement_mode = 1;
  fixture.Approach().target_tile_x = 17;
  fixture.Approach().target_tile_z = 18;
  VS::Battle::Ai::RefreshLiveAiTargetTileWhenTracking(
      fixture.frame, reinterpret_cast<VS::Battle::Ai::PerceptionUpdateView*>(
                         &fixture.states[0]));
  CHECK(fixture.Approach().target_tile_x == (mode == 1 ? 19 : 17));
  CHECK(fixture.Approach().target_tile_z == (mode == 1 ? 253 : 18));
}

TEST_CASE("Pursuit refresh resolves current and planned moving-platform gates",
          "[ai][pursuit-targets]") {
  const bool planned = GENERATE(false, true);
  const unsigned group = GENERATE(0u, 3u);
  PursuitFixture fixture;
  fixture.SetPlatform(group);
  VS::Field::roomData.moving_platforms = nullptr;
  auto& model = fixture.models[1].instance;
  model.movement_mode = planned ? 1 : 0;
  model.current_tile_layer = model.previous_tile_layer =
      static_cast<std::uint8_t>(group + 2);
  fixture.CaptureModels();
  VS::Battle::Ai::RefreshLiveAiTargetTile(fixture.frame, &fixture.Approach());
  CHECK(fixture.Approach().target_tile_x == (12 + group) * 2);
  CHECK(fixture.Approach().target_tile_z == (9 + group) * 2);
}

TEST_CASE("Approach retains the original missing-cache target-zero distinction",
          "[ai][pursuit-targets]") {
  const int target = GENERATE(0, 1);
  PursuitFixture fixture;
  fixture.frame.actors[target] = nullptr;
  VS::Battle::Ai::RefreshLiveFrameActorInputs(fixture.frame, target);
  VS::Actors::actorRecords[target] = nullptr;
  fixture.states[0].requested_movement_mode = 3;
  fixture.states[0].current_movement_mode = 2;
  CHECK(VS::Battle::Ai::ApproachLiveActor(fixture.frame, &fixture.states[0],
                                          target, 640,
                                          1) == (target == 0 ? 0 : 3));
  CHECK(fixture.states[0].requested_movement_mode == (target == 0 ? 3 : 1));
  CHECK(fixture.states[0].current_movement_mode == (target == 0 ? 2 : 1));
}

TEST_CASE("Approach preserves the full current or planned destination word",
          "[ai][pursuit-targets]") {
  const bool planned = GENERATE(false, true);
  PursuitFixture fixture;
  fixture.UseVisibleInactiveTarget();
  fixture.models[1].instance.movement_mode = planned ? 1 : 0;
  fixture.CaptureModels();
  CHECK(VS::Battle::Ai::ApproachLiveActor(fixture.frame, &fixture.states[0], 1,
                                          640, 1) == 0);
  CHECK(fixture.states[0].destination.word ==
        (planned ? 0x330A0009u : 0x22060004u));
  CHECK(fixture.Approach().target_id == 1);
  CHECK(fixture.Approach().range == 640);
  CHECK(fixture.Approach().previous_range == 640);
  CHECK(fixture.Approach().previous_option == 1);
  CHECK(fixture.states[0].current_movement_mode == 0);
}

TEST_CASE("Approach hands a successful real consumer into the movement mode",
          "[ai][pursuit-targets]") {
  const int mode = GENERATE(0, 1);
  PursuitFixture fixture;
  fixture.states[0].current_movement_mode = static_cast<std::uint8_t>(mode);
  CHECK(VS::Battle::Ai::ApproachLiveActor(fixture.frame, &fixture.states[0], 0,
                                          640, 0) == (mode == 0 ? 3 : 1));
  CHECK(fixture.actors[0].command_opcode == 2);
  CHECK(fixture.actors[0].command_state == 0x80);
  CHECK(fixture.states[0].requested_movement_mode == 1);
  CHECK(fixture.states[0].current_movement_mode == 1);
}

TEST_CASE("Approach platform selection preserves the original other tile bytes",
          "[ai][pursuit-targets]") {
  const int branch = GENERATE(0, 1, 2);
  PursuitFixture fixture;
  fixture.UseVisibleInactiveTarget();
  fixture.SetPlatform(0);
  VS::Field::roomData.moving_platforms = nullptr;
  fixture.models[1].instance.movement_mode = branch == 1 ? 0 : 1;
  fixture.models[1].instance.previous_tile_layer = 2;
  fixture.models[1].instance.support_layer = 2;
  fixture.states[0].routes_by_area = branch == 1 ? 1 : 0;
  fixture.states[0].movement_flags = branch == 2 ? 8 : 0;
  fixture.states[0].destination.word = 0xAABBCCDD;
  fixture.CaptureModels();
  CHECK(VS::Battle::Ai::ApproachLiveActor(fixture.frame, &fixture.states[0], 1,
                                          640, 1) == 0);
  const unsigned expected = branch == 0 ? 0x3309020C : 0xAA09CC0C;
  CHECK(fixture.states[0].destination.word == expected);
  CHECK(fixture.Approach().cached_destination.word == expected);
}
