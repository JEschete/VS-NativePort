#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/ModelInstance.hpp"
#include "Actors/Movement.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActorCleanupLive.hpp"
#include "Battle/Ai/ActorCommandsLive.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/ActorStateStore.hpp"
#include "Battle/Ai/AiViews.hpp"
#include "Battle/Ai/AreaRouteLive.hpp"
#include "Battle/Ai/BossOrbitLive.hpp"
#include "Battle/Ai/CurrentTerrain.hpp"
#include "Battle/Ai/DecisionPrimitivesLive.hpp"
#include "Battle/Ai/FlightMovementLive.hpp"
#include "Battle/Ai/FlightTerrain.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/GroundNavigationLive.hpp"
#include "Battle/Ai/Movement.hpp"
#include "Battle/Ai/MovementBehaviorLive.hpp"
#include "Battle/Ai/Navigation.hpp"
#include "Battle/Ai/OrbitingBoss.hpp"
#include "Battle/Ai/RoomState.hpp"
#include "Battle/Ai/SceneStateStore.hpp"
#include "Battle/Ai/WaypointsLive.hpp"
#include "Battle/Damage.hpp"
#include "Legacy/Psx.hpp"
#include "Platform/CrashHandler.hpp"
#include "State/ScriptFlagsLive.hpp"
#include "TestSupport/RoomInstances.hpp"

using VS::Core::Gte::SVECTOR;

namespace {
unsigned Tile(int x, int z) {
  return static_cast<unsigned>(x) | (static_cast<unsigned>(z) << 16);
}

struct GroundFixture {
  VS::Battle::Ai::FrameContext frame{};
  decltype(VS::Actors::actorRecords) saved_models = VS::Actors::actorRecords;
  decltype(VS::Battle::actors) saved_actors = VS::Battle::actors;
  decltype(VS::Battle::Ai::actorAiStates) saved_states =
      VS::Battle::Ai::actorAiStates;
  decltype(VS::Battle::Ai::tileFlagMap) saved_flags =
      VS::Battle::Ai::tileFlagMap;
  unsigned saved_lengths = VS::Content::battleAiHesitationLengths[0];
  VS::test_support::ScopedRoomAiState room_owner;
  VS::Battle::Ai::RoomAiState& room = room_owner.State();
  std::array<VS::Actors::ActorRecord, 2> models{};
  std::array<VS::Battle::Actor, 2> actors{};
  std::array<VS::Battle::Ai::ActorAiState, 2> states{};
  VS::Field::TerrainCells& heights = frame.heightMap.emplace();
  VS::Field::TerrainCells& flags = frame.tileFlags.emplace();
  std::vector<std::uint8_t>& regions = frame.terrainRegions.emplace(1024);

  GroundFixture() {
    VS::Actors::ResetLiveActorHandles();
    std::memset(room.engaged_mask_bytes.data(), 0,
                sizeof room.engaged_mask_bytes);
    room.engaged_count = 0;
    frame.roomBounds = 0x2020;
    // Geometry-only queries keep value inputs without a room mutation binding.
    frame.room = VS::Battle::Ai::CaptureFrameRoomInputs(&room);
    frame.moving_platforms = VS::Field::MovingPlatformQueryInputs{};
    VS::Battle::Ai::tileFlagMap = flags.data();
    VS::Content::battleAiHesitationLengths[0] = 0x01184614;
    frame.randomState = 40;
    frame.lastBudgetTick = 1;
    const std::array<std::uint8_t, 8> directions{0x30, 0x33, 0x03, 0x13,
                                                 0x10, 0x11, 0x01, 0x31};
    std::copy(directions.begin(), directions.end(), frame.directions);
    ClearCache();
    std::fill_n(frame.actors, VS::Battle::Ai::kFrameActorSlots, nullptr);
    std::fill_n(VS::Actors::actorRecords.begin(), saved_models.size(), nullptr);
    std::fill_n(VS::Battle::actors.begin(), saved_actors.size(), nullptr);
    std::fill_n(VS::Battle::Ai::actorAiStates.begin(), saved_states.size(),
                nullptr);
    for (unsigned index = 0; index < states.size(); ++index) {
      frame.actors[index] = &states[index];
      VS::Battle::Ai::actorAiStates[index] = &states[index];
      VS::Actors::actorRecords[index] = &models[index];
      actors[index].model = &models[index].instance;
      REQUIRE(VS::Actors::InstallLiveActorInstance(
                  index, &actors[index], VS::Actors::ActorShape::kEquipped) !=
              VS::Actors::SpawnedActor::kNone);
      actors[index].id = static_cast<int>(index);
      states[index].actor_id = static_cast<std::uint8_t>(index);
      states[index].actor =
          reinterpret_cast<VS::Battle::Ai::EngagementData*>(&actors[index]);
      states[index].model = reinterpret_cast<VS::Battle::Ai::ModelStatePrefix*>(
          &models[index].instance);
      states[index].collision_radius = 32;
      states[index].body_height = 128;
      states[index].max_range = 32;
      states[index].reserved_b2 = 3;
      states[index].locomotion_flags = 0x42;
      states[index].walk_step = 32;
      states[index].run_step = 64;
      const std::uint16_t step = 128;
      std::memcpy(states[index].step_height_bytes.data(), &step, sizeof(step));
    }
    actors[0].next = VS::Actors::LiveActorIdentity(&actors[1]);
    states[0].tile.word = Tile(8, 8);
    states[0].previous_tile = -1;
    states[0].position.vx = states[0].position.vz = 1088;
    states[0].fine_x = states[0].fine_z = 17;
    models[0].instance.position = states[0].position;
    states[0].movement_target = 16;
    models[1].instance.position.vx = models[1].instance.position.vz = 3000;
    CaptureActors();
    VS::Battle::Ai::CaptureFrameArenaInputs(
        frame, VS::Battle::Ai::LiveSceneStateStore());
  }

  ~GroundFixture() {
    VS::Actors::ResetLiveActorHandles();
    std::copy(saved_models.begin(), saved_models.end(),
              VS::Actors::actorRecords.begin());
    std::copy(saved_actors.begin(), saved_actors.end(),
              VS::Battle::actors.begin());
    std::copy(saved_states.begin(), saved_states.end(),
              VS::Battle::Ai::actorAiStates.begin());
    VS::Battle::Ai::tileFlagMap = saved_flags;
    VS::Content::battleAiHesitationLengths[0] = saved_lengths;
  }

  void ClearCache() {
    frame.ClearDirectionTests();
    std::fill(std::begin(frame.blocker_actor), std::end(frame.blocker_actor),
              0);
  }

  void BindAiState(std::size_t index) {
    REQUIRE(VS::Actors::BindLiveActorAiState(
        VS::Actors::LiveActorIdentity(&actors[index]), &states[index]));
  }

  VS::Battle::Ai::ActorAiState& CaptureOwnedState(std::size_t index) {
    const auto identity = VS::Actors::LiveActorIdentity(&actors.at(index));
    const auto created = VS::Battle::Ai::LiveActorStateStore().Create(identity);
    if (!created) throw std::runtime_error(created.error());
    **created = states.at(index);
    REQUIRE(VS::Actors::BindLiveActorAiState(identity, *created));
    frame.actors[index] = *created;
    frame.actor_bindings[index] =
        VS::Actors::CaptureLiveActorAiBinding(identity);
    return **created;
  }

  void CaptureActors() {
    frame.models = VS::Battle::Ai::CaptureLiveFrameModelInputs();
    frame.roster = VS::Battle::Ai::CaptureLiveFrameRoster(
        frame, VS::Battle::Ai::LiveActorStateStore());
    for (std::size_t slot = 0; slot < frame.actor_inputs.size(); ++slot) {
      VS::Battle::Ai::RefreshLiveFrameActorInputs(frame, slot);
      frame.actor_geometry[slot] =
          VS::Battle::Ai::CaptureFrameActorGeometryInputs(frame.Actor(slot));
    }
  }

  int Occupancy(unsigned tile) {
    CaptureActors();
    return VS::Battle::Ai::LiveDestinationOccupancy(
        frame, reinterpret_cast<VS::Battle::Ai::MoveTargetView*>(&states[0]),
        tile);
  }

  int Blocker(int direction) {
    CaptureActors();
    return VS::Battle::Ai::LiveDirectionalBlockingActor(
        frame, reinterpret_cast<VS::Battle::Ai::MovementPathView*>(&states[0]),
        direction);
  }

  int Walk(int direction) {
    CaptureActors();
    return VS::Battle::Ai::CanLiveActorWalkInDirection(
        frame, reinterpret_cast<VS::Battle::Ai::WanderView*>(&states[0]),
        direction);
  }

  int Step(unsigned to, int direction) {
    CaptureActors();
    return VS::Battle::Ai::CanTraverseLiveTileEdge(
        frame, reinterpret_cast<VS::Battle::Ai::MoveTargetView*>(&states[0]),
        states[0].tile.word, to, direction);
  }

  unsigned Gap(unsigned tile, int direction) {
    return VS::Battle::Ai::FindLiveGapLandingTile(
        frame, reinterpret_cast<VS::Battle::Ai::MoveTargetView*>(&states[0]),
        tile, direction, states[0].tile.word);
  }
};

struct BossRetreatFixture : GroundFixture {
  VS::Battle::Ai::ArenaOrbitState& orbit =
      *VS::Battle::Ai::LiveSceneStateStore().PublishArena(0);
  VS::Battle::Ai::PathPoint saved_step = VS::Battle::Ai::radialRetreatPath[0];

  BossRetreatFixture() {
    const auto identity = VS::Actors::LiveActorIdentity(&actors[1]);
    REQUIRE(VS::Actors::BindLiveActorAiState(identity, &states[1]));
    VS::Battle::Ai::CaptureFrameRoomBinding(
        frame, VS::Battle::Ai::BattleRoomAiRuntime());
    VS::Battle::Ai::CaptureFrameArenaInputs(
        frame, VS::Battle::Ai::LiveSceneStateStore());
    orbit.phase = 1;
    VS::Battle::Ai::radialRetreatPath[0] = {};
    models[0].root_key_pinned = 1;
    models[1].root_key_pinned = 1;
  }

  ~BossRetreatFixture() { VS::Battle::Ai::radialRetreatPath[0] = saved_step; }

  int FinishRetreat() {
    return VS::Battle::Ai::UpdateLiveBossRadialRetreat(
        frame,
        reinterpret_cast<VS::Battle::Ai::RadialRetreatView*>(&states[1]));
  }
};

struct BossStatsFixture : BossRetreatFixture {
  VS::Battle::ActorStats stats{};
  std::int32_t saved_velocity = VS::Battle::Ai::orbitAngularVelocity;
  std::int32_t saved_offset = VS::Battle::Ai::orbitHeightOffset;
  std::uint8_t saved_progress = VS::State::LiveScriptFlag(0xA6);

  BossStatsFixture() {
    VS::Actors::InvalidateLiveActorHandle(1, &actors[1]);
    VS::Battle::actors[1] = nullptr;
    actors[1].stats = &stats;
    const auto identity = VS::Actors::InstallLiveActorInstance(
        1, &actors[1], VS::Actors::ActorShape::kEquipped);
    REQUIRE(identity != VS::Actors::SpawnedActor::kNone);
    REQUIRE(VS::Actors::BindLiveActorAiState(identity, &states[1]));
    actors[0].next = identity;
    states[1].stats = &stats;
    stats.current_hp = 80;
    stats.max_hp = 100;
    stats.limbs[4].hp = 2;
    VS::Battle::Ai::orbitAngularVelocity = 0;
    VS::Battle::Ai::orbitHeightOffset = 0;
    CaptureActors();
  }

  ~BossStatsFixture() {
    VS::Battle::Ai::orbitAngularVelocity = saved_velocity;
    VS::Battle::Ai::orbitHeightOffset = saved_offset;
    VS::State::SetLiveScriptFlag(0xA6, saved_progress);
  }

  void Track() {
    VS::Battle::Ai::UpdateLiveBossOrbitTracking(
        frame,
        reinterpret_cast<VS::Battle::Ai::OrbitTrackingView*>(&states[1]));
  }

  int FinishOrbitRetreat() {
    VS::State::SetLiveScriptFlag(0xA6, 4);
    orbit.attacks_after_retreat = 1;
    return VS::Battle::Ai::UpdateLiveOrbitingBossBehavior(frame, &states[1]);
  }
};

std::array<VS::Battle::Ai::FrameContext, 2> CaptureRosterVariants() {
  VS::Battle::Actor third{};
  VS::Actors::ActorRecord third_model{};
  GroundFixture fixture;
  third.id = 2;
  third.model = &third_model.instance;
  third.command_state = 0xC0;
  const auto identity = VS::Actors::InstallLiveActorInstance(
      2, &third, VS::Actors::ActorShape::kEquipped);
  REQUIRE(identity != VS::Actors::SpawnedActor::kNone);
  third_model.instance.current_tile_x = 4;
  third_model.instance.current_tile_z = 5;
  fixture.models[1].instance.current_tile_x = 9;
  fixture.models[1].instance.current_tile_z = 10;
  fixture.actors[1].next = identity;
  fixture.CaptureActors();
  std::array<VS::Battle::Ai::FrameContext, 2> frames{fixture.frame,
                                                     fixture.frame};
  fixture.actors[0].next = identity;
  third.next = VS::Actors::LiveActorIdentity(&fixture.actors[1]);
  third.command_state = 0;
  fixture.actors[1].next = VS::Actors::SpawnedActor::kNone;
  frames[1].roster = VS::Battle::Ai::CaptureLiveFrameRoster(
      frames[1], VS::Battle::Ai::LiveActorStateStore());
  return frames;
}

std::array<VS::Battle::Ai::FrameContext, 2> CaptureCollisionVariants(
    bool bound) {
  GroundFixture fixture;
  auto& state = bound ? fixture.CaptureOwnedState(1) : fixture.states[1];
  fixture.models[1].instance.movement_mode = 1;
  state.next_position = {1216, 0, 1088, 0};
  fixture.CaptureActors();
  std::array<VS::Battle::Ai::FrameContext, 2> frames{fixture.frame,
                                                     fixture.frame};
  state.next_position = {3000, 0, 3000, 0};
  VS::Battle::Ai::RefreshLiveFrameActorInputs(frames[1], 1);
  return frames;
}

std::array<VS::Battle::Ai::FrameContext, 2> CaptureGeometryVariants(
    bool bound) {
  GroundFixture fixture;
  VS::Actors::ActorRecord named_model{};
  SVECTOR named_position{-1216, -90, 1632, -1};
  std::uint32_t named_tile = 0x7F110209;
  auto* model = bound ? &fixture.models[1] : &named_model;
  auto& state = bound ? fixture.CaptureOwnedState(1) : fixture.states[1];
  state.model = reinterpret_cast<VS::Battle::Ai::ModelStatePrefix*>(model);
  state.native_pointer60 = &named_position;
  state.native_pointer64 = &named_tile;
  state.radius = 16;
  model->instance.position = {1120, 64, 1088, 0};
  fixture.frame.area_routes.emplace()[0] = {0x1800 | (8 << 5) | 8, 0};
  fixture.frame.route_step_directions[3] = 6;
  fixture.flags[8][9] = 0x8000;
  fixture.CaptureActors();
  std::array<VS::Battle::Ai::FrameContext, 2> frames{fixture.frame,
                                                     fixture.frame};
  model->instance.position = {3000, 0, 3000, 0};
  named_position = {2400, 7, -768, 13};
  named_tile = 0x8A030B04;
  frames[1].actor_geometry[1] =
      VS::Battle::Ai::CaptureFrameActorGeometryInputs(&state);
  return frames;
}

std::array<std::int32_t, 2> RouteTowardCapturedActor(
    VS::Battle::Ai::FrameContext& frame) {
  VS::Battle::Ai::ActorAiState observer{};
  observer.tile.word = Tile(8, 8);
  observer.position = {1088, 0, 1088, 0};
  observer.movement_target = 1;
  const auto intent = VS::Battle::Ai::ResolveLiveNavigationAreaRoute(
      frame, reinterpret_cast<VS::Battle::Ai::AreaRouteView*>(&observer), 0, 0);
  CHECK(intent == static_cast<int>(VS::Battle::Ai::CommandIntent::kTurn));
  return {observer.move_x, observer.move_z};
}
}  // namespace

TEST_CASE("Flight obstacles retain their AI models after source teardown",
          "[ai][frame-geometry][issue-57]") {
  auto frames = CaptureGeometryVariants(GENERATE(false, true));
  VS::Battle::Ai::ActorAiState observer{};
  observer.position = {1088, 0, 1088, 0};
  observer.radius = 16;
  observer.max_range = 32;
  observer.body_height = 128;
  const auto query = [&](auto& frame) {
    frame.ClearDirectionTests();
    return VS::Battle::Ai::IsLiveFlightDirectionObstructed(frame, &observer, 6,
                                                           1);
  };
  CHECK(query(frames[0]) == 2);
  CHECK(query(frames[1]) == 0);
  CHECK(query(frames[0]) == 2);
}

TEST_CASE("Area turns own named position links independently of models",
          "[ai][frame-geometry][issue-57]") {
  auto frames = CaptureGeometryVariants(GENERATE(false, true));
  CHECK(RouteTowardCapturedActor(frames[0]) ==
        std::array<std::int32_t, 2>{-1216, 1632});
  CHECK(RouteTowardCapturedActor(frames[1]) ==
        std::array<std::int32_t, 2>{2400, -768});
  CHECK(RouteTowardCapturedActor(frames[0]) ==
        std::array<std::int32_t, 2>{-1216, 1632});
}

TEST_CASE("Owned AI model refusal leaves independent route inputs usable",
          "[ai][frame-geometry][issue-57]") {
  auto frames = CaptureGeometryVariants(false);
  VS::Actors::ActorRecord foreign{};
  VS::Actors::ActorRecord expected{};
  VS::Battle::Ai::ActorAiState source{};
  SVECTOR position{320, -128, -640, 0};
  source.model = reinterpret_cast<VS::Battle::Ai::ModelStatePrefix*>(&foreign);
  source.native_pointer60 = &position;
  const bool missing_body = GENERATE(false, true);
  const VS::Actors::ActorRecord* body = missing_body ? nullptr : &expected;
  frames[0].actor_geometry[1] =
      VS::Battle::Ai::CaptureFrameActorGeometryInputs(&source, body);
  CHECK_FALSE(frames[0].actor_geometry[1].model);
  CHECK(RouteTowardCapturedActor(frames[0]) ==
        std::array<std::int32_t, 2>{320, -640});
}

TEST_CASE("Primary flag captures preserve prefix-only read-only sources",
          "[ai][primary-model-inputs][frame-actor-binding][issue-57]") {
  GroundFixture fixture;
  fixture.frame.room_generation =
      VS::Battle::Ai::CaptureLiveFrameContinuation().room_generation;
  VS::Battle::Ai::WanderRecordView model{};
  static_assert(sizeof(model) == 12);
  model.flags = 1u << 21;
  VS::Battle::Ai::ActorAiState source{};
  source.model = reinterpret_cast<VS::Battle::Ai::ModelStatePrefix*>(&model);
  const VS::Battle::Ai::FrameActorBinding binding(fixture.frame, &source);
  const auto captured = binding.CaptureFlightFlag();
  CHECK(captured == true);
  CHECK(binding.Get() == &source);

  model.flags = 0;
  VS::Battle::Ai::InvalidateSessionBindings();
  CHECK(binding.Get() == nullptr);
  CHECK(binding.CaptureFlightFlag() == false);
  CHECK(captured == true);
  source.model = nullptr;
  CHECK_FALSE(binding.CaptureFlightFlag().has_value());
}

TEST_CASE("Primary facing captures outlive a distinct bare model instance",
          "[ai][primary-model-inputs][frame-actor-binding][issue-57]") {
  const auto captured = [] {
    GroundFixture fixture;
    VS::Actors::ModelInstance model{};
    model.motion_locked = 1;
    model.facing = -1234;
    model.look_yaw = 0xA7B9;
    VS::Battle::Ai::ActorAiState source{};
    source.model = reinterpret_cast<VS::Battle::Ai::ModelStatePrefix*>(&model);
    return VS::Battle::Ai::FrameActorBinding(fixture.frame, &source)
        .CaptureFacing();
  }();
  if (captured) {
    CHECK(captured->flies);
    CHECK(captured->facing == -1234);
    CHECK(captured->look_yaw == 0xA7B9);
  } else {
    FAIL("A primary model-instance capture lost its source");
  }
}

TEST_CASE("Primary geometry owns links independently of an invalid model",
          "[ai][primary-model-inputs][frame-actor-binding][issue-57]") {
  GroundFixture fixture;
  const auto identity = VS::Actors::LiveActorIdentity(&fixture.actors[0]);
  REQUIRE(VS::Actors::BindLiveActorAiState(identity, &fixture.states[0]));
  VS::Battle::Ai::ModelStatePrefix foreign{};
  VS::Actors::MotionVector position{-320, 128, -640, -17};
  std::uint32_t tile = 0x87654321;
  auto& source = fixture.states[0];
  source.model = &foreign;
  source.native_pointer60 = &position;
  source.native_pointer64 = &tile;
  const VS::Battle::Ai::FrameActorBinding binding(fixture.frame, &source);
  const auto captured_model = binding.CaptureModel();
  const auto captured_position = binding.CapturePositionLink();
  const auto captured_tile = binding.CaptureTileLink();
  position = {};
  tile = 0;
  if (!captured_model) {
    CHECK(captured_model.error() == "AI model is not its published body");
  } else {
    FAIL("Primary geometry accepted an unrelated model prefix");
  }
  CHECK(captured_position == VS::Actors::MotionVector{-320, 128, -640, -17});
  CHECK(captured_tile == 0x87654321);
}

TEST_CASE("Live boss retreat clears only its bound model's root-key pin",
          "[ai][primary-model-inputs][boss-orbit][issue-57]") {
  BossRetreatFixture fixture;
  CHECK(fixture.FinishRetreat() == 1);
  CHECK(fixture.models[1].root_key_pinned == 0);
  CHECK(fixture.models[0].root_key_pinned == 1);
  CHECK(fixture.orbit.phase == 0);
}

TEST_CASE("Live boss tracking evaluates its direct stats",
          "[ai][boss-orbit][primary-stats-inputs][issue-57]") {
  BossStatsFixture fixture;
  fixture.Track();
  CHECK(fixture.orbit.health_phase == 0);
  fixture.stats.current_hp = 20;
  fixture.Track();
  CHECK(fixture.orbit.health_phase == 1);
}

TEST_CASE("Live boss tracking keeps caller-managed direct stats distinct",
          "[ai][boss-orbit][primary-stats-inputs][issue-57]") {
  BossStatsFixture fixture;
  REQUIRE(VS::Actors::UnbindLiveActorAiState(fixture.actors[0].next,
                                             &fixture.states[1]));
  VS::Battle::ActorStats direct{};
  direct.current_hp = 20;
  direct.max_hp = 100;
  fixture.states[1].stats = &direct;
  fixture.Track();
  CHECK(fixture.orbit.health_phase == 1);
}

TEST_CASE("Live boss tracking refuses a foreign direct stats component",
          "[.ai-boss-primary-stats-mismatch]") {
  VS::Platform::InstallCrashHandler();
  BossStatsFixture fixture;
  VS::Battle::ActorStats foreign{};
  foreign.current_hp = 20;
  foreign.max_hp = 100;
  fixture.states[1].stats = &foreign;
  fixture.Track();
  CAPTURE(fixture.orbit.health_phase);
  FAIL("Boss tracking accepted another actor's stats through its native AI");
}

TEST_CASE("Live boss retreat queues the closing attack on its linked actor",
          "[ai][boss-orbit][primary-stats-inputs][issue-57]") {
  BossStatsFixture fixture;
  CHECK(fixture.FinishOrbitRetreat() == 1);
  CHECK(fixture.actors[1].command_opcode ==
        static_cast<std::uint8_t>(VS::Battle::Ai::CommandOpcode::kAttack));
  CHECK(fixture.actors[1].command_state == 0x80);
}

TEST_CASE("Live boss closing attacks use the caller-managed linked core",
          "[ai][boss-orbit][primary-stats-inputs][issue-57]") {
  BossStatsFixture fixture;
  REQUIRE(VS::Actors::UnbindLiveActorAiState(fixture.actors[0].next,
                                             &fixture.states[1]));
  fixture.stats.limbs[4].hp = 0;
  VS::Battle::Actor linked{};
  VS::Battle::ActorStats linked_stats{};
  linked_stats.limbs[4].hp = 2;
  linked.stats = &linked_stats;
  fixture.states[1].actor =
      reinterpret_cast<VS::Battle::Ai::EngagementData*>(&linked);
  CHECK(fixture.FinishOrbitRetreat() == 1);
  CHECK(linked.command_opcode ==
        static_cast<std::uint8_t>(VS::Battle::Ai::CommandOpcode::kAttack));
}

TEST_CASE("Live boss retreat refuses a foreign linked command recipient",
          "[.ai-boss-linked-actor-mismatch]") {
  VS::Platform::InstallCrashHandler();
  BossStatsFixture fixture;
  VS::Battle::Actor foreign{};
  VS::Battle::ActorStats foreign_stats{};
  foreign_stats.limbs[4].hp = 2;
  foreign.stats = &foreign_stats;
  fixture.states[1].actor =
      reinterpret_cast<VS::Battle::Ai::EngagementData*>(&foreign);
  CHECK(fixture.FinishOrbitRetreat() == 1);
  CAPTURE(foreign.command_opcode, static_cast<unsigned>(foreign.command_state));
  FAIL("Boss retreat queued its attack on another actor through native AI");
}

TEST_CASE("Ground queries own planned actor positions after source teardown",
          "[ai][frame-actor-inputs][issue-57]") {
  auto frames = CaptureCollisionVariants(GENERATE(false, true));
  VS::Battle::Ai::ActorAiState observer{};
  observer.tile.word = Tile(8, 8);
  observer.position = {1088, 0, 1088, 0};
  observer.collision_radius = 32;
  observer.body_height = 128;
  observer.max_range = 32;
  const auto query = [&](auto& frame) {
    return VS::Battle::Ai::LiveDestinationOccupancy(
        frame, reinterpret_cast<VS::Battle::Ai::MoveTargetView*>(&observer),
        Tile(9, 8));
  };
  CHECK(query(frames[0]) == -1);
  CHECK(query(frames[1]) == 1);
  CHECK(query(frames[0]) == -1);
}

TEST_CASE("Native tile commands refresh only their frame's actor inputs",
          "[ai][frame-actor-inputs][issue-57]") {
  GroundFixture fixture;
  fixture.models[1].instance.movement_mode = 1;
  fixture.states[1].collision_radius = 128;
  fixture.states[1].next_tile.word = Tile(9, 8);
  fixture.CaptureActors();
  auto independent = fixture.frame;
  fixture.frame.randomState = 0x1234;
  fixture.frame.walk_valid = 0x55;
  const auto query = [&](auto& frame) {
    return VS::Battle::Ai::LiveDestinationOccupancy(
        frame,
        reinterpret_cast<VS::Battle::Ai::MoveTargetView*>(&fixture.states[0]),
        Tile(10, 8));
  };
  CHECK(query(fixture.frame) == 1);
  VS::Battle::Ai::IssueLiveActorCommand(fixture.frame, &fixture.states[1], 13);
  CHECK(query(fixture.frame) == -1);
  CHECK(query(independent) == 1);
  const std::array<std::uint32_t, 2> work{fixture.frame.randomState,
                                          fixture.frame.walk_valid};
  CHECK(work == std::array<std::uint32_t, 2>{0x1234, 0x55});
}

TEST_CASE("Navigation rosters retain independent order after actor teardown",
          "[ai][frame-roster][issue-57]") {
  auto frames = CaptureRosterVariants();
  VS::Battle::Ai::ActorAiState observer{};
  observer.actor_id = 3;
  observer.relations[1].classification = 2;
  observer.relations[2].classification = 2;
  unsigned tile = 0;
  CHECK(VS::Battle::Ai::FindLiveActorByRelationship(frames[0], &observer, &tile,
                                                    2) == 1);
  CHECK(tile == Tile(9, 10));
  CHECK(VS::Battle::Ai::FindLiveActorByRelationship(frames[1], &observer, &tile,
                                                    2) == 2);
  CHECK(tile == Tile(4, 5));
  CHECK(VS::Battle::Ai::FindLiveActorByRelationship(frames[0], &observer,
                                                    nullptr, 2) == 1);
  CHECK(frames[0].RosterInputs().command_states[2] == 0xC0);
  CHECK(frames[1].RosterInputs().command_states[2] == 0);
}

TEST_CASE("Navigation rosters retain identities after leader replacement",
          "[ai][frame-roster][issue-57]") {
  GroundFixture fixture;
  VS::Battle::Actor foreign{};
  foreign.id = 15;
  fixture.actors[1].id = 15;
  fixture.CaptureActors();
  VS::Battle::actors[0] = &foreign;
  fixture.states[0].relations[1].classification = 2;
  CHECK(VS::Battle::Ai::FindLiveActorByRelationship(
            fixture.frame, &fixture.states[0], nullptr, 2) == 1);
}

TEST_CASE("Malformed navigation rosters retain deferred query errors",
          "[ai][frame-roster][issue-57]") {
  const auto kind = GENERATE(0, 1, 2);
  GroundFixture fixture;
  VS::Battle::Actor foreign{};
  if (kind == 0) {
    fixture.actors[1].next = VS::Actors::LiveActorIdentity(&fixture.actors[0]);
  } else if (kind == 1) {
    VS::Actors::InvalidateLiveActorHandle(1, &fixture.actors[1]);
  } else {
    VS::Actors::ResetLiveActorHandles();
    foreign.id = 16;
    VS::Battle::actors[0] = &foreign;
  }
  fixture.CaptureActors();
  CHECK_FALSE(fixture.frame.roster);
  CHECK(fixture.Occupancy(Tile(32, 8)) == 0);
}

TEST_CASE(
    "Ground occupancy rejects reservations, room edges and exact cell masks",
    "[ai][ground-query]") {
  GroundFixture fixture;
  CHECK(fixture.Occupancy(Tile(9, 8)) == 1);
  CHECK(fixture.Occupancy(Tile(32, 8)) == 0);
  CHECK(fixture.Occupancy(Tile(8, 32)) == 0);
  fixture.states[0].previous_tile = static_cast<int>(0xAA080009);
  CHECK(fixture.Occupancy(Tile(9, 8)) == 0);
  fixture.states[0].previous_tile = -1;
  for (unsigned bit = 0; bit < 16; ++bit) {
    fixture.flags[8][9] = static_cast<std::uint16_t>(1u << bit);
    CAPTURE(bit);
    CHECK(fixture.Occupancy(Tile(9, 8)) ==
          ((0x80B0u & (1u << bit)) != 0 ? 0 : 1));
  }
  fixture.states[0].terrain_reject_mask = 2;
  fixture.flags[8][9] = 0x200;
  CHECK(fixture.Occupancy(Tile(9, 8)) == 0);
}

TEST_CASE("Flight ground queries use tile coordinates and reject room edges",
          "[ai][flight][terrain]") {
  GroundFixture fixture;
  fixture.room.min_tile_x = 0;
  fixture.room.max_tile_x = 31;
  fixture.room.min_tile_z = 0;
  fixture.room.max_tile_z = 31;
  VS::Battle::Ai::CaptureFrameRoomBinding(
      fixture.frame, VS::Battle::Ai::BattleRoomAiRuntime());

  auto& state = fixture.states[1];
  state.tile.word = Tile(8, 13) | 0x40000000u;
  state.previous_tile = -1;
  fixture.heights[13][9] = 1023;
  CHECK(VS::Battle::Ai::LowestReachableGroundHeight(
            VS::Battle::Ai::ActorFlightNeighborhood(fixture.frame, state),
            6 << 9) == -64);

  state.tile.word = Tile(31, 13) | 0x40000000u;
  fixture.ClearCache();
  CHECK(VS::Battle::Ai::LowestReachableGroundHeight(
            VS::Battle::Ai::ActorFlightNeighborhood(fixture.frame, state),
            6 << 9) == 0);
}

TEST_CASE("Flight terrain helpers preserve sampled heights and room ceiling",
          "[ai][flight][terrain]") {
  GroundFixture fixture;
  fixture.heights[13][9] = 1023;
  CHECK(VS::Battle::Ai::MinimumAiGroundHeightAlongSegment(
            VS::Battle::Ai::CurrentTerrain(fixture.frame), 8 * 128 + 64,
            13 * 128 + 64, 10 * 128 + 64, 13 * 128 + 64) == -64);

  fixture.room.flight_ceiling = 512;
  auto& runtime = VS::Battle::Ai::BattleRoomAiRuntime();
  CHECK(VS::Battle::Ai::RoomNavigationCeilingHeight(runtime) == 512);
  runtime.ReleaseRoomAiMap();
  CHECK(VS::Battle::Ai::RoomNavigationCeilingHeight(runtime) == 0);
}

TEST_CASE(
    "Height-filtered live movement uses and restores its private directions",
    "[ai][frame-terrain][ground-query][area-route][issue-57]") {
  GroundFixture fixture;
  fixture.regions[8 * 32 + 8] = 0xFF;
  auto source = fixture.regions;
  fixture.frame.area_routes.emplace();
  const auto independent = fixture.frame;
  for (int x = 9; x < 32; ++x) fixture.heights[8][x] = 1;
  auto& state = fixture.states[0];
  state.move_x = state.position.vx + 128;
  state.move_z = state.position.vz;
  CHECK(fixture.Walk(6) == 0);
  fixture.ClearCache();

  VS::Battle::Ai::MoveLiveWithHeightFilteredDirections(
      fixture.frame,
      reinterpret_cast<VS::Battle::Ai::TerrainMoveView*>(&state));
  CHECK((fixture.frame.walk_passable & 0x40) != 0);
  const std::array actual{fixture.frame.movementResult,
                          static_cast<int>(fixture.actors[0].command_opcode),
                          fixture.actors[0].command_arg0 & 0xFFFF};
  const std::array expected{7, 9, 6 << 9};
  CHECK(actual == expected);
  CHECK(fixture.regions[8 * 32 + 8] == 0xFF);
  CHECK(source[8 * 32 + 8] == 0xFF);
  CHECK(independent.terrainRegions == fixture.frame.terrainRegions);
}

TEST_CASE(
    "Ground occupancy uses inclusive actor bounds and vertical separation",
    "[ai][ground-query]") {
  const int offset = GENERATE(-65, -64, 0, 64, 65);
  const int height = GENERATE(-129, -128, 0, 128, 129);
  GroundFixture fixture;
  fixture.models[1].instance.position.vx =
      static_cast<std::int16_t>(1216 + offset);
  fixture.models[1].instance.position.vz = 1088;
  fixture.models[1].instance.position.vy = static_cast<std::int16_t>(height);
  CHECK(fixture.Occupancy(Tile(9, 8)) ==
        (offset >= -64 && offset <= 64 && height >= -128 && height <= 128 ? -1
                                                                          : 1));
}

TEST_CASE("Ground occupancy reads planned positions and native non-AI volumes",
          "[ai][ground-query]") {
  GroundFixture fixture;
  fixture.models[1].instance.movement_mode = 1;
  fixture.states[1].next_position.vx = 1216;
  fixture.states[1].next_position.vz = 1088;
  CHECK(fixture.Occupancy(Tile(9, 8)) == -1);
  fixture.frame.actors[1] = nullptr;
  CHECK(fixture.Occupancy(Tile(9, 8)) == 1);
  fixture.models[1].instance.position.vx = 1264;
  fixture.models[1].instance.position.vz = 1088;
  fixture.models[1].occupancy_radius = 16;
  fixture.models[1].occupancy_height = 128;
  CHECK(fixture.Occupancy(Tile(9, 8)) == -1);
  fixture.models[1].instance.position.vx = 1265;
  CHECK(fixture.Occupancy(Tile(9, 8)) == 1);
}

TEST_CASE("Directional actor blockers are forward-only and cached by direction",
          "[ai][ground-query]") {
  GroundFixture fixture;
  fixture.models[1].instance.position.vx = 1216;
  fixture.models[1].instance.position.vz = 1088;
  CHECK(fixture.Blocker(6) == 2);
  CHECK(fixture.frame.blocker_valid == 0x40);
  fixture.models[1].instance.position.vx = 3000;
  CHECK(fixture.Blocker(6) == 2);
  fixture.ClearCache();
  CHECK(fixture.Blocker(6) == 0);
  fixture.models[1].instance.position.vx = 1119;
  fixture.ClearCache();
  CHECK(fixture.Blocker(6) == 0);
}

TEST_CASE("Ground walking covers every direction and closes room boundaries",
          "[ai][ground-query]") {
  const int direction = GENERATE(0, 1, 2, 3, 4, 5, 6, 7);
  GroundFixture fixture;
  CHECK(fixture.Walk(direction) == 1);
  CHECK((fixture.frame.walk_valid & (1u << direction)) != 0);
  fixture.states[0].tile.word = Tile(0, 8);
  fixture.states[0].position.vx = 32;
  fixture.states[0].fine_x = 0;
  fixture.ClearCache();
  CHECK(fixture.Walk(2) == 0);
}

TEST_CASE("Ground walk flags honor floor override, areas, layers and caching",
          "[ai][ground-query]") {
  GroundFixture fixture;
  fixture.flags[8][9] = 0x10;
  CHECK(fixture.Walk(6) == 0);
  fixture.flags[8][9] = 0;
  CHECK(fixture.Walk(6) == 0);
  fixture.ClearCache();
  CHECK(fixture.Walk(6) == 1);
  fixture.flags[8][9] = 0x10;
  fixture.states[0].ignore_floor_mask = 1;
  fixture.ClearCache();
  CHECK(fixture.Walk(6) == 1);
}

TEST_CASE("Ground walk respects area exceptions and higher terrain layers",
          "[ai][ground-query]") {
  GroundFixture fixture;
  fixture.flags[8][9] = 1;
  fixture.states[0].routes_by_area = 1;
  CHECK(fixture.Walk(6) == 0);
  fixture.states[0].reserved154_area = 1;
  fixture.ClearCache();
  CHECK(fixture.Walk(6) == 1);
  fixture.flags[8][9] = 0;
  fixture.frame.area_routes.emplace();
  fixture.heights[8][9] = 0x400;
  fixture.ClearCache();
  CHECK(fixture.Walk(6) == 0);
}

TEST_CASE("Tile steps enforce configured gaps, slopes and movement disable",
          "[ai][ground-query]") {
  GroundFixture fixture;
  CHECK(fixture.Step(Tile(9, 8), 6) == 1);
  fixture.states[0].ground_moves_disabled = 1;
  CHECK(fixture.Step(Tile(9, 8), 6) == 0);
  fixture.states[0].ground_moves_disabled = 0;
  fixture.states[0].limits_climbs = 1;
  fixture.heights[8][9] = 3;
  fixture.ClearCache();
  CHECK(fixture.Step(Tile(9, 8), 6) == 0);
  fixture.states[0].movement_flags = 8;
  fixture.ClearCache();
  CHECK(fixture.Step(Tile(9, 8), 6) == 1);
}

TEST_CASE("Tile steps use typed target positions for the approach radius",
          "[ai][ground-query]") {
  GroundFixture fixture;
  auto& approach = *reinterpret_cast<VS::Battle::Ai::TargetApproachView*>(
      &fixture.states[0]);
  approach.target_id = 1;
  approach.range = 160;
  fixture.states[0].approach_only_edges = 1;
  fixture.states[0].requested_movement_mode = 1;
  fixture.states[0].destination.word = Tile(10, 8);
  fixture.models[1].instance.position.vx = 1216;
  fixture.models[1].instance.position.vz = 1088;
  fixture.states[1].collision_radius = 0;
  CHECK(fixture.Step(Tile(9, 8), 6) == -1);
}

TEST_CASE("Gap landing retains the strict step threshold and packed result",
          "[ai][ground-query]") {
  const int holes = GENERATE(1, 2, 3);
  GroundFixture fixture;
  for (int index = 1; index <= holes; ++index) {
    fixture.flags[8][8 + index] = 0x20;
  }
  const auto result = fixture.Gap(Tile(9, 8), 6);
  CHECK((result & 0xFFFFFFu) == Tile(9 + holes, 8));
  CHECK((result >> 24) == (holes < 3 ? 1 : 0));
}

TEST_CASE("Gap scans stop safely at a room edge without wrapping",
          "[ai][ground-query]") {
  GroundFixture fixture;
  for (int x = 9; x < 32; ++x) fixture.flags[8][x] = 0x20;
  CHECK(fixture.Gap(Tile(9, 8), 6) == 0);
}

TEST_CASE(
    "Detour boundaries preserve low flags and original coordinate overlap",
    "[ai][ground-motion]") {
  GroundFixture fixture;
  fixture.states[0].navigation_flags = 0xAA155555;
  fixture.states[0].destination.word = Tile(31, 8);
  VS::Battle::Ai::SetLiveDetourBoundary(&fixture.states[0]);
  CHECK(fixture.states[0].navigation_flags ==
        ((0xAA155555u & 0x3FFFFFu) | (32u << 22)));
}

TEST_CASE("Detour progress detects five repeated tiles and preserves RNG order",
          "[ai][ground-motion]") {
  GroundFixture fixture;
  fixture.states[0].movement_enabled = 1;
  const auto tile = fixture.states[0].tile.word;
  std::memcpy(fixture.states[0].detour_tile_bytes.data(), &tile, sizeof(tile));
  fixture.states[0].detour_repeats = 4;
  fixture.states[0].movement_wait = 15;
  CHECK(VS::Battle::Ai::RefreshLiveDetourProgress(
            fixture.frame, &fixture.states[0], 0x12345678) ==
        ((0x12345678u & 0xFFFFF01Fu) | (126u << 5)));
  CHECK(fixture.states[0].recovery_frames == 120);
  CHECK(fixture.states[0].detour_repeats == 0);
  CHECK(fixture.states[0].movement_wait == 0);
  CHECK(fixture.frame.randomState == 40);
}

TEST_CASE("Non-enabled detour progress draws once and retains the short plan",
          "[ai][ground-motion]") {
  GroundFixture fixture;
  fixture.frame.randomState = 3;
  const unsigned result = VS::Battle::Ai::RefreshLiveDetourProgress(
      fixture.frame, &fixture.states[0], 0);
  CHECK(((result >> 5) & 127) == 31);
  CHECK(fixture.frame.randomState == 4);
}

TEST_CASE("Cardinal passability visits exactly four ordered callbacks",
          "[ai][ground-motion]") {
  GroundFixture fixture;
  fixture.states[0].candidate_count = 0;
  auto callback = [](VS::Battle::Ai::FrameContext& frame,
                     VS::Battle::Ai::MovementPathView* view,
                     int direction) -> int {
    auto& state = *reinterpret_cast<VS::Battle::Ai::ActorAiState*>(view);
    state.candidate_count = state.candidate_count * 10 + direction + 1;
    frame.movementResult |= 1 << direction;
    return direction == 0 || direction == 4;
  };
  CHECK(VS::Battle::Ai::LiveCardinalPassabilityMask(
            fixture.frame,
            reinterpret_cast<VS::Battle::Ai::MovementPathView*>(
                &fixture.states[0]),
            callback) == 10);
  CHECK(fixture.states[0].candidate_count == 1357);
  CHECK(fixture.frame.movementResult == 0x55);
}

TEST_CASE("Path callbacks refuse same-address AI component replacement",
          "[.ai-source-replaced-callback]") {
  VS::Platform::InstallCrashHandler();
  GroundFixture fixture;
  const auto identity = VS::Actors::LiveActorIdentity(&fixture.actors[0]);
  REQUIRE(VS::Actors::BindLiveActorAiState(identity, &fixture.states[0]));
  const auto replace = [](VS::Battle::Ai::FrameContext&,
                          VS::Battle::Ai::MovementPathView* view, int) {
    auto* state = reinterpret_cast<VS::Battle::Ai::ActorAiState*>(view);
    const auto owner = VS::Actors::LiveActorIdentityAt(0);
    REQUIRE(VS::Actors::UnbindLiveActorAiState(owner, state));
    REQUIRE(VS::Actors::BindLiveActorAiState(owner, state));
    state->heading = 1234;
    return 0;
  };
  VS::Battle::Ai::LiveCardinalPassabilityMask(
      fixture.frame,
      reinterpret_cast<VS::Battle::Ai::MovementPathView*>(&fixture.states[0]),
      replace);
  FAIL("A path callback reloaded a replaced AI component");
}

TEST_CASE("Flight queries refuse a foreign owned primary model",
          "[.ai-primary-model-mismatch]") {
  VS::Platform::InstallCrashHandler();
  GroundFixture fixture;
  const auto identity = VS::Actors::LiveActorIdentity(&fixture.actors[0]);
  REQUIRE(VS::Actors::BindLiveActorAiState(identity, &fixture.states[0]));
  VS::Battle::Ai::ModelStatePrefix foreign{};
  fixture.states[0].model = &foreign;
  VS::Battle::Ai::IsLiveFlightDirectionObstructed(fixture.frame,
                                                  &fixture.states[0], 6, 1);
  FAIL("A flight query read a model outside its primary actor ownership");
}

TEST_CASE("Boss retreat refuses a foreign owned primary model",
          "[.ai-boss-primary-model-mismatch]") {
  VS::Platform::InstallCrashHandler();
  BossRetreatFixture fixture;
  VS::Actors::ActorRecord foreign{};
  foreign.root_key_pinned = 1;
  fixture.states[1].model =
      reinterpret_cast<VS::Battle::Ai::ModelStatePrefix*>(&foreign);
  fixture.FinishRetreat();
  FAIL("Boss retreat mutated a model outside its primary actor ownership");
}

TEST_CASE("Path callbacks refuse publication into a successor room",
          "[.ai-source-retired-room-callback]") {
  VS::Platform::InstallCrashHandler();
  GroundFixture fixture;
  fixture.frame.room_generation =
      VS::Battle::Ai::CaptureLiveFrameContinuation().room_generation;
  const auto retire = [](VS::Battle::Ai::FrameContext&,
                         VS::Battle::Ai::MovementPathView*, int) {
    VS::Battle::Ai::InvalidateSessionBindings();
    return 0;
  };
  VS::Battle::Ai::LiveCardinalPassabilityMask(
      fixture.frame,
      reinterpret_cast<VS::Battle::Ai::MovementPathView*>(&fixture.states[0]),
      retire);
  FAIL("A path callback continued after room retirement");
}

TEST_CASE("Existing detour initialization does not consume random draws",
          "[ai][ground-motion]") {
  GroundFixture fixture;
  fixture.states[0].run_requested = 1;
  auto passable = [](VS::Battle::Ai::FrameContext&,
                     VS::Battle::Ai::MovementPathView*, int) { return 1; };
  CHECK(VS::Battle::Ai::InitializeLiveObstacleDetour(
            fixture.frame, &fixture.states[0], 0x20, passable) ==
        (0x20u | (15u << 18)));
  CHECK(fixture.states[0].detour_run == 1);
  CHECK(fixture.frame.randomState == 40);
}

TEST_CASE("Hesitation only draws for a fresh non-poll request",
          "[ai][ground-motion]") {
  GroundFixture fixture;
  CHECK(VS::Battle::Ai::UpdateLiveHesitationTurn(
            fixture.frame, &fixture.states[0], 0, 3, 1) == 0);
  CHECK(fixture.frame.randomState == 40);
  CHECK(VS::Battle::Ai::UpdateLiveHesitationTurn(
            fixture.frame, &fixture.states[0], 0, 1, 1) == 0);
  CHECK(fixture.frame.randomState == 41);
  CHECK(VS::Battle::Ai::UpdateLiveHesitationTurn(
            fixture.frame, &fixture.states[0], 128, 1, 6) == 1);
  CHECK(fixture.states[0].movement_mode_counters[12] == 1);
  CHECK(fixture.states[0].facing_hesitation_count == 69);
}

TEST_CASE("Hesitation phase thresholds execute the actual timed-turn consumer",
          "[ai][ground-motion]") {
  const int count = GENERATE(1, 2, 17, 18, 52, 53, 70);
  GroundFixture fixture;
  fixture.states[0].movement_mode_counters[2] = 1;
  fixture.states[0].movement_mode_counters[3] =
      static_cast<std::uint8_t>(count);
  CHECK(VS::Battle::Ai::UpdateLiveHesitationTurn(
            fixture.frame, &fixture.states[0], 128, 1, 1) == (count >= 2));
  CHECK(fixture.states[0].movement_mode_counters[3] == count - 1);
  CHECK(fixture.states[0].heading == (count >= 53   ? 0x320
                                      : count >= 18 ? -0x320
                                                    : 0));
  CHECK(fixture.actors[0].command_opcode == 6);
  CHECK(fixture.states[0].turn_step == 64);
}

TEST_CASE("Vertical gait selection retains source priorities and output widths",
          "[ai][ground-motion]") {
  const int running = GENERATE(0, 1);
  GroundFixture fixture;
  fixture.states[0].run_requested = static_cast<std::uint8_t>(running);
  fixture.states[0].locomotion_flags = 0x3010;
  fixture.states[0].walk_step = 17;
  fixture.states[0].run_step = 93;
  int value = -1, code = -1;
  CHECK(VS::Battle::Ai::SelectLiveActorVerticalMovementStep(
            &fixture.states[0], &value, &code) == 1);
  CHECK(code == (running ? 10 : 9));
  CHECK(value == (running ? 93 : 17));
}

TEST_CASE("Room contact flags preserve all original shift/sign cases",
          "[ai][ground-motion]") {
  const unsigned bit = GENERATE(0u, 1u, 5u, 7u, 8u, 30u, 31u);
  GroundFixture fixture;
  fixture.room.reserved_e_prefix[0] = 0x55;
  const unsigned mask = 1u << bit;
  VS::Battle::Ai::SetLiveAiContactOccupancy(static_cast<int>(bit));
  CHECK(fixture.room.reserved_e_prefix[0] ==
        static_cast<std::uint8_t>(bit == 31 ? 0 : 0x55u | mask));
  fixture.room.reserved_e_prefix[0] = 0x55;
  VS::Battle::Ai::ClearLiveAiContactOccupancy(static_cast<int>(bit));
  CHECK(fixture.room.reserved_e_prefix[0] ==
        static_cast<std::uint8_t>(bit == 31 ? 0xFF : 0x55u & ~mask));
}

TEST_CASE(
    "Free ground dispatch emits a real walk packet toward a clear heading",
    "[ai][ground-motion]") {
  GroundFixture fixture;
  fixture.states[0].destination.word = Tile(10, 8);
  VS::Battle::Ai::DispatchLiveAiLocomotionMode(fixture.frame,
                                               &fixture.states[0], 1, 3072);
  CHECK(fixture.states[0].is_stuck == 1);
  CHECK(fixture.actors[0].command_opcode == 9);
  CHECK(fixture.actors[0].command_state == 0x80);
}

TEST_CASE("Gate release precedes movement when the actor is off its link tile",
          "[ai][ground-motion]") {
  GroundFixture fixture;
  fixture.states[0].route_gate = 3;
  fixture.room.reserved_e_prefix[0] = 0xFF;
  VS::Battle::Ai::CaptureFrameRoomBinding(
      fixture.frame, VS::Battle::Ai::BattleRoomAiRuntime());
  VS::Battle::Ai::MoveLiveActorTowardDestinationTile(fixture.frame,
                                                     &fixture.states[0], 0);
  CHECK(fixture.states[0].route_gate == 0);
  CHECK(fixture.room.reserved_e_prefix[0] == 0xF7);
  unsigned exit;
  std::memcpy(&exit, fixture.states[0].route_exit_bytes.data(), sizeof(exit));
  CHECK(exit == 0xFFFFFFFFu);
  CHECK(fixture.actors[0].command_opcode == 0);
}

TEST_CASE("Tile goals inside their radius stop through the real command API",
          "[ai][behavior-continuation]") {
  GroundFixture fixture;
  VS::Battle::Ai::MoveLiveActorToTile(
      fixture.frame,
      reinterpret_cast<VS::Battle::Ai::CandidateMovementView*>(
          &fixture.states[0]),
      Tile(8, 8), 64);
  CHECK(fixture.states[0].current_movement_mode == 2);
  CHECK(fixture.states[0].destination.word == Tile(8, 8));
  CHECK(fixture.actors[0].command_opcode == 2);
}

TEST_CASE("Fleeing remembers a hostile position without changing enemy health",
          "[ai][behavior-continuation]") {
  GroundFixture fixture;
  fixture.states[0].relations[1].visible = 1;
  fixture.states[0].relations[1].classification = 3;
  CHECK(VS::Battle::Ai::FleeLiveVisibleEnemies(
            fixture.frame,
            reinterpret_cast<VS::Battle::Ai::CandidateMovementView*>(
                &fixture.states[0]),
            1) == -1);
  CHECK(fixture.states[0].flee_timer == 90);
  CHECK(fixture.states[0].flee_tile.word == Tile(23, 23));
  CHECK(fixture.states[0].current_movement_mode == 4);
  CHECK(fixture.states[0].requested_movement_mode == 4);
}

TEST_CASE("Flee memory expires without issuing a new movement packet",
          "[ai][behavior-continuation]") {
  GroundFixture fixture;
  fixture.states[0].flee_timer = 1;
  fixture.states[0].current_movement_mode = 4;
  CHECK(VS::Battle::Ai::FleeLiveVisibleEnemies(
            fixture.frame,
            reinterpret_cast<VS::Battle::Ai::CandidateMovementView*>(
                &fixture.states[0]),
            1) == 0);
  CHECK(fixture.states[0].flee_timer == 0);
  CHECK(fixture.actors[0].command_opcode == 0);
}

TEST_CASE("Relationship queries retain list order and optional native tiles",
          "[ai][behavior-continuation]") {
  GroundFixture fixture;
  fixture.states[0].relations[1].classification = 2;
  fixture.models[1].instance.current_tile_x = 9;
  fixture.models[1].instance.current_tile_z = 10;
  fixture.CaptureActors();
  unsigned tile = 0;
  CHECK(VS::Battle::Ai::FindLiveActorByRelationship(
            fixture.frame, &fixture.states[0], &tile, 2) == 1);
  CHECK(tile == Tile(9, 10));
  CHECK(VS::Battle::Ai::FindLiveActorByRelationship(
            fixture.frame, &fixture.states[0], nullptr, 3) == -1);
}

TEST_CASE(
    "Facing cosine uses native Q12 normalization and cardinal orientation",
    "[ai][behavior-continuation]") {
  SVECTOR from{};
  SVECTOR north{0, 0, -64, 0};
  SVECTOR south{0, 0, 64, 0};
  SVECTOR east{64, 0, 0, 0};
  CHECK(VS::Battle::Ai::LiveTargetFacingCosine(&from, &north, 0, 4096) == 4096);
  CHECK(VS::Battle::Ai::LiveTargetFacingCosine(&from, &south, 0, 4096) ==
        -4096);
  CHECK(VS::Battle::Ai::LiveTargetFacingCosine(&from, &east, 0, 4096) == 0);
  CHECK(VS::Battle::Ai::LiveTargetFacingCosine(&from, &east, 3072, 4096) ==
        4096);
  CHECK(VS::Battle::Ai::LiveTargetFacingCosine(&from, &from, 0, 0) == 4096);
}

TEST_CASE("Creation-time null action contexts still propagate relationships",
          "[ai][behavior-continuation]") {
  GroundFixture fixture;
  fixture.states[1].temporary_ashley_alliance = 1;
  VS::Battle::Ai::ApplyLiveActionRelationshipChanges(fixture.frame, nullptr);
  CHECK(fixture.states[1].relations[0].classification == 2);
  CHECK(fixture.states[1].relations[1].classification == 2);
}

TEST_CASE(
    "Approach engagement gates retain discarded cooldown and room ordering",
    "[ai][behavior-continuation]") {
  const int branch = GENERATE(0, 1, 2, 3, 4, 5, 6);
  GroundFixture fixture;
  VS::Battle::Ai::ActionCandidateRecord candidate{};
  candidate.target_id = 1;
  fixture.states[0].action_delay = 1;
  fixture.states[0].relations[1].active = branch == 2 ? 0 : 1;
  fixture.states[0].engagement_frames = branch == 0 ? 1 : 0;
  fixture.states[0].engagement_cooldown_frames = branch == 1 ? 1 : 0;
  fixture.room.engagement_limit = 1;
  fixture.room.approach_moves = branch == 3 ? 2 : 0;
  fixture.room.engaged_count = branch == 6 ? 1 : 2;
  fixture.room.engaged_mask_bytes[0] = branch == 4 ? 1 : 0;
  CHECK(VS::Battle::Ai::CanApproachLiveEngagedTarget(&fixture.states[0],
                                                     &candidate) ==
        (branch == 0 || branch == 4 || branch == 6));
}

TEST_CASE("Near target gating preserves the actual strict hundred cutoff",
          "[ai][behavior-continuation]") {
  const unsigned distance = GENERATE(0u, 99u, 100u, 101u, 0xFFFFFFFFu);
  const int range = GENERATE(-1000, 0, 2048);
  GroundFixture fixture;
  fixture.states[0].distances_squared[1] = distance;
  CHECK(VS::Battle::Ai::IsLiveAiTargetBeyondNearRadius(
            &fixture.states[0], 1, range) == (distance > 100));
}

TEST_CASE("Actor contact release clears the reserved moving-platform bit",
          "[ai][contact-release][occupancy-red]") {
  GroundFixture fixture;
  fixture.BindAiState(1);
  fixture.actors[1].command_opcode = 11;
  fixture.states[1].next_tile.word = 2u << 8;
  fixture.models[1].instance.support_layer = 0;
  fixture.room.reserved_e_prefix[0] = 0xFF;
  VS::Battle::Ai::ReleaseLiveActorAiContactOccupancy(1);
  CHECK(fixture.room.reserved_e_prefix[0] == 0xFB);
}

namespace {
std::uint8_t ExpectedContactRelease(unsigned command, unsigned layer,
                                    unsigned bit) {
  constexpr unsigned kInitial = 0xA5;
  if (((1u << (command & 31)) & 0x4800) == 0 || bit == 0 || layer != 0) {
    return kInitial;
  }
  const auto mask = ~(1u << (bit & 31));
  return static_cast<std::uint8_t>((mask & 0x80000000u) ? kInitial & mask
                                                        : kInitial | mask);
}

void CheckActorContactBits(GroundFixture& fixture, unsigned command,
                           unsigned layer) {
  for (unsigned bit = 0; bit < 256; ++bit) {
    fixture.states[1].next_tile.word = 0xA500005Au | (bit << 8);
    fixture.room.reserved_e_prefix[0] = 0xA5;
    VS::Battle::Ai::ReleaseLiveActorAiContactOccupancy(1);
    CHECK(fixture.room.reserved_e_prefix[0] ==
          ExpectedContactRelease(command, layer, bit));
  }
}
}  // namespace

TEST_CASE(
    "Actor contact release retains every command contact and support gate",
    "[ai][contact-release]") {
  GroundFixture fixture;
  fixture.BindAiState(1);
  for (unsigned command = 0; command < 256; ++command) {
    fixture.actors[1].command_opcode = static_cast<std::uint8_t>(command);
    for (unsigned layer = 0; layer < 16; ++layer) {
      fixture.models[1].instance.support_layer =
          static_cast<std::uint8_t>(layer);
      fixture.models[1].instance.placement_layer = 15;
      CheckActorContactBits(fixture, command, layer);
    }
  }
}

TEST_CASE("Actor contact release preserves source no-state and no-room gates",
          "[ai][contact-release]") {
  GroundFixture fixture;
  fixture.BindAiState(1);
  const auto identity = VS::Actors::LiveActorIdentity(&fixture.actors[1]);
  REQUIRE(VS::Actors::UnbindLiveActorAiState(identity, &fixture.states[1]));
  VS::Battle::actors[1] = nullptr;
  VS::Battle::Ai::actorAiStates[1] = nullptr;
  fixture.room.reserved_e_prefix[0] = 0xA5;
  VS::Battle::Ai::ReleaseLiveActorAiContactOccupancy(1);
  CHECK(fixture.room.reserved_e_prefix[0] == 0xA5);
  VS::Battle::actors[1] = &fixture.actors[1];
  VS::Battle::Ai::actorAiStates[1] = &fixture.states[1];
  REQUIRE(VS::Actors::BindLiveActorAiState(identity, &fixture.states[1]));
  fixture.actors[1].command_opcode = 11;
  fixture.states[1].next_tile.word = 0x200;
  const auto saved_room = fixture.room;
  auto& runtime = VS::Battle::Ai::BattleRoomAiRuntime();
  runtime.ReleaseRoomAiMap();
  VS::Battle::Ai::ReleaseLiveActorAiContactOccupancy(1);
  CHECK(runtime.PublishedState() == nullptr);
  runtime.PublishRoomAiMap({});
  auto* restored = runtime.PublishedState();
  REQUIRE(restored != nullptr);
  *restored = saved_room;
  VS::Battle::Ai::ReleaseLiveActorAiContactOccupancy(1);
  CHECK(restored->reserved_e_prefix[0] == 0xA1);
}

TEST_CASE("Live patrols store the cursor and walk to the next waypoint",
          "[ai][waypoints][waypoints-live][ground-motion]") {
  GroundFixture fixture;
  auto& routes = fixture.frame.patrol_routes.emplace();
  routes[8] = 0x8000 | (8 << 5) | 8;
  routes[9] = 0x8000 | (8 << 5) | 10;
  auto& state = fixture.states[0];
  state.patrol_row = 1;
  state.patrol_rate = 3;
  state.patrol_direction = 1;
  {
    // The frame's capture drives the patrol without live room tables.
    const VS::test_support::ScopedRoomAiTables no_tables(std::nullopt);
    VS::Battle::Ai::UpdateLiveWaypointPatrol(
        fixture.frame, reinterpret_cast<VS::Battle::Ai::PatrolView*>(&state));
  }
  CHECK(state.patrol_index == 1);
  CHECK(state.patrol_row == 1);
  CHECK(state.patrol_rate == 3);
  CHECK(state.patrol_direction == 1);
  CHECK(state.patrol_cooldown == 10);
  CHECK(state.destination.word == Tile(10, 8));
  CHECK(fixture.actors[0].command_opcode == 9);
}

TEST_CASE("Live area movement clears one cache byte when the actor is stuck",
          "[ai][area-movement][area-route-live][ground-motion]") {
  const bool stuck = GENERATE(false, true);
  GroundFixture fixture;
  auto& state = fixture.states[0];
  fixture.flags[8][8] = 1;
  fixture.flags[8][10] = stuck ? 2 : 1;
  state.destination.word = Tile(10, 8);
  state.allows_detours = 5;
  state.move_x = 1344;
  state.move_z = 1088;
  auto& frame = fixture.frame;
  frame.walk_valid = 0xFF;
  frame.walk_passable = 0xFF;
  frame.blocker_valid = 0xFF;
  frame.reserved_cache = 0x5A;
  VS::Battle::Ai::UpdateLiveNavigationAreaMovement(
      fixture.frame,
      reinterpret_cast<VS::Battle::Ai::TerrainMoveView*>(&state));
  CHECK(state.allows_detours == 0);
  CHECK(state.approach_only_edges == 1);
  CHECK(frame.blocker_valid == 0xFF);
  CHECK(frame.reserved_cache == 0x5A);
  CHECK((frame.walk_valid == 0xFF) == !stuck);
  if (stuck) CHECK(state.is_stuck == 1);
  CHECK(fixture.actors[0].command_opcode == 9);
}
