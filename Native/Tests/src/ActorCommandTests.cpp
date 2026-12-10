#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorRecord.hpp"
#include "Actors/Movement.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActorCleanupLive.hpp"
#include "Battle/Ai/ActorCommandsLive.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/ActorStateStore.hpp"
#include "Battle/Ai/AiState.hpp"
#include "Battle/Ai/AiViews.hpp"
#include "Battle/Ai/AreaRouteLive.hpp"
#include "Battle/Ai/CurrentTerrain.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/GroundNavigationLive.hpp"
#include "Battle/Ai/Movement.hpp"
#include "Battle/Ai/Navigation.hpp"
#include "Battle/Ai/RoomAiMap.hpp"
#include "Battle/Ai/RoomAiMapLive.hpp"
#include "Battle/Ai/WaypointsLive.hpp"
#include "Battle/Damage.hpp"
#include "Content/RoomNavigation.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/PlatformPlacementLive.hpp"
#include "Field/RoomLoadingLiveState.hpp"
#include "Legacy/Psx.hpp"
#include "TestSupport/RoomInstances.hpp"

namespace {
// Catch2's REQUIRE throws, but clang-tidy cannot see that; the explicit throw
// lets bugprone-unchecked-optional-access prove the access below.
template <typename T>
auto& Required(T& value) {
  REQUIRE(value);
  if (!value) {
    throw std::logic_error("REQUIRE did not stop the test");
  }
  return *value;
}

struct CommandFixture {
  VS::Battle::Ai::FrameContext frame{};
  VS::test_support::ScopedRoomAiState room_owner;
  VS::Battle::Actor* saved_actor = VS::Battle::actors[2];
  VS::Actors::ActorRecord* saved_target = VS::Actors::actorRecords[3];
  VS::Battle::Actor actor{};
  VS::Actors::ModelInstance model{};
  VS::Actors::ActorRecord target{};
  VS::Battle::Ai::ActorAiState state{};
  VS::Battle::Ai::ActionCandidateRecord candidate{};
  VS::Field::TerrainCells& heights = frame.heightMap.emplace();
  VS::Field::TerrainCells& flags = room_owner.Flags();

  CommandFixture() {
    VS::Battle::actors[2] = &actor;
    VS::Actors::actorRecords[3] = &target;
    actor.id = state.actor_id = 2;
    actor.model = &model;
    actor.command_arg0 = 0x13572468;
    actor.command_arg1.word = 0x22334455;
    actor.command_arg2 = 0x66778899;
    state.actor = reinterpret_cast<VS::Battle::Ai::EngagementData*>(&actor);
    state.movement_target = 3;
    state.position.vx = state.position.vz = 320;
    state.tile.word = 0x00020002;
    state.next_tile.word = state.destination.word = 0x00030003;
    state.radius = 16;
    state.locomotion_flags = 0x42;
    state.walk_step = 8;
    state.run_step = 12;
    state.turn_step = 32;
    state.facing_turn_step = 7;
    state.flight_height = 16;
    state.move_x = 1234;
    state.move_z = 2345;
    state.move_y = 3456;
    state.next_position.pad = 0x5555;
    const uint16_t threshold = 64;
    std::memcpy(state.step_height_bytes.data(), &threshold, sizeof(threshold));
    state.current_candidate = &candidate;
    candidate.row = 2;
    candidate.column = 1;
    candidate.target_id = 3;
    candidate.target_limb = 4;
    candidate.height_offset = 13;
    state.action_slots[2][1].kind = 1;
    target.instance.position = {100, 200, 300, 0};
    const std::array<std::uint8_t, 8> directions{0x30, 0x33, 0x03, 0x13,
                                                 0x10, 0x11, 0x01, 0x31};
    std::copy(directions.begin(), directions.end(), frame.directions);
    VS::Battle::Ai::CaptureFrameRoomBinding(
        frame, VS::Battle::Ai::BattleRoomAiRuntime());
    VS::Battle::Ai::RefreshFrameTileFlags(
        frame, VS::Battle::Ai::BattleRoomAiRuntime());
    frame.models = VS::Battle::Ai::CaptureLiveFrameModelInputs();
  }

  ~CommandFixture() {
    VS::Battle::actors[2] = saved_actor;
    VS::Actors::actorRecords[3] = saved_target;
  }
};
}  // namespace

TEST_CASE("AI dispatch covers all eighteen actor command intents",
          "[ai][actor-commands]") {
  const auto intent =
      GENERATE(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17);
  const std::array<int, 18> opcodes{2,  1,  20, 3,  4,  9,  9,  9, 19,
                                    16, 17, 21, 22, 23, 11, 24, 6, 8};
  CommandFixture fixture;
  VS::Battle::Ai::IssueLiveActorCommand(fixture.frame, &fixture.state, intent);
  CHECK(fixture.actor.command_state == 0x80);
  CHECK(fixture.actor.command_opcode == opcodes[intent]);
  CHECK(fixture.actor.command_target == 3);
  CHECK(fixture.frame.movementResult == intent);
}

TEST_CASE(
    "AI direct commands preserve the required payload and untouched halves",
    "[ai][actor-commands]") {
  const auto intent = GENERATE(3, 8, 9, 10, 16);
  CommandFixture fixture;
  fixture.state.heading = 0x2345;
  VS::Battle::Ai::IssueLiveActorCommand(fixture.frame, &fixture.state, intent);
  if (intent == 3) {
    CHECK(fixture.actor.command_arg0 == 0x00070345);
  } else if (intent == 8) {
    CHECK(fixture.actor.command_arg0 == 1234);
    CHECK(fixture.actor.command_arg1.word == 2345);
    CHECK(fixture.actor.command_arg2 == 3456);
  } else if (intent == 16) {
    CHECK(fixture.actor.command_arg0 == 0x00202345);
  } else {
    CHECK(fixture.actor.command_arg0 == (3456 << 16 | 1234));
    CHECK(fixture.actor.command_arg1.word == (0x22330000 | 2345));
    CHECK(fixture.actor.command_arg2 == 0x66778899);
  }
}

TEST_CASE("AI turning keeps strict rate boundaries and upper-body selection",
          "[ai][actor-commands]") {
  const auto target = GENERATE(0, 31, 32, 64, 4095);
  const auto upper_body = GENERATE(0, 1);
  CommandFixture fixture;
  fixture.state.angle = static_cast<int16_t>(target);
  fixture.state.has_tagged_bone3 = static_cast<char>(upper_body);
  VS::Battle::Ai::IssueLiveActorCommand(fixture.frame, &fixture.state, 4);
  const bool reached = target == 0 || target == 31 || target == 4095;
  CHECK(fixture.actor.command_opcode == (reached ? 4 : (upper_body ? 7 : 3)));
  CHECK((static_cast<uint32_t>(fixture.actor.command_arg0) >> 16) == 32);
  CHECK((fixture.actor.command_arg0 & 0xFFFF) == (reached ? target : 32));
}

TEST_CASE(
    "AI tile commands stage native positions and reserve only their target",
    "[ai][actor-commands]") {
  CommandFixture fixture;
  VS::Battle::Ai::IssueLiveActorCommand(fixture.frame, &fixture.state, 13);
  CHECK(fixture.state.next_position.vx == 448);
  CHECK(fixture.state.next_position.vy == 0);
  CHECK(fixture.state.next_position.vz == 448);
  CHECK(fixture.state.next_position.pad == 0x5555);
  CHECK(fixture.actor.command_arg0 == 0x00030003);
  CHECK(fixture.flags[3][3] == 0x80);
  VS::Battle::Ai::IssueLiveActorCommand(fixture.frame, &fixture.state, 12);
  CHECK(fixture.actor.command_arg0 == 0x001001C0);
  CHECK((fixture.actor.command_arg1.word & 0xFFFF) == 448);
}

TEST_CASE(
    "AI step commands choose walking, jumping and dropping from height flags",
    "[ai][actor-commands]") {
  const auto flags = GENERATE(0, 8, 0x30, 0xC0);
  CommandFixture fixture;
  fixture.heights[3][3] = 1;
  const uint16_t threshold = 10;
  std::memcpy(fixture.state.step_height_bytes.data(), &threshold,
              sizeof(threshold));
  fixture.state.movement_flags = static_cast<std::uint16_t>(flags);
  VS::Battle::Ai::IssueLiveActorCommand(fixture.frame, &fixture.state, 14);
  const auto expected =
      flags == 8 ? 23 : (flags == 0x30 ? 18 : (flags == 0xC0 ? 14 : 11));
  CHECK(fixture.actor.command_opcode == expected);
  CHECK(fixture.state.next_position.vy == 64);
  CHECK(fixture.flags[3][3] == 0x80);
}

TEST_CASE(
    "AI attacks encode limb targets or positional targets without guest "
    "pointers",
    "[ai][actor-commands]") {
  const auto kind = GENERATE(0, 1, 2, 3);
  CommandFixture fixture;
  fixture.state.action_slots[2][1].kind = kind;
  VS::Battle::Ai::IssueLiveActorCommand(fixture.frame, &fixture.state, 15);
  CHECK(fixture.actor.command_opcode == 24);
  CHECK(fixture.actor.command_arg0 == 0x00010002);
  if (kind == 1 || kind == 2) {
    CHECK(fixture.actor.command_arg1.word == 0x00040003);
    CHECK(fixture.actor.command_arg2 == 0x66778899);
  } else {
    CHECK(fixture.actor.command_arg1.word == (187 << 16 | 100));
    CHECK(fixture.actor.command_arg2 == 0x6677012C);
  }
}

TEST_CASE(
    "AI blocked movement slides once per tile using fixed-point command "
    "payloads",
    "[ai][actor-commands]") {
  CommandFixture fixture;
  fixture.state.position.vx = 264;
  fixture.state.heading = 1024;
  fixture.heights[2][1] = 1;
  VS::Battle::Ai::IssueLiveActorCommand(fixture.frame, &fixture.state, 7);
  CHECK(fixture.actor.command_opcode == 13);
  CHECK(fixture.actor.command_arg0 == 32768);
  CHECK(fixture.actor.command_arg1.word == 192512);
  VS::Battle::Ai::IssueLiveActorCommand(fixture.frame, &fixture.state, 7);
  CHECK(fixture.actor.command_opcode == 9);
}

TEST_CASE("AI positional attacks retain signed model values after teardown",
          "[ai][actor-commands][frame-model][issue-57]") {
  CommandFixture fixture;
  {
    VS::Actors::ActorRecord last{};
    last.instance.position = {-1, -64, 256, 0};
    VS::Actors::actorRecords[3] = &last;
    fixture.frame.models = VS::Battle::Ai::CaptureLiveFrameModelInputs();
    VS::Actors::actorRecords[3] = nullptr;
  }
  fixture.state.action_slots[2][1].kind = 0;
  VS::Battle::Ai::IssueLiveActorCommand(fixture.frame, &fixture.state, 15);
  CHECK(fixture.actor.command_opcode == 24);
  CHECK(std::bit_cast<std::uint32_t>(fixture.actor.command_arg1.word) ==
        0xFFB3FFFFu);
  CHECK(fixture.actor.command_arg2 == 0x66770100);
}

namespace {
struct RoomCommandFixture : CommandFixture {
  decltype(VS::Battle::actors) saved_actors = VS::Battle::actors;
  decltype(VS::Battle::Ai::actorAiStates) saved_states =
      VS::Battle::Ai::actorAiStates;
  decltype(VS::Battle::Ai::specialTerrainHeights) saved_heights =
      VS::Battle::Ai::specialTerrainHeights;
  VS::test_support::ScopedRoomAiTables saved_tables{std::nullopt};
  int saved_random = VS::Battle::Ai::savedMovementRandomState;
  decltype(VS::Battle::Ai::directionDeltas) saved_directions =
      VS::Battle::Ai::directionDeltas;
  decltype(VS::Battle::Ai::routeStepDirections) saved_route_steps =
      VS::Battle::Ai::routeStepDirections;
  decltype(VS::Field::platformBounceFrames) saved_platform_bounce =
      VS::Field::platformBounceFrames;
  decltype(VS::Field::platformFreezeFrames) saved_platform_freeze =
      VS::Field::platformFreezeFrames;
  // A 2x2 room of open cells, every sample code 0.
  VS::test_support::ScopedRoomInstance room{VS::test_support::CollisionRoom(
      VS::test_support::FlatCollision(2, 2, 0, 0, 0))};
  alignas(VS::Core::Memory::kHeapUnitBytes)
      std::array<std::byte, VS::Core::Memory::kHeapUnitBytes * 3072> arena{};
  VS::Core::Memory::ScopedLiveGameHeap heap{arena};

  RoomCommandFixture() {
    std::fill_n(VS::Battle::actors.begin(), saved_actors.size(), nullptr);
    std::fill_n(VS::Battle::Ai::actorAiStates.begin(), saved_states.size(),
                nullptr);
    VS::Battle::actors[2] = &actor;
    VS::Battle::Ai::BattleRoomAiRuntime().ReleaseRoomAiMap();
    VS::Battle::Ai::tileFlagMap = nullptr;
    VS::Battle::Ai::specialTerrainHeights = nullptr;
    state.next_tile.word = 0x00010001;
    VS::Battle::Ai::savedMovementRandomState = 0x12345678;
  }

  // Replaces the room's collision with a columns x rows grid of open cells,
  // every sample code 0.
  void SetGrid(std::uint32_t columns, std::uint32_t rows,
               std::int32_t height_origin = 0) const {
    room.Room().navigation.collision =
        VS::test_support::FlatCollision(columns, rows, height_origin, 0, 0);
    room.Cells().assign(std::size_t{columns} * rows,
                        VS::Content::RoomTileCell{});
    room.RebuildHeights();
  }

  // Gives the room the AI navigation record, or none, and builds its AI map.
  void InitializeRoom(std::optional<VS::Content::RoomAiNavigation> ai) const {
    room.Room().navigation.ai = std::move(ai);
    VS::Battle::Ai::InitializeRoomAiMap(VS::Battle::Ai::BattleRoomAiRuntime());
  }

  // An AI navigation record whose blocked directions are `cells` bytes of
  // `value`.
  static VS::Content::RoomAiNavigation DirectionsRecord(
      std::size_t cells, std::uint8_t value = 0) {
    VS::Content::RoomAiNavigation ai;
    ai.blocked_directions.assign(cells, value);
    return ai;
  }

  // The tables the room published.
  static VS::Battle::Ai::RoomAiTables& Tables() {
    return Required(VS::Battle::Ai::LiveRoomAiTables());
  }

  ~RoomCommandFixture() {
    VS::Battle::Ai::FreeRoomAiState(VS::Battle::Ai::BattleRoomAiRuntime());
    std::copy(saved_actors.begin(), saved_actors.end(),
              VS::Battle::actors.begin());
    std::copy(saved_states.begin(), saved_states.end(),
              VS::Battle::Ai::actorAiStates.begin());
    VS::Battle::Ai::specialTerrainHeights = saved_heights;
    VS::Battle::Ai::savedMovementRandomState = saved_random;
    std::copy(saved_directions.begin(), saved_directions.end(),
              VS::Battle::Ai::directionDeltas.begin());
    VS::Battle::Ai::routeStepDirections = saved_route_steps;
    VS::Field::platformBounceFrames = saved_platform_bounce;
    VS::Field::platformFreezeFrames = saved_platform_freeze;
  }
};
}  // namespace

TEST_CASE(
    "Room entry prepares special heights before actor commands and reentry",
    "[ai][special-terrain][room-context][room-navigation]") {
  RoomCommandFixture fixture;
  constexpr std::int32_t kHeightOrigin = 16;
  fixture.SetGrid(2, 2, kHeightOrigin);
  constexpr std::size_t kPitTile = 3;
  fixture.room.Cells()[kPitTile].pit = true;
  constexpr std::array<int, 4> kX{0, 1, 0, -1};
  constexpr std::array<int, 4> kZ{-1, 0, 1, 0};
  for (std::size_t index = 0; index < kX.size(); ++index) {
    VS::Battle::Ai::directionDeltas[index * 2].dx =
        static_cast<signed char>(kX[index]);
    VS::Battle::Ai::directionDeltas[index * 2].dz =
        static_cast<signed char>(kZ[index]);
  }
  for (int entry = 0; entry < 2; ++entry) {
    VS::Battle::Ai::InitializeLiveRoomNavigation();
    VS::Battle::Ai::LiveFrameOperation frame;
    VS::Battle::Ai::CaptureLiveActorAiQueryInputs(
        frame, VS::Battle::Ai::LiveActorStateStore());
    REQUIRE(VS::Battle::Ai::specialTerrainHeights != nullptr);
    const std::array captured{VS::Battle::Ai::tileFlagMap[1][1],
                              VS::Battle::Ai::specialTerrainHeights[1][1],
                              VS::Battle::Ai::specialTerrainHeights[0][0],
                              Required(frame.heightMap)[1][1]};
    const std::array<std::uint16_t, 4> expected{0x20, 0x2002, 2, 0x2002};
    CHECK(captured == expected);
    VS::Battle::Ai::FreeRoomAiState(VS::Battle::Ai::BattleRoomAiRuntime());
    CHECK_FALSE(frame.RoomBindingIsCurrent());
    CHECK(VS::Battle::Ai::specialTerrainHeights == nullptr);
  }
}

TEST_CASE("Room terrain supports hover before the first AI update",
          "[ai][actor-commands][room-context]") {
  RoomCommandFixture fixture;
  VS::Battle::Ai::InitializeRoomAiMap(VS::Battle::Ai::BattleRoomAiRuntime());
  VS::Battle::Ai::LiveFrameOperation frame;
  VS::Battle::Ai::CaptureLiveActorAiQueryInputs(
      frame, VS::Battle::Ai::LiveActorStateStore());
  auto& heights = Required(frame.heightMap);
  CHECK(heights[1][1] == VS::Battle::Ai::specialTerrainHeights[1][1]);
  CHECK(frame.TileFlagsAt(1, 1) == VS::Battle::Ai::tileFlagMap[1][1]);
  CHECK(frame.RoomForMutation() ==
        VS::Battle::Ai::BattleRoomAiRuntime().PublishedState());
  CHECK_FALSE((frame.area_routes || frame.patrol_routes || frame.waypoints));
  heights[1][1] = 2;
  frame.randomState = 0x87654321;
  VS::Battle::Ai::IssueLiveActorCommand(frame, &fixture.state, 12);
  CHECK(fixture.actor.command_arg0 == (144 << 16 | 192));
  CHECK((fixture.actor.command_arg1.word & 0xFFFF) == 192);
  CHECK(frame.randomState == 0x87654321);
  CHECK(VS::Battle::Ai::savedMovementRandomState == 0x12345678);
}

TEST_CASE("Room teardown retires frame pointers before another room",
          "[ai][actor-commands][room-context]") {
  RoomCommandFixture fixture;
  for (int world = 1; world <= 2; ++world) {
    VS::Battle::Ai::InitializeRoomAiMap(VS::Battle::Ai::BattleRoomAiRuntime());
    VS::Battle::Ai::LiveFrameOperation frame;
    VS::Battle::Ai::CaptureLiveActorAiQueryInputs(
        frame, VS::Battle::Ai::LiveActorStateStore());
    auto& heights = Required(frame.heightMap);
    CHECK(heights[1][1] == VS::Battle::Ai::specialTerrainHeights[1][1]);
    CHECK(frame.randomState == 0x12345678);
    heights[1][1] = static_cast<std::uint16_t>(world);
    VS::Battle::Ai::IssueLiveActorCommand(frame, &fixture.state, 12);
    CHECK((fixture.actor.command_arg0 >> 16) == world * 64 + 16);
    frame.actors[0] = &fixture.state;
    frame.walk_valid = 1;
    VS::Battle::Ai::FreeRoomAiState(VS::Battle::Ai::BattleRoomAiRuntime());
    const auto continuation = VS::Battle::Ai::CaptureLiveFrameContinuation();
    const std::array retired{
        !frame.RoomBindingIsCurrent(), frame.Actor(0) == nullptr,
        continuation.room_generation != frame.room_generation,
        continuation.work.walk_valid == 0, frame.walk_valid == 1};
    const std::array expected_retired{true, true, true, true, true};
    CHECK(retired == expected_retired);
    CHECK(VS::Battle::Ai::savedMovementRandomState == 0x12345678);
  }
}

TEST_CASE("Original cutscene rooms allow shorter AI direction payloads",
          "[ai][room-map169]") {
  RoomCommandFixture fixture;
  const int shape = GENERATE(0, 1);
  fixture.SetGrid(shape == 0 ? 32 : 13, shape == 0 ? 32 : 25);
  auto ai = RoomCommandFixture::DirectionsRecord(308);
  ai.bounds.max = {.x = 17, .z = 16};
  fixture.room.Room().navigation.ai = ai;
  const auto grid = VS::Battle::Ai::BuildRoomAiMap(
      VS::Battle::Ai::BattleRoomAiRuntime().CurrentRoom());
  const VS::Battle::Ai::RoomAiGrid& map = Required(grid);
  CHECK(map.settings.max_tile_x == 17);
  CHECK(map.settings.max_tile_z == 16);
  // The last tile is an open cell of the 32x32 grid and lies past the 13x25
  // one, which blocks it.
  CHECK(map.flags[31][31] == (shape == 0 ? 0 : 0x8000));
  CHECK(Required(map.navigation).blocked_directions == ai.blocked_directions);
  CHECK(fixture.room.Room().navigation.ai == ai);
}

TEST_CASE("AI terrain captures survive their room and remain independent",
          "[ai][frame-terrain][room-context][issue-57]") {
  VS::Battle::Ai::FrameContext first;
  VS::Battle::Ai::FrameContext second;
  {
    RoomCommandFixture fixture;
    fixture.InitializeRoom(RoomCommandFixture::DirectionsRecord(4));
    VS::Battle::Ai::specialTerrainHeights[1][1] = 3;
    VS::Battle::Ai::tileFlagMap[1][1] = 0x24;
    RoomCommandFixture::Tables().blocked_directions.back() = 0x20;
    VS::Battle::Ai::CaptureLiveActorAiQueryInputs(
        first, VS::Battle::Ai::LiveActorStateStore());
    VS::Battle::Ai::specialTerrainHeights[1][1] = 7;
    VS::Battle::Ai::tileFlagMap[1][1] = 0x81;
    RoomCommandFixture::Tables().blocked_directions.back() = 0x08;
    VS::Battle::Ai::CaptureLiveActorAiQueryInputs(
        second, VS::Battle::Ai::LiveActorStateStore());
  }
  CHECK(VS::Field::GroundHeightFlagsAtTile(
            VS::Battle::Ai::CurrentTerrain(first), 1, 1) == 192);
  CHECK(VS::Field::GroundHeightFlagsAtTile(
            VS::Battle::Ai::CurrentTerrain(second), 1, 1) == 448);
  CHECK(first.TileFlagsAt(1, 1) == 0x24);
  CHECK(second.TileFlagsAt(1, 1) == 0x81);
  CHECK(VS::Battle::Ai::LiveTerrainRegionCell(first, 1, 1) == 0x20);
  CHECK(VS::Battle::Ai::LiveTerrainRegionCell(second, 1, 1) == 0x08);
}

TEST_CASE("Live reservations refresh only their frame's tile flags",
          "[ai][frame-terrain][room-context][actor-commands][issue-57]") {
  RoomCommandFixture fixture;
  fixture.InitializeRoom(std::nullopt);
  VS::Battle::Ai::tileFlagMap[1][1] = 0;
  VS::Battle::Ai::FrameContext frame;
  VS::Battle::Ai::CaptureLiveActorAiQueryInputs(
      frame, VS::Battle::Ai::LiveActorStateStore());
  const auto independent = frame;
  Required(frame.heightMap)[1][1] = 6;
  frame.terrainRegions.emplace(4, 0x5A);
  frame.randomState = 0x1234;
  frame.walk_valid = 0x55;
  VS::Battle::Ai::IssueLiveActorCommand(frame, &fixture.state, 13);
  const std::array reserved{VS::Battle::Ai::tileFlagMap[1][1],
                            frame.TileFlagsAt(1, 1),
                            independent.TileFlagsAt(1, 1)};
  const std::array<std::uint16_t, 3> expected{0x80, 0x80, 0};
  CHECK(reserved == expected);
  VS::Battle::Ai::ReleaseLiveActorAiReservations(frame, &fixture.state);
  CHECK(VS::Battle::Ai::tileFlagMap[1][1] == 0);
  CHECK(frame.TileFlagsAt(1, 1) == 0);
  CHECK(VS::Field::GroundHeightFlagsAtTile(
            VS::Battle::Ai::CurrentTerrain(frame), 1, 1) == 384);
  CHECK(VS::Battle::Ai::LiveTerrainRegionCell(frame, 1, 1) == 0x5A);
  CHECK(frame.randomState == 0x1234);
  CHECK(frame.walk_valid == 0x55);
}

TEST_CASE("AI room captures retain query values after their binding retires",
          "[ai][frame-room][room-context][issue-57]") {
  VS::Battle::Ai::FrameContext first;
  VS::Battle::Ai::FrameContext second;
  {
    RoomCommandFixture fixture;
    fixture.InitializeRoom(std::nullopt);
    auto& room = *VS::Battle::Ai::BattleRoomAiRuntime().PublishedState();
    room.max_tile_x = 1;
    room.flight_ceiling = 128;
    room.reserved_e_prefix[0] = 0x11;
    room.readiness_level = 35;
    room.default_action_delay = 17;
    VS::Battle::Ai::CaptureLiveActorAiQueryInputs(
        first, VS::Battle::Ai::LiveActorStateStore());
    room.max_tile_x = 0;
    room.flight_ceiling = 896;
    room.reserved_e_prefix[0] = 0x44;
    room.readiness_level = 51;
    room.default_action_delay = 23;
    VS::Battle::Ai::CaptureLiveActorAiQueryInputs(
        second, VS::Battle::Ai::LiveActorStateStore());
    CHECK(first.RoomForMutation() == &room);
  }
  const auto& first_room = Required(first.room);
  const auto& second_room = Required(second.room);
  const std::array<int, 5> first_values{
      first_room.bounds.max_x, first_room.flight_ceiling,
      first_room.contact_mask, first_room.readiness_level,
      first_room.default_action_delay};
  const std::array<int, 5> second_values{
      second_room.bounds.max_x, second_room.flight_ceiling,
      second_room.contact_mask, second_room.readiness_level,
      second_room.default_action_delay};
  CHECK(first_values == std::array{1, 128, 0x11, 35, 17});
  CHECK(second_values == std::array{0, 896, 0x44, 51, 23});
  {
    RoomCommandFixture replacement;
    replacement.InitializeRoom(std::nullopt);
    CHECK(first.RoomForMutation() == nullptr);
  }
  CHECK(second.RoomForMutation() == nullptr);
}

TEST_CASE("AI navigation tables remain independent after source destruction",
          "[ai][frame-room][waypoints-live][room-context][issue-57]") {
  std::array<VS::Battle::Ai::FrameContext, 2> frames;
  constexpr std::array<std::uint32_t, 2> kRouteWords{0xFEDC1234, 0x56789ABC};
  constexpr std::array<std::uint16_t, 2> kWaypoints{0x8001, 0x8020};
  constexpr std::array<std::uint8_t, 2> kDirections{0x13, 0x31};
  {
    RoomCommandFixture fixture;
    fixture.InitializeRoom(RoomCommandFixture::DirectionsRecord(4));
    for (std::size_t index = 0; index < frames.size(); ++index) {
      VS::Battle::Ai::RoomAiTables& tables = RoomCommandFixture::Tables();
      tables.routes.back() = kRouteWords[index];
      tables.waypoints.back() = kWaypoints[index];
      tables.patrol_routes.back() = kWaypoints[index];
      VS::Battle::Ai::routeStepDirections[3] = kDirections[index];
      VS::Battle::Ai::CaptureLiveActorAiQueryInputs(
          frames[index], VS::Battle::Ai::LiveActorStateStore());
    }
  }
  for (std::size_t index = 0; index < frames.size(); ++index) {
    auto& frame = frames[index];
    const auto& routes = Required(frame.area_routes);
    const VS::Battle::Ai::AreaRouteEndpoints expected{
        static_cast<std::uint16_t>(kRouteWords[index]),
        static_cast<std::uint16_t>(kRouteWords[index] >> 16)};
    CHECK(routes.back() == expected);
    CHECK(VS::Battle::Ai::WaypointValue(VS::Battle::Ai::LivePatrolRoutes(frame),
                                        31) == kWaypoints[index]);
    CHECK(frame.route_step_directions[3] == kDirections[index]);
    VS::Battle::Ai::WaypointSearchView view{};
    VS::Battle::Ai::WaypointTileRecord destination{};
    VS::Battle::Ai::FindLiveNearestActiveWaypoint(frame, &view, &destination);
    const auto tile = VS::Battle::Ai::WaypointTileOf(kWaypoints[index]);
    CHECK(destination.x == tile.x);
    CHECK(destination.z == tile.z);
  }
}

TEST_CASE("Interleaved contact producers refresh only their own room inputs",
          "[ai][frame-room][room-context][issue-57]") {
  RoomCommandFixture fixture;
  fixture.InitializeRoom(std::nullopt);
  VS::Battle::Ai::BattleRoomAiRuntime().PublishedState()->reserved_e_prefix[0] =
      0;
  VS::Battle::Ai::FrameContext first;
  VS::Battle::Ai::CaptureLiveActorAiQueryInputs(
      first, VS::Battle::Ai::LiveActorStateStore());
  auto second = first;
  first.terrainRegions.emplace(4, 0x5A);
  first.randomState = 0x1234;
  first.walk_valid = 0x55;
  VS::Battle::Ai::SetLiveAiContactOccupancy(first, 1);
  CHECK(Required(second.room).contact_mask == 0);
  VS::Battle::Ai::SetLiveAiContactOccupancy(second, 2);
  CHECK(VS::Battle::Ai::BattleRoomAiRuntime()
            .PublishedState()
            ->reserved_e_prefix[0] == 6);
  CHECK(Required(first.room).contact_mask == 2);
  VS::Battle::Ai::ClearLiveAiContactOccupancy(first, 1);
  const std::array<std::uint8_t, 3> contacts{
      VS::Battle::Ai::BattleRoomAiRuntime()
          .PublishedState()
          ->reserved_e_prefix[0],
      Required(first.room).contact_mask, Required(second.room).contact_mask};
  CHECK(contacts == std::array<std::uint8_t, 3>{4, 4, 6});
  CHECK(VS::Battle::Ai::LiveTerrainRegionCell(first, 1, 1) == 0x5A);
  CHECK(first.randomState == 0x1234);
  CHECK(first.walk_valid == 0x55);
}

TEST_CASE("AI direction captures preserve short payloads and bound long ones",
          "[ai][frame-terrain][room-map169][issue-57]") {
  const std::size_t bytes = GENERATE(0U, 3U, 1025U);
  RoomCommandFixture fixture;
  fixture.InitializeRoom(RoomCommandFixture::DirectionsRecord(bytes, 0x40));
  VS::Battle::Ai::FrameContext frame;
  VS::Battle::Ai::CaptureLiveActorAiQueryInputs(
      frame, VS::Battle::Ai::LiveActorStateStore());
  CHECK(Required(frame.terrainRegions).size() ==
        std::min<std::size_t>(bytes, 1024));
  CHECK((frame.area_routes && frame.patrol_routes && frame.waypoints));
  const auto expected =
      bytes >= 4 ? std::optional<std::uint8_t>(0x40) : std::nullopt;
  CHECK(VS::Battle::Ai::LiveTerrainRegionCell(frame, 1, 1) == expected);
}

namespace {
void CaptureIndependentPlatformFrames(VS::Battle::Ai::FrameContext& first,
                                      VS::Battle::Ai::FrameContext& second) {
  // Platform 0's first link boards from tile (1, 1) onto deck tile (2, 1).
  auto ai = RoomCommandFixture::DirectionsRecord(4);
  ai.platform_links.push_back({.platform = 0,
                               .link = 0,
                               .ground = {.x = 1, .z = 1},
                               .deck = {.x = 2, .z = 1}});
  RoomCommandFixture fixture;
  fixture.InitializeRoom(std::move(ai));
  const VS::test_support::ScopedRoomInstance& room = fixture.room;
  VS::test_support::ZeroPlatforms(room.Platforms(), 1);
  VS::Field::platformBounceFrames[0] = 7;
  VS::Field::platformFreezeFrames = 0;
  auto& platform = room.Platforms()[0];
  platform.path.x = 2 << 19;
  platform.path.z = 1 << 19;
  platform.waypoints[0].x = 200;
  platform.waypoints[1].x = 500;
  platform.path.waiting = true;
  platform.path.motion_ticks = 41;
  VS::Battle::Ai::CaptureLiveActorAiQueryInputs(
      first, VS::Battle::Ai::LiveActorStateStore());
  REQUIRE(VS::Field::SetLiveMovingPlatformActor(0, 1));
  platform.path.x = 5 << 19;
  platform.path.current_waypoint = 1;
  platform.path.waiting = false;
  VS::Battle::Ai::CaptureLiveActorAiQueryInputs(
      second, VS::Battle::Ai::LiveActorStateStore());
}
}  // namespace

TEST_CASE("AI platform queries keep independent inputs after room teardown",
          "[ai][frame-platform][room-context][issue-57]") {
  VS::Battle::Ai::FrameContext first;
  VS::Battle::Ai::FrameContext second;
  CaptureIndependentPlatformFrames(first, second);
  const auto& first_inputs = first.PlatformInputs();
  const auto& second_inputs = second.PlatformInputs();
  CHECK(VS::Field::CollectMovingPlatformPositions(first_inputs.View()) ==
        std::vector<VS::Field::PlatformContact>{{256, 0, 128, 0}});
  CHECK(VS::Field::CollectMovingPlatformPositions(second_inputs.View()) ==
        std::vector<VS::Field::PlatformContact>{{640, 8, 128, 0}});
  CHECK(first_inputs.TargetWaypoint(0) ==
        VS::Field::MovingPlatformWaypoint{200, 0, 0, 0});
  CHECK(second_inputs.TargetWaypoint(0) ==
        VS::Field::MovingPlatformWaypoint{500, 0, 0, 0});
  CHECK(first_inputs.DwellTicks(0) == 41);
  CHECK_FALSE(second_inputs.DwellTicks(0));
  CHECK(VS::Battle::Ai::FindLiveRouteGateLink(first, 0x00010001, true) == 0);
  CHECK(VS::Battle::Ai::FindLiveRouteGateLink(second, 0x00010001, true) == -1);
}

TEST_CASE("AI platform captures preserve distinct consumer capacities",
          "[ai][frame-platform][room-context][issue-57]") {
  const std::size_t count =
      GENERATE(std::size_t{4}, std::size_t{13},
               std::size(VS::Field::platformBounceFrames));
  RoomCommandFixture fixture;
  fixture.InitializeRoom(std::nullopt);
  const VS::test_support::ScopedRoomInstance& room = fixture.room;
  VS::test_support::ZeroPlatforms(room.Platforms(), count);
  std::fill(VS::Field::platformBounceFrames.begin(),
            VS::Field::platformBounceFrames.end(), 7);
  for (auto& platform : room.Platforms()) {
    platform.path.waiting = true;
    platform.path.motion_ticks = 33;
    platform.waypoints[0].x = 123;
  }
  VS::Battle::Ai::FrameContext frame;
  VS::Battle::Ai::CaptureLiveActorAiQueryInputs(
      frame, VS::Battle::Ai::LiveActorStateStore());
  frame.route_gate_ends.emplace();
  const auto& inputs = frame.PlatformInputs();
  CHECK(VS::Field::CollectMovingPlatformPositions(inputs.View()).size() ==
        count);
  CHECK(inputs.TargetWaypoint(static_cast<int>(count - 1)) ==
        VS::Field::MovingPlatformWaypoint{123, 0, 0, 0});
  const auto dwell =
      count == 4 ? std::optional<std::uint16_t>(33) : std::nullopt;
  CHECK(inputs.DwellTicks(0) == dwell);
  const auto link = count == 4 ? std::optional<int>(0) : std::nullopt;
  CHECK(VS::Battle::Ai::FindLiveRouteGateLink(frame, 0, true) == link);
}

TEST_CASE("AI capture retains oversized platform errors without eager use",
          "[ai][frame-platform][room-context][issue-57]") {
  RoomCommandFixture fixture;
  fixture.InitializeRoom(std::nullopt);
  const VS::test_support::ScopedRoomInstance& room = fixture.room;
  VS::test_support::ZeroPlatforms(
      room.Platforms(), std::size(VS::Field::platformBounceFrames) + 1);
  VS::Battle::Ai::FrameContext frame;
  VS::Battle::Ai::CaptureLiveActorAiQueryInputs(
      frame, VS::Battle::Ai::LiveActorStateStore());
  CHECK_FALSE(frame.moving_platforms);
  CHECK(frame.TileFlagsAt(1, 1) == VS::Battle::Ai::tileFlagMap[1][1]);
  CHECK_FALSE(VS::Battle::Ai::FindLiveRouteGateLink(frame, 0, true));
}

namespace {
void CheckMissingDirectionCell(VS::Battle::Ai::FrameContext& frame, int x,
                               int z) {
  CHECK(VS::Battle::Ai::FindTerrainRegionCell(frame, x, z) == nullptr);
}
}  // namespace

TEST_CASE(
    "AI direction access preserves mutable cells and rejects missing bytes",
    "[ai][room-map169]") {
  RoomCommandFixture fixture;
  std::array<std::uint8_t, 310> guarded{};
  guarded.front() = 0xA5;
  guarded.back() = 0x5A;
  auto& frame = fixture.frame;
  auto& regions =
      frame.terrainRegions.emplace(guarded.begin() + 1, guarded.end() - 1);
  frame.roomBounds = GENERATE(0x2020u, 0x190Du);
  const int width = static_cast<int>(frame.roomBounds & 0xFFu);
  std::uint8_t* cell = VS::Battle::Ai::FindTerrainRegionCell(
      fixture.frame, 307 % width, 307 / width);
  CHECK(cell == regions.data() + 307);
  REQUIRE(cell != nullptr);
  *cell = 0xD2;
  CHECK(guarded[308] == 0);
  CHECK(*VS::Battle::Ai::FindTerrainRegionCell(fixture.frame, 307 % width,
                                               307 / width) == 0xD2);
  CheckMissingDirectionCell(frame, 308 % width, 308 / width);
  CheckMissingDirectionCell(frame, -1, 0);
  CheckMissingDirectionCell(frame, width, 0);
  CheckMissingDirectionCell(frame, 0, -1);
  CheckMissingDirectionCell(frame, 0, 32);
  frame.terrainRegions.reset();
  CheckMissingDirectionCell(frame, 0, 0);
  CHECK(guarded.front() == 0xA5);
  CHECK(guarded.back() == 0x5A);
}
