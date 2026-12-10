#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Actors/ActorSpawningLive.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActionPlanning.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/ActorStateStore.hpp"
#include "Battle/Ai/BlockedMovementLive.hpp"
#include "Battle/Ai/DecisionPrimitivesLive.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/Navigation.hpp"
#include "Battle/Ai/OrbitingBoss.hpp"
#include "Battle/Ai/Perception.hpp"
#include "Battle/Ai/PlanningPrimitivesLive.hpp"
#include "Battle/Ai/RoomAiMap.hpp"
#include "Battle/Ai/RoomAiMapLive.hpp"
#include "Battle/Ai/RoomState.hpp"
#include "Battle/Ai/SceneStateStore.hpp"
#include "Battle/Damage.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Legacy/Psx.hpp"

namespace {
template <typename Pointer>
Pointer InvalidatedBinding() {
  static_assert(std::is_pointer_v<Pointer>);
  return reinterpret_cast<Pointer>(std::uintptr_t{1});
}

struct SessionBindingSnapshot {
  decltype(VS::Battle::actors) battle_actors = VS::Battle::actors;
  decltype(VS::Battle::Ai::actorAiStates) actors =
      VS::Battle::Ai::actorAiStates;
  decltype(VS::Battle::Ai::decisionCallbacks) callbacks =
      VS::Battle::Ai::decisionCallbacks;
  VS::Battle::Ai::FrameContinuation continuation =
      VS::Battle::Ai::CaptureLiveFrameContinuation();
  decltype(VS::Battle::Ai::roomAiState) room = VS::Battle::Ai::roomAiState;
  decltype(VS::Battle::Ai::tileFlagMap) flags = VS::Battle::Ai::tileFlagMap;
  decltype(VS::Battle::Ai::specialTerrainHeights) heights =
      VS::Battle::Ai::specialTerrainHeights;
  std::optional<VS::Battle::Ai::RoomAiTables> tables =
      VS::Battle::Ai::LiveRoomAiTables();
  decltype(VS::Battle::Ai::arenaOrbit) orbit = VS::Battle::Ai::arenaOrbit;
  int mask = VS::Battle::Ai::attributeActorMask;
  int target = VS::Battle::Ai::secondPerceptionTarget;
  int engaged = VS::Battle::Ai::candidateEngagedThisUpdate;
  int movement_random = VS::Battle::Ai::savedMovementRandomState;

  ~SessionBindingSnapshot() {
    std::copy(battle_actors.begin(), battle_actors.end(),
              VS::Battle::actors.begin());
    std::copy(actors.begin(), actors.end(),
              VS::Battle::Ai::actorAiStates.begin());
    std::copy(callbacks.begin(), callbacks.end(),
              VS::Battle::Ai::decisionCallbacks.begin());
    continuation.room_generation =
        VS::Battle::Ai::CaptureLiveFrameContinuation().room_generation;
    CHECK(VS::Battle::Ai::CommitLiveFrameContinuation(continuation));
    VS::Battle::Ai::roomAiState = room;
    VS::Battle::Ai::tileFlagMap = flags;
    VS::Battle::Ai::specialTerrainHeights = heights;
    VS::Battle::Ai::LiveRoomAiTables() = std::move(tables);
    VS::Battle::Ai::arenaOrbit = orbit;
    VS::Battle::Ai::attributeActorMask = mask;
    VS::Battle::Ai::secondPerceptionTarget = target;
    VS::Battle::Ai::candidateEngagedThisUpdate = engaged;
    VS::Battle::Ai::savedMovementRandomState = movement_random;
  }
};

struct PublishedRoomScope {
  VS::Battle::Ai::RoomAiRuntime& runtime =
      VS::Battle::Ai::BattleRoomAiRuntime();
  ~PublishedRoomScope() { runtime.ReleaseRoomAiMap(); }
};

struct ActorHandleScope {
  ActorHandleScope() { VS::Actors::ResetLiveActorHandles(); }
  ~ActorHandleScope() { VS::Actors::ResetLiveActorHandles(); }
};

VS::Battle::Ai::FrameContext CaptureOwnedActor(VS::Battle::Actor& actor) {
  const auto owner = VS::Actors::InstallLiveActorInstance(
      0, &actor, VS::Actors::ActorShape::kEquipped);
  REQUIRE(owner != VS::Actors::SpawnedActor::kNone);
  const auto allocated = VS::Battle::Ai::LiveActorStateStore().Create(owner);
  REQUIRE(allocated.has_value());
  if (!allocated) return {};
  auto* state = *allocated;
  REQUIRE(VS::Actors::BindLiveActorAiState(owner, state));
  VS::Battle::Ai::actorAiStates[0] = state;
  VS::Battle::Ai::FrameContext frame;
  frame.actors[0] = state;
  frame.actor_bindings[0] = VS::Actors::CaptureLiveActorAiBinding(owner);
  return frame;
}

VS::Battle::Ai::NavigationOverrideBinding CreateOwnedRoute(
    VS::Battle::Ai::ActorAiState& parent) {
  auto& scene = VS::Battle::Ai::LiveSceneStateStore();
  const auto route = scene.CreateOverride(
      parent, VS::Actors::CaptureLiveActorAiBindingForState(&parent));
  REQUIRE(route.has_value());
  if (!route) return {};
  parent.native_pointer_18c = *route;
  const auto binding = scene.CaptureOverride(*route);
  REQUIRE(binding.has_value());
  if (!binding) return {};
  return *binding;
}

VS::Battle::Ai::FrameContext CapturePublishedRoom() {
  VS::Battle::Ai::FrameContext frame;
  frame.room =
      VS::Battle::Ai::CaptureFrameRoomInputs(VS::Battle::Ai::roomAiState);
  frame.room_generation =
      VS::Battle::Ai::CaptureLiveFrameContinuation().room_generation;
  return frame;
}

void SeedInvalidatedRoomBindings() {
  VS::Battle::Ai::roomAiState =
      InvalidatedBinding<decltype(VS::Battle::Ai::roomAiState)>();
  VS::Battle::Ai::tileFlagMap =
      InvalidatedBinding<decltype(VS::Battle::Ai::tileFlagMap)>();
  VS::Battle::Ai::specialTerrainHeights =
      InvalidatedBinding<decltype(VS::Battle::Ai::specialTerrainHeights)>();
  VS::Battle::Ai::RoomAiTables& tables =
      VS::Battle::Ai::LiveRoomAiTables().emplace();
  tables.routes[0] = 0x55557777;
  tables.waypoints[0] = 0x8001;
  tables.blocked_directions.assign(1, 0xAB);
}

void SeedInvalidatedPlanningBindings() {
  VS::Battle::Ai::arenaOrbit =
      InvalidatedBinding<decltype(VS::Battle::Ai::arenaOrbit)>();
}

void SeedInvalidatedFrameBindings(VS::Battle::Ai::FrameContext& frame) {
  frame.room_generation =
      VS::Battle::Ai::CaptureLiveFrameContinuation().room_generation;
  std::fill_n(frame.actors, std::size(frame.actors),
              InvalidatedBinding<VS::Battle::Ai::ActorAiState*>());
  frame.room.emplace().contact_mask = 0x81;
  frame.heightMap.emplace()[0][0] = 0x1234;
  frame.tileFlags.emplace()[0][0] = 0x21;
  frame.area_routes.emplace()[0] = {0xAAAA, 0x5555};
  frame.waypoints.emplace()[0] = 0x8001;
  frame.patrol_routes.emplace()[0] = 0x8002;
  frame.terrainRegions.emplace(1, 0xAB);
  frame.walk_valid = 0xFF;
  frame.randomState = 0x1234;
  CHECK(VS::Battle::Ai::CommitLiveFrameContinuation(
      {.work = frame, .room_generation = frame.room_generation}));
}

void CheckInvalidatedRoomBindings() {
  CHECK(VS::Battle::Ai::roomAiState == nullptr);
  CHECK(VS::Battle::Ai::tileFlagMap == nullptr);
  CHECK(VS::Battle::Ai::specialTerrainHeights == nullptr);
  CHECK_FALSE(VS::Battle::Ai::LiveRoomAiTables().has_value());
}

void CheckInvalidatedPlanningBindings() {
  CHECK(VS::Battle::Ai::arenaOrbit == nullptr);
}

void CheckInvalidatedMembership(const VS::Battle::Ai::FrameContext& frame) {
  CHECK(
      std::ranges::all_of(VS::Battle::Ai::actorAiStates,
                          [](const auto* state) { return state == nullptr; }));
  for (std::size_t slot = 0; slot < VS::Battle::Ai::kFrameActorSlots; ++slot) {
    CHECK(frame.Actor(slot) == nullptr);
  }
  CHECK(VS::Battle::Ai::attributeActorMask == 0);
  CHECK(VS::Battle::Ai::secondPerceptionTarget == 0);
  CHECK(VS::Battle::Ai::candidateEngagedThisUpdate == 0);
}

void CheckInvalidatedFrameBindings(const VS::Battle::Ai::FrameContext& frame) {
  CHECK_FALSE(frame.RoomBindingIsCurrent());
  const auto current = VS::Battle::Ai::CaptureLiveFrameContinuation();
  CHECK(current.room_generation != frame.room_generation);
  CHECK(current.work.walk_valid == 0);
  CHECK(current.work.randomState == 0);
  CHECK_FALSE(VS::Battle::Ai::CommitLiveFrameContinuation(
      {.work = frame, .room_generation = frame.room_generation}));
}
}  // namespace

TEST_CASE("Room AI maps own their storage outside the game heap",
          "[ai][room][room-owner][issue-540]") {
  SessionBindingSnapshot saved;
  std::vector<std::byte> arena(0x10000);
  const VS::Core::Memory::ScopedLiveGameHeap heap(arena);
  PublishedRoomScope room;
  VS::Battle::Ai::RoomAiGrid grid{};
  grid.settings.flight_ceiling = 512;
  grid.flags[2][3] = 0x1234;
  grid.heights[2][3] = 321;
  room.runtime.PublishRoomAiMap(grid);
  REQUIRE(VS::Battle::Ai::roomAiState != nullptr);
  CHECK(VS::Core::Memory::GameHeap().Empty());
  CHECK_FALSE(
      VS::Core::Memory::LivePayloadContaining(VS::Battle::Ai::roomAiState)
          .has_value());
  CHECK(VS::Battle::Ai::roomAiState->flight_ceiling == 512);
  CHECK(VS::Battle::Ai::tileFlagMap[2][3] == 0x1234);
  CHECK(VS::Battle::Ai::specialTerrainHeights[2][3] == 321);
}

TEST_CASE("Room AI replacement clears prior state and retires captures",
          "[ai][room][room-owner][issue-540]") {
  SessionBindingSnapshot saved;
  std::vector<std::byte> arena(0x10000);
  const VS::Core::Memory::ScopedLiveGameHeap heap(arena);
  PublishedRoomScope room;
  VS::Battle::Ai::RoomAiGrid grid{};
  grid.navigation.emplace().routes[0] = 0x1234;
  room.runtime.PublishRoomAiMap(grid);
  REQUIRE(VS::Battle::Ai::roomAiState != nullptr);
  VS::Battle::Ai::roomAiState->readiness_level = 9;
  const auto retired = CapturePublishedRoom();
  grid.navigation.reset();
  grid.flags[0][0] = 7;
  room.runtime.PublishRoomAiMap(grid);
  CHECK(retired.RoomForMutation() == nullptr);
  CHECK(VS::Battle::Ai::roomAiState->readiness_level == 0);
  CHECK(VS::Battle::Ai::tileFlagMap[0][0] == 7);
  CHECK_FALSE(VS::Battle::Ai::LiveRoomAiTables());
  CHECK(VS::Core::Memory::GameHeap().Empty());
}

TEST_CASE("Room AI map release preserves retained actor state",
          "[ai][room][room-owner][issue-540]") {
  SessionBindingSnapshot saved;
  std::vector<std::byte> arena(0x10000);
  const VS::Core::Memory::ScopedLiveGameHeap heap(arena);
  PublishedRoomScope room;
  VS::Battle::Ai::ActorAiState retained{};
  VS::Battle::Ai::actorAiStates[0] = &retained;
  room.runtime.PublishRoomAiMap({});
  const auto retired = CapturePublishedRoom();
  room.runtime.ReleaseRoomAiMap();
  CheckInvalidatedRoomBindings();
  CHECK(VS::Battle::Ai::actorAiStates[0] == &retained);
  CHECK_FALSE(retired.RoomBindingIsCurrent());
  CHECK_FALSE(room.runtime.PublishedSettings());
  CHECK(VS::Core::Memory::GameHeap().Empty());
}

TEST_CASE("Room AI storage resets after the game heap is reclaimed",
          "[ai][room][room-owner][session-reset][issue-540]") {
  SessionBindingSnapshot saved;
  std::vector<std::byte> arena(0x10000);
  const VS::Core::Memory::ScopedLiveGameHeap heap(arena);
  PublishedRoomScope room;
  room.runtime.PublishRoomAiMap({});
  const auto retired = CapturePublishedRoom();
  std::ranges::fill(arena, std::byte{0xEE});
  VS::Core::Memory::InitializeLiveHeapAt(
      arena.data(), static_cast<std::uint32_t>(arena.size()));
  const auto refused = VS::Core::Memory::RefusedLiveHeapRequestCount();
  VS::Battle::Ai::InvalidateSessionBindings();
  CheckInvalidatedRoomBindings();
  VS::Battle::Ai::InvalidateSessionBindings();
  room.runtime.PublishRoomAiMap({});
  CHECK(retired.RoomForMutation() == nullptr);
  room.runtime.ReleaseRoomAiMap();
  CHECK(VS::Core::Memory::RefusedLiveHeapRequestCount() == refused);
  CHECK(VS::Core::Memory::GameHeap().Empty());
}

TEST_CASE("AI planner stats capture is independent of the game heap",
          "[ai][planning][session-reset][stats-lifecycle-live][issue-57]") {
  SessionBindingSnapshot saved;
  std::vector<std::byte> arena(0x10000);
  const VS::Core::Memory::ScopedLiveGameHeap heap(arena);
  VS::Battle::Actor actor{};
  VS::Battle::ActorStats stats{};
  stats.current_hp = 100;
  actor.stats = &stats;
  std::fill_n(VS::Battle::actors.begin(), saved.battle_actors.size(), nullptr);
  VS::Battle::actors[0] = &actor;
  VS::Battle::Ai::FrameContext frame;
  frame.room_generation =
      VS::Battle::Ai::CaptureLiveFrameContinuation().room_generation;
  frame.planning_actors = VS::Battle::Ai::CaptureLiveFramePlanningActors();
  std::optional<VS::Battle::Ai::PlanningStatsSnapshot> capture;
  REQUIRE(VS::Battle::Ai::SnapshotLivePlanningActorStats(frame, capture));
  // Reclaiming and reusing the whole game heap must not reach the capture
  // the planner owns.
  std::ranges::fill(arena, std::byte{0xEE});
  VS::Core::Memory::InitializeLiveHeapAt(
      arena.data(), static_cast<std::uint32_t>(arena.size()));
  stats.current_hp = 1;
  SECTION("restores within its room") {
    VS::Battle::Ai::RestoreLivePlanningActorStats(frame, capture);
    CHECK(stats.current_hp == 100);
  }
  SECTION("writes nothing into a reset session") {
    VS::Battle::Ai::InvalidateSessionBindings();
    VS::Battle::actors[0] = &actor;
    VS::Battle::Ai::RestoreLivePlanningActorStats(frame, capture);
    CHECK(stats.current_hp == 1);
  }
  CHECK_FALSE(capture.has_value());
}

TEST_CASE("Room transitions retire scene storage and retain owned actor AI",
          "[ai][scene-ai-owner][room-owner][issue-540]") {
  SessionBindingSnapshot saved;
  ActorHandleScope actors;
  PublishedRoomScope room;
  room.runtime.PublishRoomAiMap({});
  VS::Battle::Actor actor{};
  const auto frame = CaptureOwnedActor(actor);
  auto* state = frame.Actor(0);
  REQUIRE(state != nullptr);
  const auto route = CreateOwnedRoute(*state);
  auto& scene = VS::Battle::Ai::LiveSceneStateStore();
  VS::Battle::Ai::arenaOrbit = scene.PublishArena(900);
  SECTION("replacement") { room.runtime.PublishRoomAiMap({}); }
  SECTION("release") { room.runtime.ReleaseRoomAiMap(); }
  CHECK(VS::Battle::Ai::LiveActorStateStore().Find(
            VS::Actors::LiveActorIdentity(&actor)) == state);
  CHECK(state->native_pointer_18c == nullptr);
  CHECK_FALSE(scene.ResolveOverride(route));
  CHECK(scene.Arena() == nullptr);
  CHECK(VS::Battle::Ai::arenaOrbit == nullptr);
}

TEST_CASE("Scene AI storage resets without reading reclaimed parent links",
          "[ai][scene-ai-owner][session-reset][issue-540]") {
  SessionBindingSnapshot saved;
  ActorHandleScope actors;
  VS::Battle::Actor actor{};
  std::vector<std::byte> arena(0x10000);
  const VS::Core::Memory::ScopedLiveGameHeap heap(arena);
  const auto frame = CaptureOwnedActor(actor);
  auto* state = frame.Actor(0);
  REQUIRE(state != nullptr);
  const auto route = CreateOwnedRoute(*state);
  auto& scene = VS::Battle::Ai::LiveSceneStateStore();
  VS::Battle::Ai::arenaOrbit = scene.PublishArena(900);
  state->native_pointer64 =
      InvalidatedBinding<decltype(state->native_pointer64)>();
  std::ranges::fill(arena, std::byte{0xEE});
  VS::Core::Memory::InitializeLiveHeapAt(
      arena.data(), static_cast<std::uint32_t>(arena.size()));
  const auto refused = VS::Core::Memory::RefusedLiveHeapRequestCount();
  VS::Battle::Ai::InvalidateSessionBindings();
  CHECK_FALSE(scene.ResolveOverride(route));
  CHECK(scene.Arena() == nullptr);
  CHECK(frame.Actor(0) == nullptr);
  CHECK(VS::Core::Memory::RefusedLiveHeapRequestCount() == refused);
  CHECK(VS::Core::Memory::GameHeap().Empty());
}

TEST_CASE("Actor AI storage resets after the game heap is reclaimed",
          "[ai][actor-ai-owner][session-reset][issue-540]") {
  SessionBindingSnapshot saved;
  ActorHandleScope actors;
  VS::Battle::Actor actor{};
  std::vector<std::byte> arena(0x10000);
  const VS::Core::Memory::ScopedLiveGameHeap heap(arena);
  const auto retired = CaptureOwnedActor(actor);
  const auto owner = VS::Actors::LiveActorIdentity(&actor);
  std::ranges::fill(arena, std::byte{0xEE});
  VS::Core::Memory::InitializeLiveHeapAt(
      arena.data(), static_cast<std::uint32_t>(arena.size()));
  const auto refused = VS::Core::Memory::RefusedLiveHeapRequestCount();
  VS::Battle::Ai::InvalidateSessionBindings();
  CHECK(VS::Battle::Ai::LiveActorStateStore().Find(owner) == nullptr);
  CHECK(VS::Actors::LiveActorAiState(owner) == nullptr);
  CHECK(retired.Actor(0) == nullptr);
  VS::Battle::Ai::InvalidateSessionBindings();
  CHECK(VS::Core::Memory::RefusedLiveHeapRequestCount() == refused);
  CHECK(VS::Core::Memory::GameHeap().Empty());
}

TEST_CASE("AI session invalidation never touches reclaimed allocation storage",
          "[ai][session-reset]") {
  SessionBindingSnapshot saved;
  VS::Battle::Ai::FrameContext frame;
  SeedInvalidatedRoomBindings();
  SeedInvalidatedPlanningBindings();
  SeedInvalidatedFrameBindings(frame);
  auto* dead = InvalidatedBinding<VS::Battle::Ai::ActorAiState*>();
  std::fill_n(VS::Battle::Ai::actorAiStates.begin(), saved.actors.size(), dead);
  VS::Battle::Ai::attributeActorMask = 0x1D;
  VS::Battle::Ai::secondPerceptionTarget = 4;
  VS::Battle::Ai::candidateEngagedThisUpdate = 1;
  VS::Battle::Ai::InvalidateSessionBindings();
  CheckInvalidatedRoomBindings();
  CheckInvalidatedPlanningBindings();
  CheckInvalidatedFrameBindings(frame);
  CheckInvalidatedMembership(frame);
  CHECK(VS::Battle::Ai::decisionCallbacks == saved.callbacks);
  VS::Battle::Ai::InvalidateSessionBindings();
  CheckInvalidatedMembership(frame);
}

TEST_CASE("AI frame work remains independent across interleaved operations",
          "[ai][query-context][frame-work][issue-57]") {
  SessionBindingSnapshot saved;
  auto seed = VS::Battle::Ai::CaptureLiveFrameContinuation();
  seed.work = {.walk_valid = 0xFF, .randomState = 0x7FFF, .lastBudgetTick = 2};
  REQUIRE(VS::Battle::Ai::CommitLiveFrameContinuation(seed));
  {
    VS::Battle::Ai::LiveFrameOperation first;
    {
      VS::Battle::Ai::LiveFrameOperation second;
      CHECK(VS::Battle::Ai::NextLiveActorRandomMasked(second, 128) == 1);
      second.lastBudgetTick = 7;
      CHECK(VS::Battle::Ai::NextLiveActorRandomMasked(second, 128) == 8);
      second.ClearDirectionTests();
    }
    CHECK(first.randomState == 0x7FFF);
    CHECK(first.walk_valid == 0xFF);
    CHECK(VS::Battle::Ai::NextLiveActorRandomMasked(first, 128) == 1);
  }
  const auto continued = VS::Battle::Ai::CaptureLiveFrameContinuation().work;
  CHECK(continued.randomState == 0x8001);
  CHECK(continued.lastBudgetTick == 2);
  CHECK(continued.walk_valid == 0xFF);
}

TEST_CASE("Retired AI operations cannot publish work or saved movement RNG",
          "[ai][query-context][frame-work][session-reset][issue-57]") {
  SessionBindingSnapshot saved;
  VS::Battle::Ai::savedMovementRandomState = 41;
  {
    VS::Battle::Ai::LiveFrameOperation retired;
    retired.randomState = 0xFEDCBA98;
    retired.lastBudgetTick = 27;
    VS::Battle::Ai::InvalidateSessionBindings();
    auto replacement = VS::Battle::Ai::CaptureLiveFrameContinuation();
    replacement.work = {.randomState = 0x1234, .lastBudgetTick = 3};
    REQUIRE(VS::Battle::Ai::CommitLiveFrameContinuation(replacement));
    CHECK_FALSE(retired.RoomBindingIsCurrent());
    VS::Battle::Ai::SaveLiveMovementRandomState(retired);
    CHECK(VS::Battle::Ai::savedMovementRandomState == 41);
  }
  VS::Battle::Ai::LiveFrameOperation next;
  CHECK(next.randomState == 0x1234);
  CHECK(next.lastBudgetTick == 3);
  CHECK(VS::Battle::Ai::NextLiveActorRandomMasked(next, 128) == 0x37);
}
