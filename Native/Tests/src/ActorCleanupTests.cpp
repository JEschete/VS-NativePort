#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <type_traits>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorRecord.hpp"
#include "Actors/ActorRosterLive.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/AppearanceLive.hpp"
#include "Actors/AppearanceTransition.hpp"
#include "Actors/AppearanceTransitionLive.hpp"
#include "Actors/SkeletonLiveState.hpp"
#include "Actors/WeaponModel.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActorCleanupLive.hpp"
#include "Battle/Ai/ActorSettingsLive.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/ActorStateStore.hpp"
#include "Battle/Ai/AiViews.hpp"
#include "Battle/Ai/BossOrbitLive.hpp"
#include "Battle/Ai/EngagementLive.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/Movement.hpp"
#include "Battle/Ai/Navigation.hpp"
#include "Battle/Ai/OrbitingBoss.hpp"
#include "Battle/Ai/SceneStateStore.hpp"
#include "Battle/Damage.hpp"
#include "Battle/Feedback.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Legacy/Psx.hpp"
#include "State/Timers.hpp"
#include "TestSupport/RoomInstances.hpp"

using VS::Legacy::LoadImage;
using VS::Legacy::RECT;
using VS::Legacy::StoreImage;

namespace {
struct CleanupFixture {
  decltype(VS::Battle::actors) saved_actors = VS::Battle::actors;
  decltype(VS::Battle::Ai::actorAiStates) saved_states =
      VS::Battle::Ai::actorAiStates;
  decltype(VS::Battle::actorMarkers) saved_markers = VS::Battle::actorMarkers;
  VS::Battle::Ai::RoomAiState* saved_room = VS::Battle::Ai::roomAiState;
  decltype(VS::Battle::Ai::tileFlagMap) saved_flags =
      VS::Battle::Ai::tileFlagMap;
  VS::Battle::Ai::ArenaOrbitState* saved_orbit = VS::Battle::Ai::arenaOrbit;
  VS::Battle::Ai::FrameContext frame{};
  int saved_attribute = VS::Battle::Ai::attributeActorMask;
  int saved_busy = VS::Battle::Ai::candidateEngagedThisUpdate;
  alignas(VS::Core::Memory::kHeapUnitBytes)
      std::array<std::byte, VS::Core::Memory::kHeapUnitBytes * 3072> arena{};
  VS::Core::Memory::ScopedLiveGameHeap heap{arena};
  std::array<VS::Battle::Actor, 3> actors{};
  VS::Battle::Ai::RoomAiState room{};
  std::uint16_t flags[32][32]{};

  CleanupFixture() {
    VS::Actors::ResetLiveActorHandles();
    VS::Battle::Ai::roomAiState = &room;
    VS::Battle::Ai::tileFlagMap = flags;
    VS::Battle::Ai::arenaOrbit = nullptr;
    VS::Battle::Ai::attributeActorMask = 0;
    VS::Battle::Ai::candidateEngagedThisUpdate = 0;
    std::fill_n(VS::Battle::actors.begin(), saved_actors.size(), nullptr);
    std::fill_n(VS::Battle::Ai::actorAiStates.begin(), saved_states.size(),
                nullptr);
    const std::array<int, 3> ids{0, 2, 5};
    for (std::size_t index = 0; index < actors.size(); ++index) {
      actors[index].id = ids[index];
      actors[index].kind = 4;
      actors[index].command_flags = 0xFF;
      REQUIRE(
          VS::Actors::InstallLiveActorInstance(
              ids[index], &actors[index], VS::Actors::ActorShape::kEquipped) !=
          VS::Actors::SpawnedActor::kNone);
    }
    for (std::size_t index = 1; index < actors.size(); ++index) {
      actors[index - 1].next = VS::Actors::LiveActorIdentity(&actors[index]);
    }
    room.max_tile_x = room.max_tile_z = 31;
    room.min_tile_x = room.min_tile_z = 0;
    room.engagement_limit = 2;
    VS::Battle::Ai::StoreEngagedMask(room, 0);
    room.engaged_count = 0;
  }

  ~CleanupFixture() {
    VS::Actors::ResetLiveActorHandles();
    std::copy(saved_actors.begin(), saved_actors.end(),
              VS::Battle::actors.begin());
    std::copy(saved_states.begin(), saved_states.end(),
              VS::Battle::Ai::actorAiStates.begin());
    std::copy(saved_markers.begin(), saved_markers.end(),
              VS::Battle::actorMarkers.begin());
    VS::Battle::Ai::roomAiState = saved_room;
    VS::Battle::Ai::tileFlagMap = saved_flags;
    VS::Battle::Ai::arenaOrbit = saved_orbit;
    VS::Battle::Ai::attributeActorMask = saved_attribute;
    VS::Battle::Ai::candidateEngagedThisUpdate = saved_busy;
  }

  VS::Battle::Ai::ActorAiState* AllocateState(std::size_t index) {
    const auto owner = VS::Actors::LiveActorIdentity(&actors[index]);
    const auto allocated = VS::Battle::Ai::LiveActorStateStore().Create(owner);
    REQUIRE(allocated.has_value());
    if (!allocated) return nullptr;
    auto* state = *allocated;
    state->actor_id = static_cast<std::uint8_t>(actors[index].id);
    state->actor =
        reinterpret_cast<VS::Battle::Ai::EngagementData*>(&actors[index]);
    state->next_tile.word = 0x00070004;
    REQUIRE(VS::Actors::BindLiveActorAiState(
        VS::Actors::LiveActorIdentity(&actors[index]), state));
    VS::Battle::Ai::actorAiStates[state->actor_id] = state;
    VS::Battle::Ai::attributeActorMask |= 1 << state->actor_id;
    frame.actors[state->actor_id] = state;
    frame.actor_bindings[state->actor_id] =
        VS::Actors::CaptureLiveActorAiBinding(
            VS::Actors::LiveActorIdentity(&actors[index]));
    return state;
  }

  void RetireState(std::size_t index) {
    VS::Battle::Ai::FreeLiveActorInstanceAi(
        VS::Actors::LiveActorIdentity(&actors[index]),
        VS::Battle::Ai::ActorAiTeardown::kActorRemoval);
  }

  static VS::Battle::Ai::ActorAiState* AllocateRoute(
      VS::Battle::Ai::ActorAiState& parent) {
    const auto allocated = VS::Battle::Ai::LiveSceneStateStore().CreateOverride(
        parent, VS::Actors::CaptureLiveActorAiBindingForState(&parent));
    REQUIRE(allocated.has_value());
    if (!allocated) return nullptr;
    parent.native_pointer_18c = *allocated;
    return *allocated;
  }

  void CaptureCleanupInputs() {
    frame.room =
        VS::Battle::Ai::CaptureFrameRoomInputs(VS::Battle::Ai::roomAiState);
    frame.tileFlags =
        VS::Field::CaptureTerrainCells(VS::Battle::Ai::tileFlagMap);
  }
};

void CheckRetiredAiOwnership(const CleanupFixture& fixture,
                             const VS::Battle::Ai::ActorAiState* peer) {
  CHECK(VS::Battle::Ai::actorAiStates[2] == nullptr);
  CHECK(fixture.frame.Actor(2) == nullptr);
  CHECK(VS::Battle::Ai::attributeActorMask == (1 << 5));
  CHECK(fixture.room.engaged_count == 0);
  CHECK(VS::Battle::Ai::actorAiStates[5] == peer);
  CHECK(fixture.frame.Actor(5) == peer);
  CHECK(peer->linked_actor == 16);
}

void CheckEmptyEngagement(const VS::Battle::Ai::RoomAiState& room) {
  CHECK(room.engaged_count == 0);
  CHECK(room.engaged_head == nullptr);
  CHECK(room.engaged_cursor == nullptr);
}

void CheckForeignSlotRetirement(const CleanupFixture& fixture,
                                VS::Actors::SpawnedActor owner,
                                VS::Battle::Ai::ActorAiState* peer) {
  CheckEmptyEngagement(fixture.room);
  CHECK(VS::Battle::Ai::actorAiStates[2] == peer);
  const std::array<VS::Battle::Ai::ActorAiState*, 3> expected = {peer, nullptr,
                                                                 peer};
  const std::array actual = {fixture.frame.actors[2], fixture.frame.Actor(2),
                             fixture.frame.Actor(5)};
  CHECK(actual == expected);
  CHECK(VS::Battle::Ai::LiveActorStateStore().Find(owner) == nullptr);
  CHECK(VS::Battle::Ai::LiveActorStateStore().Owns(peer));
}

void CheckDestroyedActor(const VS::Battle::Ai::FrameContext& frame,
                         std::size_t slot, VS::Actors::SpawnedActor owner) {
  CHECK(VS::Battle::actors[slot] == nullptr);
  CHECK(VS::Battle::Ai::actorAiStates[slot] == nullptr);
  CHECK(frame.Actor(slot) == nullptr);
  CHECK(VS::Battle::Ai::LiveActorStateStore().Find(owner) == nullptr);
  CHECK(VS::Core::Memory::GameHeap().Empty());
}

// Applies zeroed settings to Ashley's state with the given sub-type. Her
// state keeps the action metadata to her cost threshold; the following
// actors' states let the link resolution run.
VS::Battle::Ai::ActorAiState* ApplySubTypeSettings(CleanupFixture& fixture,
                                                   int sub_type) {
  const VS::test_support::ScopedRoomAiTables no_tables(std::nullopt);
  auto* state = fixture.AllocateState(0);
  fixture.AllocateState(1);
  fixture.AllocateState(2);
  fixture.actors[0].sub_type = static_cast<std::uint16_t>(sub_type);
  state->linked_actor = 7;
  VS::Battle::Ai::SettingsWord settings{};
  VS::Battle::Ai::ApplyLiveActorAiSettings(
      reinterpret_cast<VS::Battle::Ai::SettingsView*>(state), &settings);
  return state;
}

// Frees the orbit and the three states ApplySubTypeSettings allocated.
void ReleaseSubTypeSettings(CleanupFixture& fixture) {
  VS::Battle::Ai::FreeLiveActorAiState(&fixture.actors[2]);
  VS::Battle::Ai::FreeLiveActorAiState(&fixture.actors[1]);
  fixture.RetireState(0);
}
}  // namespace

TEST_CASE("Reaction requests draw before checking full-width route ownership",
          "[ai][cleanup]") {
  CleanupFixture fixture;
  auto* state = fixture.AllocateState(1);
  fixture.frame.randomState = 40;
  fixture.frame.lastBudgetTick = 1;
  state->native_pointer_18c =
      reinterpret_cast<void*>(std::uintptr_t{0x100000000});
  VS::Battle::Ai::SetLiveActorAiReactionWithDelay(
      fixture.frame,
      reinterpret_cast<VS::Battle::Ai::PerceptionUpdateView*>(state), 1, 64);
  CHECK(fixture.frame.randomState == 41);
  CHECK(state->decision_delay == 0);
  CHECK(fixture.actors[1].command_flags == 0xFF);
  state->native_pointer_18c = nullptr;
  VS::Battle::Ai::SetLiveActorAiReactionWithDelay(
      fixture.frame,
      reinterpret_cast<VS::Battle::Ai::PerceptionUpdateView*>(state), 0x123,
      64);
  CHECK(state->decision_delay == 30);
  CHECK(fixture.actors[1].command_flags == 0x23);
  VS::Battle::Ai::FreeLiveActorAiState(&fixture.actors[1]);
}

TEST_CASE("Defeat detaches every native peer reference before repeat cleanup",
          "[ai][cleanup]") {
  CleanupFixture fixture;
  auto* first = fixture.AllocateState(1);
  auto* second = fixture.AllocateState(2);
  first->linked_actor = 5;
  second->linked_actor = 5;
  VS::Battle::Ai::ClearLiveActorAiLinksAndPlan(5);
  CHECK(first->linked_actor == 16);
  CHECK(second->linked_actor == 16);
  VS::Battle::Ai::ClearLiveActorAiLinksAndPlan(5);
  VS::Battle::Ai::FreeLiveActorAiState(&fixture.actors[1]);
  VS::Battle::Ai::FreeLiveActorAiState(&fixture.actors[2]);
  CHECK(VS::Core::Memory::GameHeap().Empty());
}

TEST_CASE("Captured AI bindings reject same-address component replacement",
          "[ai][cleanup][frame-work][actor-owner-boundaries][issue-57]") {
  CleanupFixture fixture;
  auto* state = fixture.AllocateState(1);
  const auto owner = VS::Actors::LiveActorIdentity(&fixture.actors[1]);
  const auto captured = fixture.frame;
  CHECK(captured.Actor(2) == state);
  REQUIRE(VS::Actors::UnbindLiveActorAiState(owner, state));
  CHECK(captured.Actor(2) == nullptr);
  REQUIRE(VS::Actors::BindLiveActorAiState(owner, state));
  CHECK(captured.Actor(2) == nullptr);
  fixture.frame.actor_bindings[2] =
      VS::Actors::CaptureLiveActorAiBinding(owner);
  CHECK(fixture.frame.Actor(2) == state);
  VS::Battle::Ai::FreeLiveActorAiState(&fixture.actors[1]);
  CHECK(fixture.frame.Actor(2) == nullptr);
  CHECK(VS::Core::Memory::GameHeap().Empty());
}

TEST_CASE("AI navigation override views retain a full native pointer",
          "[ai][cleanup][layout]") {
  REQUIRE(
      sizeof(decltype(VS::Battle::Ai::PerceptionUpdateView::scripted_route)) ==
      sizeof(void*));
  CHECK(std::is_pointer_v<
        decltype(VS::Battle::Ai::PerceptionUpdateView::scripted_route)>);
  CHECK(offsetof(VS::Battle::Ai::PerceptionUpdateView, scripted_route) ==
        offsetof(VS::Battle::Ai::ActorAiState, native_pointer_18c));
}

TEST_CASE(
    "AI navigation override release frees the actual full-width heap block",
    "[ai][cleanup]") {
  CleanupFixture fixture;
  auto* state = fixture.AllocateState(1);
  auto* route = fixture.AllocateRoute(*state);
  REQUIRE(route != nullptr);
  state->native_pointer_18c = route;
  const auto binding =
      VS::Battle::Ai::LiveSceneStateStore().CaptureOverride(route);
  REQUIRE(binding.has_value());
  if (!binding) return;
  CHECK(reinterpret_cast<uintptr_t>(route) > 0xFFFFFFFFu);
  VS::Battle::Ai::FreeLiveActorNavigationOverride(2);
  CHECK(state->native_pointer_18c == nullptr);
  CHECK_FALSE(VS::Battle::Ai::LiveSceneStateStore().ResolveOverride(*binding));
  VS::Battle::Ai::FreeLiveActorNavigationOverride(2);
  VS::Battle::Ai::FreeLiveActorAiState(&fixture.actors[1]);
  CHECK(VS::Core::Memory::GameHeap().Empty());
}

TEST_CASE(
    "AI reservation cleanup respects bounds and preserves other cell flags",
    "[ai][cleanup]") {
  CleanupFixture fixture;
  auto* state = fixture.AllocateState(1);
  fixture.flags[7][4] = 0xFFFF;
  state->on_moving_platform = 7;
  fixture.CaptureCleanupInputs();
  VS::Battle::Ai::ReleaseLiveActorAiReservations(fixture.frame, state);
  CHECK(state->on_moving_platform == 0);
  CHECK(fixture.flags[7][4] == 0xFF7F);
  CHECK(fixture.frame.TileFlagsAt(4, 7) == 0xFF7F);
  VS::Battle::Ai::ForceReleaseLiveActorAiReservations(2);
  CHECK(state->on_moving_platform == 1);
  fixture.room.max_tile_z = 5;
  fixture.flags[7][4] = 0xFFFF;
  fixture.CaptureCleanupInputs();
  VS::Battle::Ai::ReleaseLiveActorAiReservations(fixture.frame, state);
  CHECK(fixture.flags[7][4] == 0xFFFF);
  VS::Battle::Ai::tileFlagMap = nullptr;
  fixture.room.max_tile_z = 12;
  state->on_moving_platform = 1;
  fixture.CaptureCleanupInputs();
  VS::Battle::Ai::ReleaseLiveActorAiReservations(fixture.frame, state);
  CHECK(state->on_moving_platform == 0);
  VS::Battle::Ai::tileFlagMap = fixture.flags;
  VS::Battle::Ai::FreeLiveActorAiState(&fixture.actors[1]);
}

TEST_CASE(
    "AI teardown detaches peers and special actors before releasing state",
    "[ai][cleanup]") {
  CleanupFixture fixture;
  auto* removed = fixture.AllocateState(1);
  auto* peer = fixture.AllocateState(2);
  peer->linked_actor = 2;
  fixture.room.special_actors[0] = fixture.room.special_actors[3] =
      VS::Actors::LiveActorIdentity(&fixture.actors[1]);
  fixture.room.special_actors[1] =
      VS::Actors::LiveActorIdentity(&fixture.actors[2]);
  REQUIRE(VS::Battle::Ai::TryEngageLiveActor(removed));
  VS::Battle::Ai::FreeLiveActorAiState(&fixture.actors[1]);
  CHECK(VS::Battle::Ai::actorAiStates[2] == nullptr);
  CHECK(VS::Battle::Ai::actorAiStates[5] == peer);
  CHECK(peer->linked_actor == 16);
  CHECK(VS::Battle::Ai::attributeActorMask == (1 << 5));
  CHECK(fixture.room.special_actors[0] == VS::Actors::SpawnedActor::kNone);
  CHECK(fixture.room.special_actors[3] == VS::Actors::SpawnedActor::kNone);
  CHECK(fixture.room.special_actors[1] ==
        VS::Actors::LiveActorIdentity(&fixture.actors[2]));
  VS::Battle::Ai::FreeLiveActorAiState(&fixture.actors[2]);
  CHECK(VS::Core::Memory::GameHeap().Empty());
}

TEST_CASE("AI teardown uses the actor identity rather than its mutable ID",
          "[ai][cleanup][actor-ownership-final]") {
  CleanupFixture fixture;
  fixture.AllocateState(1);
  auto* peer = fixture.AllocateState(2);
  fixture.actors[1].id = 5;

  VS::Battle::Ai::FreeLiveActorAiState(&fixture.actors[1]);
  CHECK(VS::Battle::Ai::actorAiStates[2] == nullptr);
  CHECK(VS::Battle::Ai::actorAiStates[5] == peer);

  fixture.actors[1].id = 2;
  for (std::size_t index = 1; index < fixture.actors.size(); ++index) {
    if (VS::Battle::Ai::actorAiStates[fixture.actors[index].id] != nullptr) {
      VS::Battle::Ai::FreeLiveActorAiState(&fixture.actors[index]);
    }
  }
  CHECK(VS::Core::Memory::GameHeap().Empty());
}

TEST_CASE("AI teardown leaves no engaged-list or marker references",
          "[ai][cleanup]") {
  CleanupFixture fixture;
  auto* state = fixture.AllocateState(1);
  REQUIRE(VS::Battle::Ai::TryEngageLiveActor(state));
  VS::Battle::actorMarkers[2] = 0x47;
  VS::Battle::Ai::FreeLiveActorAiState(&fixture.actors[1]);
  CheckEmptyEngagement(fixture.room);
  CHECK(VS::Battle::actorMarkers[2] == 0);
  CHECK(fixture.actors[1].command_flags == 0xF8);
  VS::Battle::Ai::FreeLiveActorAiState(&fixture.actors[1]);
  CHECK(VS::Core::Memory::GameHeap().Empty());
}

TEST_CASE("AI teardown releases its own state and preserves a foreign slot",
          "[ai][cleanup][actor-owner-boundaries]") {
  CleanupFixture fixture;
  const auto empty_units = VS::Core::Memory::GameHeap().FreeUnits();
  auto* removed = fixture.AllocateState(1);
  auto* route = fixture.AllocateRoute(*removed);
  REQUIRE(route != nullptr);
  removed->native_pointer_18c = route;
  const auto before_peer = VS::Core::Memory::GameHeap().FreeUnits();
  auto* peer = fixture.AllocateState(2);
  CHECK(VS::Core::Memory::GameHeap().FreeUnits() == before_peer);
  const auto owner = VS::Actors::LiveActorIdentity(&fixture.actors[1]);
  REQUIRE(VS::Battle::Ai::TryEngageLiveActor(removed));
  VS::Battle::Ai::actorAiStates[2] = peer;
  fixture.frame.actors[2] = peer;

  VS::Battle::Ai::FreeLiveActorAiState(&fixture.actors[1]);
  CheckForeignSlotRetirement(fixture, owner, peer);
  CHECK(VS::Core::Memory::GameHeap().FreeUnits() == empty_units);
  VS::Battle::Ai::actorAiStates[2] = nullptr;
  fixture.frame.actors[2] = nullptr;
  fixture.RetireState(1);
  fixture.RetireState(2);
  CHECK(VS::Core::Memory::GameHeap().Empty());
}

TEST_CASE("AI teardown preserves the original Ashley state lifetime",
          "[ai][cleanup]") {
  CleanupFixture fixture;
  auto* state = fixture.AllocateState(0);
  fixture.AllocateRoute(*state);
  REQUIRE(state->native_pointer_18c != nullptr);
  VS::Battle::Ai::FreeLiveActorAiState(&fixture.actors[0]);
  CHECK(VS::Battle::Ai::actorAiStates[0] == state);
  CHECK(state->native_pointer_18c == nullptr);
  CHECK(VS::Battle::Ai::LiveActorStateStore().Find(
            VS::Actors::LiveActorIdentity(&fixture.actors[0])) == state);
  fixture.RetireState(0);
  CHECK(VS::Battle::Ai::actorAiStates[0] == nullptr);
  CHECK(VS::Core::Memory::GameHeap().Empty());
}

TEST_CASE("Actor destruction retires AI even after the room map is gone",
          "[ai][cleanup][actor55-integration]") {
  const std::size_t index = GENERATE(std::size_t{0}, std::size_t{1});
  const bool has_room = GENERATE(false, true);
  const bool has_grid = GENERATE(false, true);
  CleanupFixture fixture;
  auto& actor = fixture.actors[index];
  actor.room_spawn_index = 0x80;
  auto* state = fixture.AllocateState(index);
  auto* route = fixture.AllocateRoute(*state);
  REQUIRE(route != nullptr);
  state->native_pointer_18c = route;
  const auto slot = static_cast<std::size_t>(actor.id);
  const auto owner = VS::Actors::LiveActorIdentity(&actor);
  fixture.frame.actors[slot] = state;
  if (!has_room) {
    VS::Battle::Ai::roomAiState = nullptr;
  }
  if (!has_grid) {
    VS::Battle::Ai::tileFlagMap = nullptr;
  }

  CHECK(VS::Actors::RemoveLiveActorAtSlot(static_cast<unsigned>(slot), 0) == 1);
  CheckDestroyedActor(fixture.frame, slot, owner);
}

TEST_CASE("An actor cannot finalize while its AI allocation remains",
          "[ai][cleanup][actor55-integration]") {
  CleanupFixture fixture;
  auto* state = fixture.AllocateState(1);
  const auto identity = VS::Actors::LiveActorIdentity(&fixture.actors[1]);
  REQUIRE(VS::Actors::ClaimLiveActorRemoval(2, &fixture.actors[1]).has_value());
  VS::Actors::FinalizeLiveActorRemoval(identity);
  CHECK(VS::Battle::actors[2] == &fixture.actors[1]);
  CHECK(VS::Actors::LiveActorAiState(identity) == state);
  VS::Battle::Ai::FreeLiveActorInstanceAi(
      identity, VS::Battle::Ai::ActorAiTeardown::kActorRemoval);
  VS::Actors::FinalizeLiveActorRemoval(identity);
  CHECK(VS::Battle::actors[2] == nullptr);
  CHECK(VS::Core::Memory::GameHeap().Empty());
}

TEST_CASE("AI orbit construction clears reused storage and sets its cooldown",
          "[ai][orbit-state]") {
  const bool supplied = GENERATE(false, true);
  CleanupFixture fixture;
  VS::Battle::Ai::SettingsView input{};
  std::array<unsigned char, sizeof(input)> before{};
  std::memcpy(before.data(), &input, before.size());
  auto* dirty = VS::Core::Memory::AllocateLiveFromLowEnd(
      sizeof(VS::Battle::Ai::ArenaOrbitState));
  REQUIRE(dirty != nullptr);
  std::memset(dirty, 0xA5, sizeof(VS::Battle::Ai::ArenaOrbitState));
  VS::Core::Memory::FreeLiveFromLowEnd(dirty);
  VS::Battle::Ai::AllocateLiveOrbitingBossState(supplied ? &input : nullptr);
  REQUIRE(VS::Battle::Ai::arenaOrbit != nullptr);
  CHECK_FALSE(
      VS::Core::Memory::LivePayloadContaining(VS::Battle::Ai::arenaOrbit)
          .has_value());
  std::array<unsigned char, sizeof(VS::Battle::Ai::ArenaOrbitState)> actual{};
  std::memcpy(actual.data(), VS::Battle::Ai::arenaOrbit, actual.size());
  auto expected = decltype(actual){};
  expected[offsetof(VS::Battle::Ai::ArenaOrbitState, cooldown)] = 0x84;
  expected[offsetof(VS::Battle::Ai::ArenaOrbitState, cooldown) + 1] = 0x03;
  CHECK(actual == expected);
  std::array<unsigned char, sizeof(input)> after{};
  std::memcpy(after.data(), &input, after.size());
  CHECK(after == before);
  CHECK(VS::Core::Memory::GameHeap().Empty());
  VS::Battle::Ai::LiveSceneStateStore().ReleaseArena();
  VS::Battle::Ai::arenaOrbit = nullptr;
  CHECK(VS::Core::Memory::GameHeap().Empty());
}

TEST_CASE("AI settings allocate the orbit state for orbiting boss sub-types",
          "[ai][actor-settings][settings-live][orbit-state]") {
  const auto sub_type = GENERATE(0xAC, 0xAD);
  CleanupFixture fixture;
  auto* state = ApplySubTypeSettings(fixture, sub_type);
  const auto* view =
      reinterpret_cast<const VS::Battle::Ai::SettingsView*>(state);
  CHECK(view->decision_callback ==
        VS::Battle::Ai::UpdateLiveOrbitingBossBehavior);
  CHECK(view->settings_constant19 == 1);
  CHECK(state->linked_actor == 16);
  CHECK(state->max_spell_cost == 1);
  REQUIRE(VS::Battle::Ai::arenaOrbit != nullptr);
  CHECK(VS::Battle::Ai::arenaOrbit->cooldown == 900);
  ReleaseSubTypeSettings(fixture);
  CHECK(VS::Battle::Ai::actorAiStates[2] == nullptr);
  CHECK(VS::Battle::Ai::actorAiStates[5] == nullptr);
  CHECK(VS::Core::Memory::GameHeap().Empty());
}

TEST_CASE("Owned arena bindings reject a retired generation",
          "[ai][orbit-state][scene-ai-owner][issue-540]") {
  CleanupFixture fixture;
  VS::Battle::Ai::AllocateLiveOrbitingBossState(nullptr);
  VS::Battle::Ai::FrameContext frame;
  VS::Battle::Ai::CaptureLiveActorAiQueryInputs(frame);
  CHECK(frame.ArenaForMutation() == VS::Battle::Ai::arenaOrbit);
  VS::Battle::Ai::LiveSceneStateStore().ReleaseArena();
  VS::Battle::Ai::AllocateLiveOrbitingBossState(nullptr);
  // Even a current pointer cannot revive a retired generation.
  frame.arena_orbit = VS::Battle::Ai::arenaOrbit;
  CHECK(frame.ArenaForMutation() == nullptr);
  VS::Battle::Ai::CaptureLiveActorAiQueryInputs(frame);
  CHECK(frame.ArenaForMutation() == VS::Battle::Ai::arenaOrbit);
}

TEST_CASE("AI special orbit teardown releases reconstructed ownership once",
          "[ai][cleanup][orbit-state]") {
  const auto type = GENERATE(0xAC, 0xAD);
  CleanupFixture fixture;
  for (int cycle = 0; cycle < 2; ++cycle) {
    auto* state = fixture.AllocateState(1);
    fixture.actors[1].sub_type = static_cast<std::uint16_t>(type);
    VS::Battle::Ai::AllocateLiveOrbitingBossState(
        reinterpret_cast<VS::Battle::Ai::SettingsView*>(state));
    REQUIRE(VS::Battle::Ai::arenaOrbit != nullptr);
    VS::Battle::Ai::FreeLiveActorAiState(&fixture.actors[1]);
    CHECK(VS::Battle::Ai::arenaOrbit == nullptr);
    CHECK(VS::Core::Memory::GameHeap().Empty());
  }
}
namespace {
struct AppearanceFixture {
  decltype(std::to_array(VS::Actors::weaponModels)) saved_weapons =
      std::to_array(VS::Actors::weaponModels);
  int saved_speed = VS::State::tickSpeed;
  decltype(VS::Actors::actorRecords) saved_models = VS::Actors::actorRecords;
  decltype(VS::Field::gimmickInstances) saved_objects =
      VS::Field::gimmickInstances;
  RECT palette_region{768, 224, 256, 32};
  alignas(std::uint32_t) std::array<std::uint8_t, 16384> saved_cluts{};
  VS::Actors::ActorRecord actor{};

  AppearanceFixture() {
    StoreImage(&palette_region,
               reinterpret_cast<std::uint32_t*>(saved_cluts.data()));
    std::fill_n(VS::Actors::weaponModels, saved_weapons.size(), nullptr);
    std::fill_n(VS::Actors::actorRecords.begin(), saved_models.size(), nullptr);
    std::fill_n(VS::Field::gimmickInstances.begin(), saved_objects.size(),
                nullptr);
    VS::State::tickSpeed = 2;
    actor.instance.is_parsed = -1;
    actor.instance.base_color = {128, 128, 128, 0};
    actor.instance.action_animation_state = 4;
    actor.fade_red = 30;
  }

  ~AppearanceFixture() {
    std::copy(saved_weapons.begin(), saved_weapons.end(),
              VS::Actors::weaponModels);
    std::copy(saved_models.begin(), saved_models.end(),
              VS::Actors::actorRecords.begin());
    std::copy(saved_objects.begin(), saved_objects.end(),
              VS::Field::gimmickInstances.begin());
    LoadImage(&palette_region,
              reinterpret_cast<std::uint32_t*>(saved_cluts.data()));
    VS::State::tickSpeed = saved_speed;
  }
};

constexpr std::array<std::uint16_t, 16> kPulseColors = {
    0,      0x001F, 0x03E0, 0x7C00, 0x8000, 0xFFFF, 0x4210, 0x1234,
    0x2222, 0x3333, 0x4444, 0x5555, 0x6666, 0x7777, 0x1357, 0x2468,
};

std::uint16_t PulseColor(std::uint16_t color, int level) {
  const int red = color & 31;
  const int green = (color >> 5) & 31;
  const int blue = (color >> 10) & 31;
  const int r = std::clamp(red + (level == 16 ? 8 : -level / 2), 0, 31);
  const int g = std::min(31, green + (level == 16 ? 18 : level / 2));
  const int b = std::min(31, blue + (level == 16 ? 30 : level));
  return static_cast<std::uint16_t>((color & 0x8000) | r | (g << 5) |
                                    (b << 10));
}

template <std::size_t Count>
std::array<std::uint16_t, Count> PulseClut(int row, int offset) {
  alignas(std::uint32_t) std::array<std::uint16_t, Count> colors{};
  RECT area{static_cast<std::int16_t>(768 + offset),
            static_cast<std::int16_t>(224 + row),
            static_cast<std::int16_t>(Count), 1};
  StoreImage(&area, reinterpret_cast<std::uint32_t*>(colors.data()));
  return colors;
}

template <typename Record>
std::array<std::uint8_t, sizeof(Record)> ObjectBytes(const Record& record) {
  std::array<std::uint8_t, sizeof(Record)> bytes;
  std::memcpy(bytes.data(), &record, bytes.size());
  return bytes;
}

void CheckPulseCycle(VS::Field::GimmickInstance& object,
                     std::array<std::uint16_t, 256>& expected_row) {
  const int slot = object.slot;
  REQUIRE(VS::Actors::EnableLiveModelPalettePulse(slot, 0, 0) == 0);
  CHECK(object.palette_pulse.kind == 128);
  CHECK(object.palette_pulse.level == 0);
  CHECK(PulseClut<16>(31, slot * 16) == kPulseColors);
  VS::Actors::UpdateLiveGimmickPalettePulse(object);
  const auto offset = static_cast<std::size_t>(slot) * kPulseColors.size();
  for (std::size_t color = 0; color < kPulseColors.size(); ++color) {
    expected_row[offset + color] =
        kPulseColors[color] == 0 ? 0 : PulseColor(kPulseColors[color], 2);
  }
  CHECK(PulseClut<256>(31, 0) == expected_row);
  REQUIRE(VS::Actors::DisableLiveModelPalettePulse(slot, 0) == 0);
  CHECK(object.palette_pulse.kind == 0);
  CHECK(std::equal(kPulseColors.begin(), kPulseColors.end(),
                   object.base_palette.begin()));
}
}  // namespace

TEST_CASE("Actor disappearance changes the owning fade byte, not a legacy view",
          "[actors][appearance]") {
  AppearanceFixture fixture;
  std::array<std::uint8_t, sizeof(VS::Actors::ActorRecord)> expected;
  std::memcpy(expected.data(), &fixture.actor, expected.size());
  const auto color = offsetof(VS::Actors::ActorRecord, instance) +
                     offsetof(VS::Actors::ModelInstance, base_color);
  expected[color] = expected[color + 1] = expected[color + 2] = 124;
  expected[offsetof(VS::Actors::ActorRecord, fade_red)] = 32;
  VS::Actors::UpdateLiveActorAppearanceTransition(fixture.actor);
  std::array<std::uint8_t, sizeof(VS::Actors::ActorRecord)> actual;
  std::memcpy(actual.data(), &fixture.actor, actual.size());
  CHECK(fixture.actor.fade_red == 32);
  CHECK(actual == expected);
}

TEST_CASE("Actor appearance palettes use their owning selected rows",
          "[actors][appearance]") {
  const int state = GENERATE(2, 3, 6, 7, 9, 10, 12, 14);
  const bool full_palette = GENERATE(false, true);
  AppearanceFixture fixture;
  auto& actor = fixture.actor;
  actor.instance.action_animation_state = state;
  actor.is_8bit_texture = full_palette ? 1 : 0;
  actor.fade_green = 10;
  std::fill_n(actor.base_palette, 160, 0x1234);
  std::fill_n(actor.base_palette + 160, 160, 0x7FFF);
  std::fill_n(actor.current_palette, 160, 0xA55A);
  std::array<std::uint16_t, 160> expected;
  expected.fill(0x7FFF);
  const int count = full_palette ? 160 : 16;
  const int skip = full_palette ? 1 : 0;
  const int mode = state == 2                 ? 0
                   : state == 3 || state == 7 ? 1
                   : state == 6               ? 3
                   : state == 9               ? 2
                   : state == 10              ? 4
                   : state == 12              ? 5
                                              : 6;
  const auto expected_colors = std::span<std::uint16_t>(expected).subspan(
      static_cast<std::size_t>(skip), static_cast<std::size_t>(count - skip));
  const auto reference = std::span<const std::uint16_t>(actor.base_palette)
                             .subspan(static_cast<std::size_t>(skip),
                                      static_cast<std::size_t>(count - skip));
  const bool changed = VS::Actors::ApplyPaletteTransition(
      expected_colors, reference,
      static_cast<VS::Actors::PaletteTransition>(mode), 1);
  if (state == 3 && !changed) {
    VS::Actors::ApplyPaletteTransition(
        expected_colors, reference, VS::Actors::PaletteTransition::kWhite, 1);
  }
  VS::Actors::UpdateLiveActorAppearanceTransition(actor);
  for (int index = 0; index < 160; ++index) {
    CHECK(actor.base_palette[index] == 0x1234);
    CHECK(actor.base_palette[index + 160] == expected[index]);
    CHECK(actor.current_palette[index] == 0xA55A);
  }
}

TEST_CASE("Gimmick palette fades stay on their own typed path",
          "[actors][appearance][gimmick]") {
  STATIC_REQUIRE(
      std::tuple_size_v<decltype(VS::Field::GimmickInstance::pulsed_palette)> ==
      16);
  STATIC_REQUIRE(sizeof(VS::Field::GimmickInstance::pulsed_palette) == 32);
  AppearanceFixture fixture;
  VS::Field::GimmickInstance object{};
  object.motion_state = GENERATE(2, 3);
  std::fill_n(object.base_palette.begin(), 16, 0x1234);
  std::fill_n(object.pulsed_palette.begin(), 16, 0x7FFF);
  std::array<std::uint16_t, 16> expected;
  expected.fill(0x7FFF);
  const int speed = object.motion_state == 2 ? 2 : 1;
  const int mode = object.motion_state == 2 ? 0 : 1;
  const bool changed = VS::Actors::ApplyPaletteTransition(
      expected, object.base_palette,
      static_cast<VS::Actors::PaletteTransition>(mode), speed);
  if (object.motion_state == 3 && !changed) {
    VS::Actors::ApplyPaletteTransition(expected, object.base_palette,
                                       VS::Actors::PaletteTransition::kWhite,
                                       speed);
  }
  VS::Actors::UpdateLiveGimmickAppearanceTransition(object);
  for (int index = 0; index < 16; ++index) {
    CHECK(object.pulsed_palette[index] == expected[index]);
    CHECK(object.base_palette[index] == 0x1234);
  }
}

TEST_CASE("Gimmick targeting pulses preserve native ownership and CLUT indices",
          "[actors][appearance][gimmick][palette-pulse]") {
  const int speed = GENERATE(2, 4);
  const int phase = GENERATE(0, 1, 2, 3);
  const int prefix = GENERATE(0, 0x65);
  AppearanceFixture fixture;
  VS::State::tickSpeed = speed;
  VS::Field::GimmickInstance object{};
  object.slot = 3;
  std::fill_n(object.reserved114.begin(), sizeof object.reserved114, prefix);
  std::copy(kPulseColors.begin(), kPulseColors.end(),
            object.base_palette.begin());
  std::fill_n(object.pulsed_palette.begin(), 16, 0x5A5A);
  const std::array levels{0, 14, 16, 2};
  const std::array slow{2, 16, 14, 0};
  const std::array fast{4, 14, 12, 2};
  const std::array directions{0, 2, 2, 0};
  object.palette_pulse.kind = 128;
  object.palette_pulse.level = static_cast<std::uint8_t>(levels[phase]);
  object.palette_pulse.flags = phase >= 2 ? 3 : 1;
  VS::Field::GimmickInstance expected;
  std::memcpy(&expected, &object, sizeof object);
  const int level = speed == 4 ? fast[phase] : slow[phase];
  expected.palette_pulse.level = static_cast<std::uint8_t>(level);
  expected.palette_pulse.flags =
      static_cast<std::uint8_t>(directions[phase] | 1);
  for (std::size_t i = 0; i < kPulseColors.size(); ++i) {
    if (kPulseColors[i] != 0) {
      expected.pulsed_palette[i] = PulseColor(kPulseColors[i], level);
    }
  }
  VS::Actors::UpdateLiveGimmickPalettePulse(object);
  CHECK(ObjectBytes(object) == ObjectBytes(expected));
  CHECK(std::equal(kPulseColors.begin(), kPulseColors.end(),
                   object.base_palette.begin()));
  const auto uploaded = PulseClut<16>(31, object.slot * 16);
  CHECK(std::equal(uploaded.begin(), uploaded.end(),
                   expected.pulsed_palette.begin()));
}

TEST_CASE(
    "Actor targeting pulses retain their original small and full palettes",
    "[actors][appearance][palette-pulse]") {
  const bool full = GENERATE(false, true);
  AppearanceFixture fixture;
  auto& actor = fixture.actor;
  actor.instance.slot = 2;
  actor.is_8bit_texture = full ? 1 : 0;
  actor.instance.palette_pulse.kind = 128;
  actor.instance.palette_pulse.level = 0;
  actor.instance.palette_pulse.flags = 0;
  for (int i = 0; i < 160; ++i) {
    actor.base_palette[i] = kPulseColors[i % kPulseColors.size()];
    actor.current_palette[i] = 0x5A5A;
  }
  VS::Actors::ActorRecord expected;
  std::memcpy(&expected, &actor, sizeof actor);
  expected.instance.palette_pulse.level = 2;
  const int count = full ? 160 : 16;
  for (int i = 0; i < count; ++i) {
    if (actor.base_palette[i] != 0) {
      expected.current_palette[i] = PulseColor(actor.base_palette[i], 2);
    }
  }
  auto expected_row = PulseClut<256>(24, 0);
  std::copy_n(expected.current_palette, count, expected_row.begin());
  VS::Actors::UpdateLiveActorPalettePulse(actor);
  CHECK(ObjectBytes(actor) == ObjectBytes(expected));
  CHECK(PulseClut<256>(24, 0) == expected_row);
}

TEST_CASE(
    "Gimmick pulse cancellation and reentry retain source colors and bounds",
    "[actors][appearance][gimmick][palette-pulse]") {
  const int slot = GENERATE(0, 15);
  AppearanceFixture fixture;
  VS::Field::GimmickInstance object{};
  object.slot = static_cast<std::uint8_t>(slot);
  std::copy(kPulseColors.begin(), kPulseColors.end(),
            object.base_palette.begin());
  VS::Field::gimmickInstances[slot] = &object;
  auto expected_row = PulseClut<256>(31, 0);
  for (int entry = 0; entry < 3; ++entry) {
    CheckPulseCycle(object, expected_row);
  }
}

TEST_CASE("AI retirement follows allocation ownership after kind changes",
          "[ai][cleanup][ownership-mask]") {
  const auto kind = GENERATE(0, 1, 2, 4, 8, 0x10, 0x80, 0xFF);
  CleanupFixture fixture;
  auto* removed = fixture.AllocateState(1);
  auto* peer = fixture.AllocateState(2);
  peer->linked_actor = 2;
  fixture.AllocateRoute(*removed);
  REQUIRE(removed->native_pointer_18c != nullptr);
  REQUIRE(VS::Battle::Ai::TryEngageLiveActor(removed));
  fixture.frame.actors[2] = removed;
  fixture.frame.actors[5] = peer;
  fixture.actors[1].kind = static_cast<std::uint16_t>(kind);
  VS::Battle::Ai::FreeLiveActorAiState(&fixture.actors[1]);
  CheckRetiredAiOwnership(fixture, peer);
  fixture.actors[1].kind = 4;
  VS::Battle::Ai::FreeLiveActorAiState(&fixture.actors[1]);
  VS::Battle::Ai::FreeLiveActorAiState(&fixture.actors[2]);
  CHECK(VS::Core::Memory::GameHeap().Empty());
}

TEST_CASE(
    "Ashley retains owned state while temporary routes retire after kind "
    "changes",
    "[ai][cleanup][ownership-mask]") {
  const auto kind = GENERATE(0, 1, 4, 0x10);
  CleanupFixture fixture;
  auto* state = fixture.AllocateState(0);
  fixture.AllocateRoute(*state);
  REQUIRE(state->native_pointer_18c != nullptr);
  fixture.frame.actors[0] = state;
  fixture.actors[0].kind = static_cast<std::uint16_t>(kind);
  VS::Battle::Ai::FreeLiveActorAiState(&fixture.actors[0]);
  CHECK(VS::Battle::Ai::actorAiStates[0] == state);
  CHECK(fixture.frame.actors[0] == state);
  CHECK(state->native_pointer_18c == nullptr);
  fixture.RetireState(0);
}

TEST_CASE("Non-AI slots outside the perception mask do not retire live peers",
          "[ai][cleanup][ownership-mask]") {
  CleanupFixture fixture;
  auto* peer = fixture.AllocateState(1);
  VS::Battle::Actor preview{};
  preview.id = 20;
  VS::Battle::actors[20] = &preview;
  VS::Battle::Ai::FreeLiveActorAiState(&preview);
  CHECK(VS::Battle::Ai::actorAiStates[2] == peer);
  CHECK(VS::Battle::Ai::attributeActorMask == (1 << 2));
  VS::Battle::Ai::FreeLiveActorAiState(&fixture.actors[1]);
}

TEST_CASE("Actors past the equipment table fade without equipment",
          "[actors][appearance][equipment]") {
  const int slot = GENERATE(9, 10, 16);
  AppearanceFixture fixture;
  auto weapons = std::make_unique<std::array<VS::Actors::WeaponModel, 2>>();
  for (auto& weapon : *weapons) {
    weapon.palette_color_count = 16;
    weapon.owner_motion_state = 1;
    std::fill_n(weapon.upload_palette, 96, 0x7FFF);
    std::fill_n(weapon.working_palette, 96, 0x1234);
  }
  VS::Actors::weaponModels[18] = &(*weapons)[0];
  VS::Actors::weaponModels[19] = &(*weapons)[1];
  auto& actor = fixture.actor;
  actor.instance.slot = static_cast<std::uint8_t>(slot);
  actor.instance.action_animation_state = 2;
  std::fill_n(actor.base_palette, 320, 0x1234);
  VS::Actors::UpdateLiveActorAppearanceTransition(actor);
  for (const auto& weapon : *weapons) {
    const bool owned = slot == 9;
    CHECK((weapon.upload_palette[0] != 0x7FFF) == owned);
    CHECK((weapon.owner_motion_state == 2) == owned);
  }
}

TEST_CASE("Equipment palette counts stop at their palette storage",
          "[actors][appearance][equipment]") {
  AppearanceFixture fixture;
  auto weapon = std::make_unique<VS::Actors::WeaponModel>();
  weapon->palette_color_count = 200;
  std::fill_n(weapon->upload_palette, 96, 0x7FFF);
  std::fill_n(weapon->working_palette, 96, 0x1234);
  weapon->brightness = 0xA5;
  weapon->reserved5c1 = 0x5A;
  weapon->reserved5c2 = 0xBEEF;
  VS::Actors::weaponModels[0] = weapon.get();
  auto& actor = fixture.actor;
  actor.instance.slot = 0;
  actor.instance.action_animation_state = 2;
  std::fill_n(actor.base_palette, 320, 0x1234);
  VS::Actors::UpdateLiveActorAppearanceTransition(actor);
  CHECK(weapon->upload_palette[95] != 0x7FFF);
  CHECK(weapon->brightness == 0xA5);
  CHECK(weapon->reserved5c1 == 0x5A);
  CHECK(weapon->reserved5c2 == 0xBEEF);
}
