#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/SkeletonLive.hpp"
#include "Battle/Action.hpp"
#include "Battle/ActionCatalogLive.hpp"
#include "Battle/ActionFlow.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActionPlanning.hpp"
#include "Battle/Ai/ActorCommands.hpp"
#include "Battle/Ai/ActorCommandsLive.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/ActorStateStore.hpp"
#include "Battle/Ai/AiViews.hpp"
#include "Battle/Ai/BlockedMovementLive.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/Movement.hpp"
#include "Battle/Ai/OrbitingBoss.hpp"
#include "Battle/Ai/PlanningPrimitivesLive.hpp"
#include "Battle/Ai/PlanningWorkspaceLive.hpp"
#include "Battle/Ai/SceneStateStore.hpp"
#include "Battle/CombatActionLive.hpp"
#include "Battle/Damage.hpp"
#include "Battle/StatusEffects.hpp"
#include "Content/ModuleData.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Core/RandomLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Legacy/Psx.hpp"
#include "State/ScriptFlagsLive.hpp"
#include "TestSupport/ActionRoot.hpp"
#include "TestSupport/BattleCatalogRoot.hpp"
#include "TestSupport/RoomInstances.hpp"
#include "TestSupport/StatusRoot.hpp"

using VS::Battle::ActionRequestRecord;

namespace {
template <typename T>
auto ObjectBytes(const T& object) {
  if constexpr (std::is_trivially_copyable_v<T>) {
    return std::bit_cast<std::array<std::byte, sizeof(T)>>(object);
  } else {
    return object;
  }
}

struct VerticalMovementFixture {
  decltype(VS::Battle::actors) saved_actors = VS::Battle::actors;
  VS::Battle::Actor actor{};
  VS::Battle::Ai::ActorAiState& state = InstallState();

  VS::Battle::Ai::ActorAiState& InstallState() {
    VS::Actors::ResetLiveActorHandles();
    VS::Battle::actors.fill(nullptr);
    actor.id = 1;
    const auto identity = VS::Actors::InstallLiveActorInstance(
        1, &actor, VS::Actors::ActorShape::kEquipped);
    REQUIRE(identity != VS::Actors::SpawnedActor::kNone);
    const auto created = VS::Battle::Ai::LiveActorStateStore().Create(identity);
    if (!created) throw std::runtime_error(created.error());
    REQUIRE(VS::Actors::BindLiveActorAiState(identity, *created));
    (*created)->actor_id = 1;
    return **created;
  }
  ~VerticalMovementFixture() {
    VS::Actors::ResetLiveActorHandles();
    VS::Battle::actors = saved_actors;
  }
};

struct PlanningFixture {
  VS::test_support::BattleCatalogRoot catalogs;
  VS::Battle::Ai::FrameContext frame;
  VS::Battle::Ai::ActorAiState state{};
  VS::Battle::Ai::ActorAiState peer{};
  VS::Battle::Ai::EngagementData actor{};
  VS::Battle::ActorStats stats{};
  VS::Battle::Ai::PlanningWorkspace planning{};

  PlanningFixture() {
    frame.actors[1] = &state;
    frame.actors[3] = &peer;
    catalogs.ClearAction(42);
    catalogs.Publish();
    actor.stats = &stats;
    state.actor = &actor;
    state.stats = &stats;
    state.actor_id = 1;
    stats.current_hp = stats.max_hp = 100;
    stats.current_mp = stats.max_mp = 100;
    stats.weapon.current_pp = 100;
    stats.limbs[2].hp = 2;
    stats.limb_actions[2][1].action_id = 42;
  }

  VS::Content::ActionRule& Action(std::size_t index) {
    return catalogs.Action(index);
  }
  void SetAiFlags(std::size_t index, std::uint16_t word) {
    VS::Battle::SetActionAiFlags(
        Action(index), std::bit_cast<VS::Battle::ActionAiFlags>(word));
    catalogs.Publish();
  }
};

struct PlanningAdvanceFixture : PlanningFixture {
  decltype(VS::Battle::actors) saved_actors = VS::Battle::actors;
  std::array<std::uint32_t, 5> saved_masks{};
  VS::test_support::ScopedRoomAiState room_owner;
  VS::Battle::Ai::RoomAiState& room = room_owner.State();
  VS::Battle::Actor battle_actor{};

  static VS::Actors::SpawnedActor Register(std::size_t slot,
                                           VS::Battle::Actor& actor) {
    const auto identity = VS::Actors::InstallLiveActorInstance(
        slot, &actor, VS::Actors::ActorShape::kEquipped);
    REQUIRE(identity != VS::Actors::SpawnedActor::kNone);
    return identity;
  }

  PlanningAdvanceFixture() {
    VS::Actors::ResetLiveActorHandles();
    std::copy_n(VS::Battle::Ai::kTimedStatusFlags.begin(), saved_masks.size(),
                saved_masks.begin());
    std::fill_n(VS::Battle::Ai::kTimedStatusFlags.begin(), saved_masks.size(),
                0);
    catalogs.status.timings.poison_interval = 1;
    catalogs.status.timings.regeneration_interval = 1;
    catalogs.Publish();
    room.allows_non_spell_actions = 0;
    room.engaged_mask_bytes[0] = 0;
    room.engaged_mask_bytes[1] = 0;
    room.engaged_count = 0;
    std::fill(std::begin(VS::Battle::actors), std::end(VS::Battle::actors),
              nullptr);
    battle_actor.id = 1;
    battle_actor.stats = &stats;
    Register(0, battle_actor);
    for (auto& row : stats.limb_actions) {
      for (auto& slot : row) slot.action_id = 42;
    }
  }
  ~PlanningAdvanceFixture() {
    VS::Actors::ResetLiveActorHandles();
    std::copy(saved_actors.begin(), saved_actors.end(),
              VS::Battle::actors.begin());
    std::copy(saved_masks.begin(), saved_masks.end(),
              VS::Battle::Ai::kTimedStatusFlags.begin());
  }
};

VS::Battle::Ai::FrameContext CapturePlanningAdvanceFrame(
    const PlanningFixture& fixture) {
  auto frame = fixture.frame;
  VS::Battle::Ai::CaptureFrameRoomBinding(
      frame, VS::Battle::Ai::BattleRoomAiRuntime());
  VS::Battle::Ai::CaptureLiveFrameActorBindings(
      frame, VS::Battle::Ai::LiveActorStateStore());
  frame.planning_actors = VS::Battle::Ai::CaptureLiveFramePlanningActors();
  return frame;
}

void AdvanceAndCheckPlanningProjection(
    PlanningAdvanceFixture& fixture, VS::Battle::Ai::FrameContext& frame,
    VS::Battle::Ai::PlanningWorkspace& workspace, std::int32_t time_step,
    const VS::Battle::ActorStats& original, std::int16_t expected_hp,
    std::int16_t expected_limb_hp, bool expected_low_hp) {
  VS::Battle::Ai::AdvanceLivePlanningSimulation(frame, time_step, workspace);
  CHECK(fixture.stats == original);
  CHECK(workspace.simulated_stats_initialized[0]);
  CHECK(workspace.simulated_stats[0].hp.value == expected_hp);
  CHECK(workspace.simulated_stats[0].limbs[0].value == expected_limb_hp);
  CHECK((fixture.state.low_hp != 0) == expected_low_hp);
  CHECK(fixture.state.action_slots[0][0].usable == 1);
}

bool AllSlotsUsable(const VS::Battle::Ai::ActorAiState& state,
                    unsigned usable) {
  return std::ranges::all_of(state.action_slots, [usable](const auto& row) {
    return std::ranges::all_of(
        row, [usable](const auto& slot) { return slot.usable == usable; });
  });
}

// The deciding actor's flags after a refresh found it unrestricted.
void CheckUnrestrictedRefresh(const VS::Battle::Ai::ActorAiState& state) {
  CHECK(state.resource_status_restricted == 0);
  CHECK(state.low_mp == 0);
  CHECK(state.low_hp == 0);
  CHECK(AllSlotsUsable(state, 1));
}

void CheckSimulatedActor(const VS::Battle::Ai::PlanningWorkspace& workspace,
                         std::size_t index, unsigned actor_id,
                         std::int16_t hp) {
  CAPTURE(index);
  CHECK(workspace.simulated_stats_initialized.at(index));
  CHECK(workspace.simulated_actor_ids.at(index) == actor_id);
  CHECK(workspace.simulated_stats.at(index).hp.value == hp);
}

// The fallback list and the exclusion of actor 1's action 42 in a workspace.
void CheckFallbackList(const VS::Battle::Ai::PlanningWorkspace& workspace,
                       std::int32_t count, std::int32_t slot_mask,
                       unsigned excluded) {
  CHECK(workspace.fallback_candidate_count == count);
  CHECK(workspace.fallback_slot_mask == slot_mask);
  CHECK(workspace.exclusions[1].contains(42) == (excluded != 0));
}

// Target 3's refreshed AI flags beside its captured conditions.
void CheckRefreshedTargetRoster(
    const VS::Battle::Ai::FrameRosterInputs& roster) {
  const auto& target_ai = roster.target_ai[3];
  const auto& conditions = roster.target_conditions[3];
  if (!target_ai || !conditions) {
    FAIL("the refreshed roster must keep target 3");
    return;
  }
  CHECK(target_ai->low_mp == 1);
  CHECK(target_ai->max_spell_cost == 0);
  CHECK(target_ai->classifications[1] == 3);
  CHECK(conditions->hp == 50);
  CHECK(roster.order.count == 2);
  CHECK(roster.actor_ids[3] == 3);
}

// Lists a second actor in slot 3 after the deciding actor.
struct TwoActorAdvanceFixture : PlanningAdvanceFixture {
  VS::Battle::ActorStats second_stats = stats;
  VS::Battle::Actor second{};
  VS::Battle::Ai::EngagementData second_actor{};
  VS::Battle::Ai::ActorAiState* owned_peer = nullptr;

  TwoActorAdvanceFixture() {
    second.id = 3;
    second.stats = &second_stats;
    second_actor.stats = &second_stats;
    peer.actor = &second_actor;
    battle_actor.next = Register(3, second);
    const auto created =
        VS::Battle::Ai::LiveActorStateStore().Create(battle_actor.next);
    if (!created) throw std::runtime_error(created.error());
    owned_peer = *created;
    *owned_peer = peer;
    owned_peer->actor_id = 3;
    REQUIRE(VS::Actors::BindLiveActorAiState(battle_actor.next, owned_peer));
    frame.actors[3] = owned_peer;
  }

  const VS::Battle::Ai::ActorAiState& Peer() const {
    if (owned_peer == nullptr) {
      throw std::logic_error("Missing planning peer AI");
    }
    return *owned_peer;
  }
};

// Appends one weighted candidate per score, each with its own action.
void AppendScoredCandidates(PlanningFixture& fixture,
                            std::span<const int> scores) {
  for (std::size_t index = 0; index < scores.size(); ++index) {
    VS::Battle::Ai::ActionCandidateRecord candidate{};
    candidate.opaque0 = scores[index];
    candidate.weight = 1;
    candidate.target_id = 3;
    candidate.action = static_cast<unsigned>(40 + index);
    fixture.stats.limb_actions[index][0].action_id =
        static_cast<std::uint16_t>(candidate.action);
    VS::Battle::Ai::AppendLiveActionCandidate(&fixture.state, &candidate,
                                              fixture.planning);
    CHECK(fixture.planning.exclusions[3].contains(candidate.action));
  }
}

struct PlanningStatsFixture {
  decltype(VS::Battle::actors) saved_actors = VS::Battle::actors;
  VS::Battle::Actor first{}, second{};
  VS::Battle::ActorStats first_stats{}, second_stats{};

  PlanningStatsFixture() {
    VS::Actors::ResetLiveActorHandles();
    std::fill(std::begin(VS::Battle::actors), std::end(VS::Battle::actors),
              nullptr);
    first.id = 0;
    first.stats = &first_stats;
    second.id = 15;
    second.stats = &second_stats;
    REQUIRE(VS::Actors::InstallLiveActorInstance(
                0, &first, VS::Actors::ActorShape::kEquipped) !=
            VS::Actors::SpawnedActor::kNone);
    first.next = VS::Actors::InstallLiveActorInstance(
        15, &second, VS::Actors::ActorShape::kEquipped);
    REQUIRE(first.next != VS::Actors::SpawnedActor::kNone);
    first_stats.current_hp = 100;
    second_stats.current_hp = 50;
  }
  // The battle list as the planner captures it at the start of a frame.
  static VS::Battle::Ai::FrameContext Frame() {
    VS::Battle::Ai::FrameContext frame;
    frame.room_generation =
        VS::Battle::Ai::CaptureLiveFrameContinuation().room_generation;
    frame.planning_actors = VS::Battle::Ai::CaptureLiveFramePlanningActors();
    return frame;
  }
  ~PlanningStatsFixture() {
    VS::Actors::ResetLiveActorHandles();
    std::copy(saved_actors.begin(), saved_actors.end(),
              VS::Battle::actors.begin());
  }
};

struct SimulationResultsFixture : PlanningFixture {
  std::array<std::byte, 32768> arena{};
  VS::Core::Memory::ScopedLiveGameHeap heap{arena};
  std::array<VS::Battle::Ai::ActionTiming,
             VS::Battle::Ai::kBattleActorSlotCount>
      rows{};
  ActionRequestRecord* request = nullptr;
  ActionRequestRecord* workspace = nullptr;
  SimulationResultsFixture() {
    request = static_cast<ActionRequestRecord*>(
        VS::Core::Memory::AllocateLiveFromLowEnd(sizeof(ActionRequestRecord)));
    if (request == nullptr) throw std::bad_alloc();
    std::construct_at(request);
    workspace = request;
    workspace->action_id = 42;
    for (std::size_t index = 0; index < rows.size(); ++index) {
      rows[index].actor_id = static_cast<unsigned>(index);
      rows[index].reserved0_bit4 = 0xABCDE;
      rows[index].hp = 50;
      rows[index].max_hp = 100;
      rows[index].mp = 40;
      rows[index].max_mp = 100;
      rows[index].weapon_dp = 30;
      rows[index].weapon_max_dp = 100;
      rows[index].shield_dp = 20;
      rows[index].shield_max_dp = 100;
      rows[index].statuses = 0x80000000;
    }
  }
  ~SimulationResultsFixture() { std::destroy_at(request); }
};

struct ReadinessFixture : PlanningFixture {
  decltype(VS::Battle::actors) saved_actors = VS::Battle::actors;
  VS::test_support::ScopedRoomAiState room_owner;
  VS::Battle::Ai::RoomAiState& room = room_owner.State();
  VS::Battle::Actor hostile{};
  ReadinessFixture() {
    VS::Actors::ResetLiveActorHandles();
    std::fill_n(VS::Battle::actors.begin(), std::size(VS::Battle::actors),
                nullptr);
    room.readiness_level = 100;
    VS::Battle::Ai::CaptureFrameRoomBinding(
        frame, VS::Battle::Ai::BattleRoomAiRuntime());
    state.candidate_count = 1;
    for (std::size_t index = 0; index < std::size(state.candidates); ++index) {
      state.candidates[index].row = 2;
      state.candidates[index].column = 1;
      state.candidates[index].action = 42;
      state.candidates[index].threshold = 131;
      state.candidates[index].target_id = 3;
      state.candidates[index].weight = 17;
      state.candidate_order[index] = &state.candidates[index];
    }
  }
  void CaptureRoster() {
    frame.room_generation =
        VS::Battle::Ai::CaptureLiveFrameContinuation().room_generation;
    frame.roster = VS::Battle::Ai::CaptureLiveFrameRoster(
        frame, VS::Battle::Ai::LiveActorStateStore());
  }
  ~ReadinessFixture() {
    VS::Actors::ResetLiveActorHandles();
    std::copy(saved_actors.begin(), saved_actors.end(),
              VS::Battle::actors.begin());
  }
};

struct CandidateFrameFixture : ReadinessFixture {
  VS::Battle::Actor ally{}, enemy{};
  VS::Battle::ActorStats enemy_stats{};

  CandidateFrameFixture() {
    enemy_stats = stats;
    enemy_stats.current_hp = 50;
    enemy_stats.statuses = (1u << 12) | (1u << 6) | (1u << 11);
    ally.id = 1;
    ally.stats = &stats;
    enemy.id = 3;
    enemy.stats = &enemy_stats;
    REQUIRE(VS::Actors::InstallLiveActorInstance(
                0, &ally, VS::Actors::ActorShape::kEquipped) !=
            VS::Actors::SpawnedActor::kNone);
    ally.next = VS::Actors::InstallLiveActorInstance(
        3, &enemy, VS::Actors::ActorShape::kEquipped);
    REQUIRE(ally.next != VS::Actors::SpawnedActor::kNone);
    state.relations[1].classification = 2;
    state.relations[3].classification = 3;
    peer.max_spell_cost = 1;
    CaptureRoster();
  }

  bool HasCapturedTargetInputs() const {
    if (!frame.roster) return false;
    const auto& roster = frame.roster->inputs;
    const auto ally_condition = roster.target_conditions[1];
    const auto enemy_condition = roster.target_conditions[3];
    const auto ally_ai = roster.target_ai[1];
    const auto enemy_ai = roster.target_ai[3];
    if (roster.order.count != 2 || roster.actor_ids[0] != 1 ||
        roster.actor_ids[3] != 3 || !ally_condition || !enemy_condition ||
        !ally_ai || !enemy_ai) {
      return false;
    }
    return ally_condition->hp == 100 && enemy_condition->hp == 50 &&
           enemy_ai->max_spell_cost == 1;
  }

  bool CandidateEvaluationIgnoresLiveMutations() {
    ActionRequestRecord result{};
    auto candidate = state.candidates[0];
    if (!VS::Battle::Ai::EvaluateLiveActionCandidate(frame, &result, &state,
                                                     &candidate, 0, nullptr)) {
      return false;
    }
    const auto captured = candidate;
    enemy_stats.current_hp = 1;
    enemy_stats.statuses = 0;
    peer.max_spell_cost = 0;
    state.relations[3].classification = 1;
    auto repeated = state.candidates[0];
    return VS::Battle::Ai::EvaluateLiveActionCandidate(frame, &result, &state,
                                                       &repeated, 0, nullptr) &&
           std::bit_cast<VS::Battle::Ai::ActionCandidate::Words>(captured) ==
               std::bit_cast<VS::Battle::Ai::ActionCandidate::Words>(repeated);
  }
};

struct EnumerationFixture : ReadinessFixture {
  unsigned saved_random = VS::Core::BiosRand().State();
  VS::Battle::Actor battle_actor{};
  VS::Battle::ActorStats target_stats{};

  EnumerationFixture() {
    VS::Core::SeedBiosRand(1);
    state.candidate_count = 0;
    state.scores_special_actions = 1;
    state.point_height = -4321;
    state.relations[1].classification = 2;
    target_stats = stats;
    target_stats.limb_actions[2][1].action_id = 0;
    target_stats.limbs[2].max_hp = -7;
    actor.stats = &target_stats;
    battle_actor.id = 1;
    battle_actor.stats = &target_stats;
    REQUIRE(VS::Actors::InstallLiveActorInstance(
                0, &battle_actor, VS::Actors::ActorShape::kEquipped) !=
            VS::Actors::SpawnedActor::kNone);
    VS::Battle::actors[1] = &battle_actor;
    SetAiFlags(42, 0x150);
    auto& slot = state.action_slots[2][1];
    slot.usable = 1;
    slot.kind = 1;
    slot.radius = 0x1234;
    slot.range_squared = 0xFFFFFFFFu;
  }
  ~EnumerationFixture() { VS::Core::SeedBiosRand(saved_random); }

  // The capture the planner takes before enumerating: the room generation, the
  // actor bindings and the roster.
  void CaptureEnumerationFrame() {
    CaptureRoster();
    VS::Battle::Ai::CaptureLiveFrameActorBindings(
        frame, VS::Battle::Ai::LiveActorStateStore());
  }
};

struct DynamicEnumerationFixture : EnumerationFixture {
  explicit DynamicEnumerationFixture(std::size_t action_index = 4,
                                     std::size_t limb_index = 2,
                                     int action_id = 51) {
    const auto identity = Action(51).id;
    const auto name = Action(51).name;
    Action(51) = Action(42);
    Action(51).id = identity;
    Action(51).name = name;
    if (action_id == 256) {
      auto native = Action(42);
      native.id = "action.native-candidate";
      native.name = "Native candidate";
      if (!catalogs.actions) {
        FAIL("missing action fixture");
        return;
      }
      catalogs.actions->native_actions.push_back(std::move(native));
    }
    catalogs.Publish();
    const auto limb_count = std::max<std::size_t>(6, limb_index + 1);
    stats.ResizeBodyParts(limb_count);
    target_stats.ResizeBodyParts(limb_count);
    stats.limbs[limb_index].hp = target_stats.limbs[limb_index].hp = 2;
    for (auto& row : stats.limb_actions) {
      for (auto& slot : row) slot.action_id = 0;
    }
    for (auto& row : target_stats.limb_actions) {
      for (auto& slot : row) slot.action_id = 0;
    }
    std::vector<std::vector<VS::Actors::ActorLimbAction>> actions(limb_count);
    actions[limb_index].resize(action_index + 1);
    actions[limb_index][action_index] = {
        .action_id = action_id, .index = action_index, .effect_model = 3};
    REQUIRE(VS::Actors::SetLiveActorLimbActions(
        VS::Actors::LiveActorIdentity(&battle_actor), actions));
    REQUIRE(VS::Actors::SetLiveActorLimbActionMetadata(
        &battle_actor, limb_index, action_index,
        {.usable = true,
         .kind = 1,
         .fallback_eligible = true,
         .radius = 12,
         .range_squared = 144}));
    CaptureEnumerationFrame();
    frame.planning_actors = VS::Battle::Ai::CaptureLiveFramePlanningActors();
  }

  void Enumerate() {
    VS::Battle::Ai::EnumerateLiveActionCandidates(frame, &state, -1, planning);
    REQUIRE(state.candidate_count == 1);
  }
};

struct ActorPlanFixture : EnumerationFixture {
  int saved_progress = VS::State::LiveScriptFlag(0xA6);
  VS::Battle::Ai::SceneStateStore scene;
  ActorPlanFixture() {
    state.action_slots[2][1].usable = 0;
    for (auto& target : planning.exclusions) target = {0, 42, 43};
    // The inputs the planning room captures before building a plan.
    VS::Battle::Ai::CaptureLiveFrameActorBindings(
        frame, VS::Battle::Ai::LiveActorStateStore());
    frame.planning_actors = VS::Battle::Ai::CaptureLiveFramePlanningActors();
    VS::Battle::Ai::CaptureFrameArenaInputs(frame, scene);
  }
  ~ActorPlanFixture() { VS::State::SetLiveScriptFlag(0xA6, saved_progress); }
};

struct TargetMemoryFixture {
  VS::Battle::Ai::ActorAiState state{};
  VS::Battle::Ai::ActionCandidateRecord best{};
  VS::Battle::Ai::ActionCandidateRecord alternate{};
  VS::Battle::Ai::FrameContext frame{};

  explicit TargetMemoryFixture(unsigned target) {
    best.target_id = target;
    alternate.target_id = (target + 1) & 15;
    state.candidate_count = 2;
    state.candidate_order[0] = &best;
    state.candidate_order[1] = &alternate;
    state.previous_tile = 0x12345678;
    std::memset(state.reserved_3c.data(), 0xA5, sizeof(state.reserved_3c));
    VS::Battle::Ai::FrameModelInputs model{};
    model.current_tile = {.x = 0xD4, .layer = 0xC3, .z = 0xB2, .spare = 0xA1};
    frame.models.at(target) = model;
    frame.models.at(alternate.target_id) = VS::Battle::Ai::FrameModelInputs{};
  }

  void Remember() { VS::Battle::Ai::RememberLiveAiActionTarget(frame, &state); }

  auto Bytes() const {
    std::array<std::byte, sizeof(state)> bytes{};
    std::memcpy(bytes.data(), &state, bytes.size());
    return bytes;
  }
};

// A completed action 42 by performer 2, whose plan ranks the matching limb
// slot (row 3, column 1) against target 5.
struct CompletedPlanFixture {
  decltype(VS::Battle::actors) saved_actors = VS::Battle::actors;
  decltype(VS::Field::gimmickInstances) saved_objects =
      VS::Field::gimmickInstances;
  decltype(VS::Actors::actorRecords) saved_models = VS::Actors::actorRecords;
  VS::Battle::Actor actor{};
  VS::Battle::Ai::ActorAiState& state = InstallState();
  VS::Battle::Ai::ActionCandidateRecord first{};
  VS::Battle::Ai::ActionCandidateRecord second{};
  VS::Actors::ActorRecord model{};
  VS::Field::GimmickInstance object{};
  ActionRequestRecord request{};

  static constexpr int kRememberedTile = 5 << 24;
  static constexpr int kUntouchedTile = 0x12345678;

  VS::Battle::Ai::ActorAiState& InstallState() {
    VS::Actors::ResetLiveActorHandles();
    VS::Battle::actors.fill(nullptr);
    actor.id = 2;
    const auto identity = VS::Actors::InstallLiveActorInstance(
        2, &actor, VS::Actors::ActorShape::kEquipped);
    REQUIRE(identity != VS::Actors::SpawnedActor::kNone);
    const auto created = VS::Battle::Ai::LiveActorStateStore().Create(identity);
    if (!created) throw std::runtime_error(created.error());
    REQUIRE(VS::Actors::BindLiveActorAiState(identity, *created));
    (*created)->actor_id = 2;
    return **created;
  }

  CompletedPlanFixture() {
    std::fill_n(VS::Field::gimmickInstances.begin(), 16, nullptr);
    state.actor = reinterpret_cast<VS::Battle::Ai::EngagementData*>(&actor);
    state.previous_tile = kUntouchedTile;
    actor.command_opcode = 24;
    actor.command_arg0 = (1 << 16) | 3;
    first.row = 3;
    first.column = 1;
    first.action = 42;
    first.target_id = 5;
    second = first;
    second.action = 43;
    second.target_id = 6;
    state.candidate_count = 2;
    state.candidate_order[0] = &first;
    state.candidate_order[1] = &second;
    VS::Actors::actorRecords[5] = &model;
    request.action_id = 42;
    request.primary_target.target.target_actor = 2;
    request.target_count = 1;
    request.targets[0].target.target_actor = 4;
    VS::Field::gimmickInstances[4] = &object;
  }

  ~CompletedPlanFixture() {
    VS::Actors::ResetLiveActorHandles();
    VS::Battle::actors = saved_actors;
    std::copy(saved_objects.begin(), saved_objects.end(),
              VS::Field::gimmickInstances.begin());
    std::copy(saved_models.begin(), saved_models.end(),
              VS::Actors::actorRecords.begin());
  }

  void Reconcile() {
    VS::Battle::Ai::ReconcileCompletedActionPlanEntry(&request);
  }

  auto Bytes() const {
    std::array<std::byte, sizeof(state)> bytes{};
    std::memcpy(bytes.data(), &state, bytes.size());
    return bytes;
  }
};
}  // namespace

TEST_CASE(
    "AI remembers the first ranked target with the original tile and lifetime",
    "[ai][planning][target-memory]") {
  const unsigned target = GENERATE(0u, 1u, 15u);
  const unsigned tile = GENERATE(0xF4ABCDEFu, 0xFFFFFFFFu, 0x00430201u);
  TargetMemoryFixture fixture(target);
  fixture.state.tile.word = tile;
  auto expected = fixture.Bytes();
  const unsigned origin = (target << 24) | (tile & 0xFFFFFFu);
  const unsigned destination = 0xA1B2C3D4u;
  const std::uint16_t frames = 900;
  std::memcpy(
      expected.data() + offsetof(VS::Battle::Ai::ActorAiState, previous_tile),
      &origin, sizeof(origin));
  auto* memory =
      expected.data() + offsetof(VS::Battle::Ai::ActorAiState, reserved_3c);
  std::memcpy(memory, &destination, sizeof(destination));
  std::memcpy(memory + sizeof(destination), &frames, sizeof(frames));
  fixture.Remember();
  CHECK(fixture.Bytes() == expected);
}

TEST_CASE(
    "Native planning stats restore only original fields and end the capture",
    "[ai][planning][stats-lifecycle-live]") {
  PlanningStatsFixture fixture;
  fixture.first_stats.ResizeBodyParts(7);
  fixture.first_stats.limbs.back().hp = 1234;
  fixture.first_stats.limbs.back().display_name = "additional part";
  auto expected = fixture.first_stats;
  const auto frame = PlanningStatsFixture::Frame();
  std::optional<VS::Battle::Ai::PlanningStatsSnapshot> snapshot;
  REQUIRE(VS::Battle::Ai::SnapshotLivePlanningActorStats(frame, snapshot));
  REQUIRE(snapshot.has_value());
  fixture.first_stats.current_hp = 1;
  fixture.first_stats.limbs.back().hp = 0;
  fixture.first_stats.limbs.back().display_name.clear();
  fixture.first_stats.weapon.current_dp = 75;
  fixture.first_stats.risk = 75;
  expected.weapon.current_dp = 75;
  expected.risk = 75;
  fixture.second_stats.current_hp = 1;
  VS::Battle::Ai::RestoreLivePlanningActorStats(frame, snapshot);
  CHECK(fixture.first_stats == expected);
  CHECK(fixture.second_stats.current_hp == 50);
  CHECK_FALSE(snapshot.has_value());
}

TEST_CASE(
    "Native fallback selection refreshes all slots and preserves packed fields",
    "[ai][planning][fallback-selection-live]") {
  const bool ignores_sight = GENERATE(false, true);
  PlanningFixture fixture;
  using Words = VS::Battle::Ai::ActionCandidate::Words;
  fixture.state.current_choice =
      std::bit_cast<VS::Battle::Ai::ActionCandidateRecord>(
          Words{0xDEADBEEF, 0xFFFFFFFF, 0xABCDEF01, 0xFFFFFFFF, 0xFFFFFFFF});
  {
    auto flags = VS::Battle::ActionAiFlagsOf(fixture.Action(42));
    flags.ignores_sight = ignores_sight ? 1u : 0u;
    VS::Battle::SetActionAiFlags(fixture.Action(42), flags);
    fixture.catalogs.Publish();
  }
  for (int row = 0; row < 6; ++row) {
    fixture.stats.limbs[row].hp = 2;
    for (int column = 0; column < 4; ++column) {
      fixture.stats.limb_actions[row][column].action_id = 42;
      fixture.state.action_slots[row][column].special = 1;
      fixture.state.action_slots[row][column].range_squared =
          static_cast<unsigned>(row * 4 + column + 1);
    }
  }
  auto expected = fixture.state.current_choice;
  expected.row = 5;
  expected.column = 3;
  expected.action = 42;
  expected.distance_squared = 24;
  expected.weight = 128;
  expected.options.opaque0_bit0 = 0;
  expected.options.opaque0_bit1 = 0;
  expected.options.opaque0_bit2 = ignores_sight ? 1u : 0u;
  expected.options.opaque0_bit3 = 0;
  VS::Battle::Ai::SelectLiveFallbackAction(&fixture.state);
  CHECK(std::memcmp(&fixture.state.current_choice, &expected,
                    sizeof(expected)) == 0);
  for (const auto& row : fixture.state.action_slots) {
    for (const auto& slot : row) CHECK(slot.usable == 1);
  }
}

TEST_CASE(
    "Native fallback selection clears only the action when no slot qualifies",
    "[ai][planning][fallback-selection-live]") {
  PlanningFixture fixture;
  using Words = VS::Battle::Ai::ActionCandidate::Words;
  fixture.state.current_choice =
      std::bit_cast<VS::Battle::Ai::ActionCandidateRecord>(
          Words{0xDEADBEEF, 0xFFFFFFFF, 0xABCDEF01, 0xFFFFFFFF, 0xFFFFFFFF});
  for (auto& row : fixture.state.action_slots) {
    for (auto& slot : row) slot.usable = 1;
  }
  for (auto& row : fixture.stats.limb_actions) {
    for (auto& slot : row) slot.action_id = 42;
  }
  auto expected = fixture.state.current_choice;
  expected.action = 0;
  VS::Battle::Ai::SelectLiveFallbackAction(&fixture.state);
  CHECK(std::memcmp(&fixture.state.current_choice, &expected,
                    sizeof(expected)) == 0);
  for (int row = 0; row < 6; ++row) {
    for (int column = 0; column < 4; ++column) {
      CHECK(fixture.state.action_slots[row][column].usable ==
            static_cast<unsigned>(row == 2));
    }
  }
}

TEST_CASE(
    "Native fallback selection keeps selection and usability stats distinct",
    "[ai][planning][fallback-selection-live]") {
  PlanningFixture fixture;
  VS::Battle::ActorStats selection_stats = fixture.stats;
  fixture.state.stats = &selection_stats;
  selection_stats.limb_actions[2][1].action_id = 0;
  fixture.state.action_slots[2][1].special = 1;
  fixture.state.action_slots[2][1].range_squared = 9;
  VS::Battle::Ai::SelectLiveFallbackAction(&fixture.state);
  CHECK(fixture.state.current_choice.action == 0);
  CHECK(fixture.state.current_choice.row == 2);
  CHECK(fixture.state.current_choice.column == 1);
  CHECK(fixture.state.current_choice.distance_squared == 9);
  CHECK(fixture.state.current_choice.weight == 128);
  CHECK(fixture.state.current_choice.options.opaque0_bit2 ==
        VS::Battle::ActionAiFlagsOf(fixture.Action(0)).ignores_sight);
  CHECK(fixture.state.action_slots[2][1].usable == 1);
}

TEST_CASE(
    "Native fallback usability reads actor stats rather than selection stats",
    "[ai][planning][fallback-selection-live]") {
  PlanningFixture fixture;
  VS::Battle::ActorStats selection_stats = fixture.stats;
  fixture.state.stats = &selection_stats;
  fixture.stats.limbs[2].hp = 1;
  fixture.state.action_slots[2][1].special = 1;
  fixture.state.action_slots[2][1].range_squared = 11;
  fixture.state.current_choice.action = 42;
  fixture.state.current_choice.distance_squared = 9;
  VS::Battle::Ai::SelectLiveFallbackAction(&fixture.state);
  CHECK(fixture.state.current_choice.action == 0);
  CHECK(fixture.state.current_choice.distance_squared == 9);
  CHECK(fixture.state.action_slots[2][1].usable == 0);
}

TEST_CASE(
    "Native planning simulation projects the original stat fields without "
    "writing actors",
    "[ai][planning][simulation-advance-live]") {
  PlanningAdvanceFixture fixture;
  fixture.room.readiness_level = 2880;
  fixture.stats.statuses = 0x11;
  VS::Battle::Ai::kTimedStatusFlags[0] = 1;
  for (auto& limb : fixture.stats.limbs) {
    limb.hp = 0;
    limb.max_hp = 10;
  }
  fixture.state.resource_status_restricted = 1;
  fixture.state.low_mp = fixture.state.low_hp = 1;
  const auto original = fixture.stats;
  auto frame = CapturePlanningAdvanceFrame(fixture);
  VS::Battle::Ai::PlanningWorkspace workspace;
  VS::Battle::Ai::AdvanceLivePlanningSimulation(frame, 1, workspace);
  CHECK(fixture.room.readiness_level == 2881);
  CHECK(fixture.stats == original);
  REQUIRE(workspace.simulated_stats_initialized[0]);
  const auto& projected = workspace.simulated_stats[0];
  CHECK(projected.statuses == 0);
  CHECK(projected.hp.value == original.current_hp);
  CHECK(projected.mp.value == original.current_mp);
  CHECK(std::ranges::all_of(projected.limbs,
                            [](const auto& limb) { return limb.value == 2; }));
  CheckUnrestrictedRefresh(fixture.state);
}

TEST_CASE("Captured planning actor resolution rejects retired identities",
          "[ai][planning][simulation-advance-live]") {
  PlanningAdvanceFixture fixture;
  const auto frame = CapturePlanningAdvanceFrame(fixture);
  if (!frame.planning_actors || frame.planning_actors->count != 1) {
    FAIL("the fixture must capture its planning actor");
    return;
  }
  const auto& captured = frame.planning_actors->entries[0];
  const auto* resolved =
      VS::Battle::Ai::ResolveLiveFramePlanningActor(captured);
  if (resolved == nullptr) {
    FAIL("the current captured actor must resolve");
    return;
  }
  CHECK(resolved == &fixture.battle_actor);
  CHECK(resolved->stats == &fixture.stats);
  VS::Actors::ResetLiveActorHandles();
  CHECK(VS::Battle::Ai::ResolveLiveFramePlanningActor(captured) == nullptr);
}

TEST_CASE("Explicit planning simulation projects stats per workspace",
          "[ai][planning][simulation-advance-live]") {
  PlanningAdvanceFixture fixture;
  fixture.room.readiness_level = 2880;
  fixture.stats.current_hp = 0;
  fixture.stats.statuses = 1;
  VS::Battle::Ai::kTimedStatusFlags[0] = 1;
  for (auto& limb : fixture.stats.limbs) {
    limb.hp = 0;
    limb.max_hp = 10;
  }
  const auto original = fixture.stats;
  auto frame = CapturePlanningAdvanceFrame(fixture);
  VS::Battle::Ai::PlanningWorkspace first;
  VS::Battle::Ai::PlanningWorkspace second;

  AdvanceAndCheckPlanningProjection(fixture, frame, first, 12480, original, 51,
                                    2, false);
  CHECK(first.simulated_stats[0].statuses == 0);

  AdvanceAndCheckPlanningProjection(fixture, frame, second, 1, original, 0, 2,
                                    true);

  AdvanceAndCheckPlanningProjection(fixture, frame, first, 1, original, 51, 4,
                                    false);
  CHECK(first.simulated_stats[0].statuses == 0);
  CHECK(second.simulated_stats[0].limbs[0].value == 2);
  CHECK(second.simulated_stats[0].hp.value == 0);
}

TEST_CASE(
    "Native planning simulation projects the captured battle actor's stats",
    "[ai][planning][simulation-advance-live]") {
  PlanningAdvanceFixture fixture;
  VS::Battle::ActorStats captured = fixture.stats;
  captured.current_hp = 0;
  fixture.battle_actor.stats = &captured;
  fixture.state.stats = nullptr;
  const auto captured_before = captured;
  const auto state_before = fixture.stats;
  auto frame = CapturePlanningAdvanceFrame(fixture);
  VS::Battle::Ai::PlanningWorkspace workspace;
  VS::Battle::Ai::AdvanceLivePlanningSimulation(frame, 480, workspace);
  REQUIRE(workspace.simulated_stats_initialized[0]);
  CHECK(workspace.simulated_stats[0].hp.value == 1);
  CHECK(captured == captured_before);
  CHECK(fixture.stats == state_before);
  CHECK(fixture.state.low_hp == 1);
}

TEST_CASE("Native planning simulation advances an empty actor list",
          "[ai][planning][simulation-advance-live]") {
  PlanningAdvanceFixture fixture;
  VS::Battle::actors[0] = nullptr;
  fixture.room.readiness_level = 65535;
  auto frame = CapturePlanningAdvanceFrame(fixture);
  VS::Battle::Ai::PlanningWorkspace workspace;
  VS::Battle::Ai::AdvanceLivePlanningSimulation(frame, 1, workspace);
  CHECK(fixture.room.readiness_level == 0);
  CHECK_FALSE(workspace.simulated_stats_initialized[0]);
}

TEST_CASE("Native planning simulation refreshes each actor by its own slot",
          "[ai][planning][simulation-advance-live]") {
  TwoActorAdvanceFixture fixture;
  fixture.stats.current_hp = 0;
  for (auto& limb : fixture.stats.limbs) limb.hp = 0;
  for (auto& limb : fixture.second_stats.limbs) limb.hp = 2;
  auto frame = CapturePlanningAdvanceFrame(fixture);
  VS::Battle::Ai::PlanningWorkspace workspace;
  VS::Battle::Ai::AdvanceLivePlanningSimulation(frame, 480, workspace);
  CheckSimulatedActor(workspace, 0, 1, 1);
  CheckSimulatedActor(workspace, 1, 3, 100);
  CHECK(fixture.stats.current_hp == 0);
  CHECK(fixture.second_stats.current_hp == 100);
  CHECK(fixture.state.low_hp == 1);
  CHECK(fixture.Peer().low_hp == 0);
  CHECK(AllSlotsUsable(fixture.state, 0));
  CHECK(AllSlotsUsable(fixture.Peer(), 1));
}

TEST_CASE("Retired planner bridges no longer resolve module addresses",
          "[ai][planning][issue-57]") {
  const auto symbols = VS::Content::ModuleSymbols();
  constexpr std::array<unsigned, 14> kRetired{
      0x800DC888, 0x800DCAA0, 0x800DCBD8, 0x800DCC94, 0x800DD918,
      0x800DE030, 0x800DE3E4, 0x800F58E8, 0x800F58EC, 0x800F58F0,
      0x800F58F4, 0x800F58F8, 0x800F5900, 0x800F5904};
  for (const unsigned address : kRetired) {
    CAPTURE(address);
    CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                            address) == nullptr);
  }
}

TEST_CASE("Fallback selection retains its original module address",
          "[ai][planning][fallback-selection-live]") {
  const auto symbols = VS::Content::ModuleSymbols();
  CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                          0x800DD604) ==
        reinterpret_cast<const void*>(
            &VS::Battle::Ai::SelectFallbackActionEntry));
}

TEST_CASE(
    "Native planning stats refuse reentry and allow a fresh capture after "
    "release",
    "[ai][planning][stats-lifecycle-live]") {
  PlanningStatsFixture fixture;
  const auto frame = PlanningStatsFixture::Frame();
  std::optional<VS::Battle::Ai::PlanningStatsSnapshot> snapshot;
  REQUIRE(VS::Battle::Ai::SnapshotLivePlanningActorStats(frame, snapshot));
  fixture.first_stats.current_hp = 7;
  CHECK_FALSE(VS::Battle::Ai::SnapshotLivePlanningActorStats(frame, snapshot));
  REQUIRE(snapshot.has_value());
  VS::Battle::Ai::RestoreLivePlanningActorStats(frame, snapshot);
  CHECK(fixture.first_stats.current_hp == 100);
  fixture.first_stats.current_hp = 80;
  REQUIRE(VS::Battle::Ai::SnapshotLivePlanningActorStats(frame, snapshot));
  fixture.first_stats.current_hp = 3;
  VS::Battle::Ai::RestoreLivePlanningActorStats(frame, snapshot);
  CHECK(fixture.first_stats.current_hp == 80);
  CHECK_FALSE(snapshot.has_value());
}

TEST_CASE("Native planning stats keep separate snapshots independent",
          "[ai][planning][stats-lifecycle-live][issue-57]") {
  PlanningStatsFixture fixture;
  const auto frame = PlanningStatsFixture::Frame();
  std::optional<VS::Battle::Ai::PlanningStatsSnapshot> first;
  std::optional<VS::Battle::Ai::PlanningStatsSnapshot> second;
  REQUIRE(VS::Battle::Ai::SnapshotLivePlanningActorStats(frame, first));
  fixture.first_stats.current_hp = 60;
  REQUIRE(VS::Battle::Ai::SnapshotLivePlanningActorStats(frame, second));
  fixture.first_stats.current_hp = 5;
  VS::Battle::Ai::RestoreLivePlanningActorStats(frame, second);
  CHECK(fixture.first_stats.current_hp == 60);
  CHECK_FALSE(second.has_value());
  REQUIRE(first.has_value());
  VS::Battle::Ai::RestoreLivePlanningActorStats(frame, first);
  CHECK(fixture.first_stats.current_hp == 100);
  CHECK_FALSE(first.has_value());
}

TEST_CASE("Native planning stats skip a member retired since the capture",
          "[ai][planning][stats-lifecycle-live][issue-57]") {
  PlanningStatsFixture fixture;
  const auto frame = PlanningStatsFixture::Frame();
  std::optional<VS::Battle::Ai::PlanningStatsSnapshot> snapshot;
  REQUIRE(VS::Battle::Ai::SnapshotLivePlanningActorStats(frame, snapshot));
  fixture.first_stats.current_hp = fixture.second_stats.current_hp = 1;
  VS::Actors::InvalidateLiveActorHandle(15, &fixture.second);
  VS::Battle::Ai::RestoreLivePlanningActorStats(frame, snapshot);
  CHECK(fixture.first_stats.current_hp == 100);
  CHECK(fixture.second_stats.current_hp == 1);
  CHECK_FALSE(snapshot.has_value());
  CHECK_FALSE(VS::Battle::Ai::SnapshotLivePlanningActorStats(frame, snapshot));
  CHECK_FALSE(snapshot.has_value());
}

TEST_CASE("Native planning stats capture an empty battle list",
          "[ai][planning][stats-lifecycle-live]") {
  PlanningStatsFixture fixture;
  VS::Battle::actors[0] = nullptr;
  const auto frame = PlanningStatsFixture::Frame();
  REQUIRE(frame.planning_actors.has_value());
  CHECK(frame.planning_actors->count == 0);
  std::optional<VS::Battle::Ai::PlanningStatsSnapshot> snapshot;
  REQUIRE(VS::Battle::Ai::SnapshotLivePlanningActorStats(frame, snapshot));
  VS::Battle::Ai::RestoreLivePlanningActorStats(frame, snapshot);
  CHECK_FALSE(snapshot.has_value());
}

TEST_CASE("Native planning stats refuse invalid and freed actor rows",
          "[ai][planning][stats-lifecycle-live]") {
  const int failure = GENERATE(0, 1, 2, 3, 4);
  PlanningStatsFixture fixture;
  std::vector<std::byte> arena(0x4000);
  std::optional<VS::Core::Memory::ScopedLiveGameHeap> heap;
  if (failure == 0) fixture.second.id = 16;
  if (failure == 1) fixture.second.stats = nullptr;
  if (failure == 2) {
    fixture.second.next = VS::Actors::LiveActorIdentity(&fixture.first);
  }
  if (failure == 3) {
    heap.emplace(arena);
    void* freed = VS::Core::Memory::AllocateLiveFromHighEnd(
        sizeof(VS::Battle::ActorStats));
    REQUIRE(freed != nullptr);
    VS::Core::Memory::FreeLiveFromHighEnd(freed);
    fixture.second.stats = static_cast<VS::Battle::ActorStats*>(freed);
  }
  if (failure == 4) fixture.second.id = -1;
  std::optional<VS::Battle::Ai::PlanningStatsSnapshot> snapshot;
  CHECK_FALSE(VS::Battle::Ai::SnapshotLivePlanningActorStats(
      PlanningStatsFixture::Frame(), snapshot));
  CHECK_FALSE(snapshot.has_value());
  CHECK(fixture.first_stats.current_hp == 100);
  fixture.second.id = 15;
  fixture.second.stats = &fixture.second_stats;
  fixture.second.next = VS::Actors::SpawnedActor::kNone;
  const auto frame = PlanningStatsFixture::Frame();
  REQUIRE(VS::Battle::Ai::SnapshotLivePlanningActorStats(frame, snapshot));
  VS::Battle::Ai::RestoreLivePlanningActorStats(frame, snapshot);
}

TEST_CASE(
    "Native candidate hit weighting decodes the complete ordered result tail",
    "[ai][planning][candidate-evaluation-live]") {
  SimulationResultsFixture fixture;
  VS::Battle::Ai::ActionCandidateRecord candidate{};
  candidate.target_id = 3;
  candidate.action = 42;
  candidate.threshold = 54321;
  candidate.opaque0 = -123456;
  fixture.workspace->target_count = 4;
  fixture.workspace->targets[0].target.target_actor = 3;
  fixture.workspace->targets[0].targets_position = 1;
  fixture.workspace->targets[0].target.hit_threshold = 128;
  fixture.workspace->targets[1].target.target_actor = 2;
  fixture.workspace->targets[1].target.hit_threshold = 128;
  fixture.workspace->targets[2].target.target_actor = 3;
  fixture.workspace->targets[3].target.target_actor = 3;
  fixture.workspace->targets[3].target.hit_threshold = 99;
  for (unsigned threshold = 0; threshold < 256; ++threshold) {
    fixture.workspace->targets[2].target.hit_threshold =
        static_cast<unsigned char>(threshold);
    auto expected = candidate;
    expected.weight = (threshold + threshold / 4 + threshold / 32) & 255;
    REQUIRE(VS::Battle::Ai::UpdateLiveCandidateHitWeight(fixture.request,
                                                         &candidate));
    CHECK(std::bit_cast<VS::Battle::Ai::ActionCandidate::Words>(candidate) ==
          std::bit_cast<VS::Battle::Ai::ActionCandidate::Words>(expected));
  }
  fixture.workspace->target_count = 0;
  REQUIRE(VS::Battle::Ai::UpdateLiveCandidateHitWeight(fixture.request,
                                                       &candidate));
  CHECK(candidate.weight == 0);
}

TEST_CASE(
    "Native candidate hit weighting refuses unreadable or oversized tails",
    "[ai][planning][candidate-evaluation-live]") {
  SimulationResultsFixture fixture;
  VS::Battle::Ai::ActionCandidateRecord candidate{};
  candidate.weight = 99;
  const auto before =
      std::bit_cast<VS::Battle::Ai::ActionCandidate::Words>(candidate);
  CHECK_FALSE(
      VS::Battle::Ai::UpdateLiveCandidateHitWeight(fixture.request, nullptr));
  fixture.workspace->target_count = 256;
  CHECK_FALSE(VS::Battle::Ai::UpdateLiveCandidateHitWeight(fixture.request,
                                                           &candidate));
  auto* short_workspace =
      VS::Core::Memory::AllocateLiveFromLowEnd(sizeof(VS::Battle::HitResult));
  REQUIRE(short_workspace != nullptr);
  CHECK_FALSE(VS::Battle::Ai::UpdateLiveCandidateHitWeight(
      reinterpret_cast<ActionRequestRecord*>(short_workspace), &candidate));
  CHECK_FALSE(
      VS::Battle::Ai::UpdateLiveCandidateHitWeight(nullptr, &candidate));
  CHECK(std::bit_cast<VS::Battle::Ai::ActionCandidate::Words>(candidate) ==
        before);
}

TEST_CASE(
    "Native candidate evaluation owns its snapshot and preserves packed fields",
    "[ai][planning][candidate-evaluation-live]") {
  ReadinessFixture fixture;
  VS::Battle::Actor ally{};
  VS::Battle::Actor enemy{};
  VS::Battle::ActorStats enemy_stats = fixture.stats;
  enemy_stats.current_hp = 50;
  ally.id = 1;
  ally.stats = &fixture.stats;
  enemy.id = 3;
  enemy.stats = &enemy_stats;
  REQUIRE(VS::Actors::InstallLiveActorInstance(
              0, &ally, VS::Actors::ActorShape::kEquipped) !=
          VS::Actors::SpawnedActor::kNone);
  ally.next = VS::Actors::InstallLiveActorInstance(
      3, &enemy, VS::Actors::ActorShape::kEquipped);
  REQUIRE(ally.next != VS::Actors::SpawnedActor::kNone);
  fixture.state.relations[1].classification = 2;
  fixture.state.relations[3].classification = 3;
  fixture.CaptureRoster();
  VS::Battle::Ai::ActionCandidateRecord candidate = fixture.state.candidates[0];
  auto expected = candidate;
  expected.opaque0 = 256 * 128 + 128;
  expected.weight = 128;
  ActionRequestRecord result{};
  REQUIRE(VS::Battle::Ai::EvaluateLiveActionCandidate(
      fixture.frame, &result, &fixture.state, &candidate, 0, nullptr));
  CHECK(std::bit_cast<VS::Battle::Ai::ActionCandidate::Words>(candidate) ==
        std::bit_cast<VS::Battle::Ai::ActionCandidate::Words>(expected));
  fixture.state.scores_special_actions = 1;
  {
    auto flags = VS::Battle::ActionAiFlagsOf(fixture.Action(42));
    flags.special_mode_action = 1;
    VS::Battle::SetActionAiFlags(fixture.Action(42), flags);
    fixture.catalogs.Publish();
  }
  REQUIRE(VS::Battle::Ai::EvaluateLiveActionCandidate(
      fixture.frame, &result, &fixture.state, &candidate, 3,
      &VS::Battle::RequireLiveActionRule(42)));
  CHECK(candidate.opaque0 == 257 * 128 + 40);
  CHECK(candidate.weight == 40);
}

TEST_CASE("Candidate evaluation uses the captured actor conditions",
          "[ai][planning][candidate-evaluation-live]") {
  CandidateFrameFixture fixture;
  REQUIRE(fixture.HasCapturedTargetInputs());
  CHECK(fixture.CandidateEvaluationIgnoresLiveMutations());
}

namespace {
// Lists actor 3 in frames whose model snapshots differ from its live model.
struct CapturedTargetModelFixture {
  decltype(VS::Actors::actorRecords) saved_models = VS::Actors::actorRecords;
  decltype(VS::Battle::actors) saved_actors = VS::Battle::actors;
  VS::Actors::ActorRecord live_target{};
  VS::Battle::Actor captured_actor{};
  VS::Battle::Actor replacement_actor{};
  VS::Battle::ActorStats stats{};
  VS::Battle::Ai::FramePlanningActors planning{};

  CapturedTargetModelFixture() {
    VS::Actors::actorRecords.fill(nullptr);
    std::fill(std::begin(VS::Battle::actors), std::end(VS::Battle::actors),
              nullptr);
    live_target.instance.position.vx = 90;
    live_target.instance.position.vy = 91;
    live_target.instance.position.vz = 92;
    VS::Actors::actorRecords[3] = &live_target;
    captured_actor.id = replacement_actor.id = 3;
    captured_actor.stats = replacement_actor.stats = &stats;
    VS::Battle::actors[3] = &captured_actor;
    planning.entries[0] = {
        .binding = {.actor = &captured_actor},
        .actor_id = 3,
        .skeleton = VS::Actors::SkeletonSnapshot::CaptureLive(3)};
    planning.count = 1;
  }
  ~CapturedTargetModelFixture() {
    VS::Actors::actorRecords = saved_models;
    VS::Battle::actors = saved_actors;
  }

  [[nodiscard]] VS::Battle::Ai::FrameContext Frame(
      VS::Actors::MotionVector position) const {
    VS::Battle::Ai::FrameContext frame;
    frame.room_generation =
        VS::Battle::Ai::CaptureLiveFrameContinuation().room_generation;
    frame.planning_actors = planning;
    VS::Battle::Ai::FrameModelInputs snapshot{};
    snapshot.position = position;
    frame.models[3] = snapshot;
    return frame;
  }
};
}  // namespace

TEST_CASE("Aimed candidate target positions come from the captured frame model",
          "[ai][planning][candidate-evaluation-live]") {
  CapturedTargetModelFixture fixture;
  auto frame = fixture.Frame({.x = 10, .y = 20, .z = 30});
  const auto second_frame = fixture.Frame({.x = 40, .y = 50, .z = 60});
  CHECK((VS::Battle::Ai::CaptureLiveCandidateTargetPosition(frame, 3) ==
         VS::Battle::TargetPoint{10, 20, 30, 0}));
  CHECK((VS::Battle::Ai::CaptureLiveCandidateTargetPosition(second_frame, 3) ==
         VS::Battle::TargetPoint{40, 50, 60, 0}));
  CHECK((VS::Battle::Ai::CaptureLiveCandidateTargetPosition(frame, 3) ==
         VS::Battle::TargetPoint{10, 20, 30, 0}));
  VS::Battle::actors[3] = &fixture.replacement_actor;
  CHECK_FALSE(VS::Battle::Ai::CaptureLiveCandidateTargetPosition(frame, 3));
  CHECK_FALSE(
      VS::Battle::Ai::CaptureLiveCandidateTargetPosition(second_frame, 3));
  CHECK_FALSE(VS::Battle::Ai::CaptureLiveCandidateTargetPosition(frame, 16));
  VS::Battle::actors[3] = &fixture.captured_actor;
  ++frame.room_generation;
  CHECK_FALSE(VS::Battle::Ai::CaptureLiveCandidateTargetPosition(frame, 3));
}

TEST_CASE("Native candidate bindings refuse missing state before simulation",
          "[ai][planning][candidate-evaluation-live]") {
  SimulationResultsFixture fixture;
  VS::Battle::Ai::ActionCandidateRecord candidate{};
  CHECK_FALSE(VS::Battle::Ai::EvaluateLiveActionCandidate(
      fixture.frame, fixture.request, nullptr, &candidate, 0, nullptr));
  CHECK_FALSE(VS::Battle::Ai::EvaluateLiveActionCandidate(
      fixture.frame, fixture.request, &fixture.state, nullptr, 0, nullptr));
  CHECK_FALSE(VS::Battle::Ai::SimulateLiveActionCandidate(
      fixture.frame, fixture.request, nullptr, fixture.rows, &candidate,
      VS::Battle::Ai::CandidateSimulationMode::kLimb));
  VS::Battle::Ai::FrameContext stale_frame;
  stale_frame.room_generation =
      VS::Battle::Ai::CaptureLiveFrameContinuation().room_generation + 1;
  CHECK_FALSE(VS::Battle::Ai::SimulateLiveActionCandidate(
      stale_frame, fixture.request, &fixture.state, fixture.rows, &candidate,
      VS::Battle::Ai::CandidateSimulationMode::kAimed));
  fixture.state.actor_id = 255;
  CHECK_FALSE(VS::Battle::Ai::SimulateLiveActionCandidate(
      fixture.frame, fixture.request, &fixture.state, fixture.rows, &candidate,
      VS::Battle::Ai::CandidateSimulationMode::kLimb));
}

TEST_CASE("Native candidate simulation refuses absent or short result storage",
          "[ai][planning][candidate-evaluation-live][issue-57]") {
  SimulationResultsFixture fixture;
  VS::Battle::Ai::ActionCandidateRecord candidate{};
  const auto rows_before = fixture.rows;
  auto* short_workspace =
      VS::Core::Memory::AllocateLiveFromLowEnd(sizeof(VS::Battle::HitResult));
  REQUIRE(short_workspace != nullptr);
  std::memset(short_workspace, 0x5A, sizeof(VS::Battle::HitResult));
  CHECK_FALSE(VS::Battle::Ai::SimulateLiveActionCandidate(
      fixture.frame, nullptr, &fixture.state, fixture.rows, &candidate,
      VS::Battle::Ai::CandidateSimulationMode::kLimb));
  CHECK_FALSE(VS::Battle::Ai::SimulateLiveActionCandidate(
      fixture.frame, static_cast<ActionRequestRecord*>(short_workspace),
      &fixture.state, fixture.rows, &candidate,
      VS::Battle::Ai::CandidateSimulationMode::kLimb));
  const auto* short_bytes = static_cast<const unsigned char*>(short_workspace);
  CHECK(std::all_of(short_bytes, short_bytes + sizeof(VS::Battle::HitResult),
                    [](unsigned char value) { return value == 0x5A; }));
  CHECK(std::memcmp(rows_before.data(), fixture.rows.data(),
                    sizeof(rows_before)) == 0);
}

TEST_CASE("Framed candidate simulation refuses replaced battle actors",
          "[ai][planning][candidate-evaluation-live]") {
  struct Restore {
    decltype(VS::Battle::actors) actors = VS::Battle::actors;
    VS::Battle::ActionState* action_state = VS::Battle::actionState;
    ~Restore() {
      std::copy(actors.begin(), actors.end(), VS::Battle::actors.begin());
      VS::Battle::actionState = action_state;
    }
  } restore;
  VS::test_support::BattleCatalogRoot catalogs;
  catalogs.ClearAction(0);
  catalogs.Publish();

  std::fill(std::begin(VS::Battle::actors), std::end(VS::Battle::actors),
            nullptr);
  VS::Battle::Actor source{}, captured_target{}, current_target{};
  VS::Battle::ActorStats source_stats{}, target_stats{};
  source.id = 0;
  source.stats = &source_stats;
  captured_target.id = 1;
  captured_target.stats = &target_stats;
  current_target.id = 1;
  current_target.stats = &target_stats;
  VS::Battle::actors[0] = &source;
  VS::Battle::actors[1] = &current_target;
  VS::Battle::ActionState action_state{};
  VS::Battle::actionState = &action_state;

  VS::Battle::Ai::ActorAiState state{};
  state.actor_id = 0;
  VS::Battle::Ai::FrameContext frame;
  frame.room_generation =
      VS::Battle::Ai::CaptureLiveFrameContinuation().room_generation;
  VS::Battle::Ai::FramePlanningActors captured{};
  captured.entries[0] = {
      .binding = {.actor = &source},
      .actor_id = 0,
      .skeleton = VS::Actors::SkeletonSnapshot::CaptureLive(0)};
  captured.entries[1] = {
      .binding = {.actor = &captured_target},
      .actor_id = 1,
      .skeleton = VS::Actors::SkeletonSnapshot::CaptureLive(1)};
  captured.count = 2;
  frame.planning_actors = captured;
  frame.action_queue = VS::Battle::CaptureLiveActionQueueInputs();
  frame.models[1] = VS::Battle::Ai::FrameModelInputs{};
  ActionRequestRecord result_workspace{};
  std::array<VS::Battle::Ai::ActionTiming,
             VS::Battle::Ai::kBattleActorSlotCount>
      rows{};
  VS::Battle::Ai::ActionCandidateRecord candidate{};
  candidate.target_id = 1;

  CHECK_FALSE(VS::Battle::Ai::SimulateLiveActionCandidate(
      frame, &result_workspace, &state, rows, &candidate,
      VS::Battle::Ai::CandidateSimulationMode::kAimed));
}

TEST_CASE("Native candidate simulation refuses aliased inputs before writes",
          "[ai][planning][candidate-evaluation-live]") {
  SimulationResultsFixture fixture;
  VS::Battle::Ai::ActionCandidateRecord candidate{};
  const auto before = *fixture.request;
  const auto rows_before = fixture.rows;
  const std::span<VS::Battle::Ai::ActionTiming,
                  VS::Battle::Ai::kBattleActorSlotCount>
      aliased_rows(
          reinterpret_cast<VS::Battle::Ai::ActionTiming*>(fixture.workspace),
          VS::Battle::Ai::kBattleActorSlotCount);
  CHECK_FALSE(VS::Battle::Ai::SimulateLiveActionCandidate(
      fixture.frame, fixture.request, &fixture.state, aliased_rows, &candidate,
      VS::Battle::Ai::CandidateSimulationMode::kLimb));
  CHECK_FALSE(VS::Battle::Ai::SimulateLiveActionCandidate(
      fixture.frame, fixture.request,
      reinterpret_cast<VS::Battle::Ai::ActorAiState*>(fixture.workspace),
      fixture.rows, &candidate,
      VS::Battle::Ai::CandidateSimulationMode::kLimb));
  CHECK_FALSE(VS::Battle::Ai::SimulateLiveActionCandidate(
      fixture.frame, fixture.request, &fixture.state, fixture.rows,
      reinterpret_cast<VS::Battle::Ai::ActionCandidateRecord*>(
          fixture.workspace),
      VS::Battle::Ai::CandidateSimulationMode::kLimb));
  CHECK(ObjectBytes(before) == ObjectBytes(*fixture.request));
  CHECK(std::memcmp(rows_before.data(), fixture.rows.data(),
                    sizeof(rows_before)) == 0);
}

TEST_CASE(
    "Native enumeration preserves special-action fields and distinct stats "
    "sources",
    "[ai][planning][candidate-enumeration-live]") {
  EnumerationFixture fixture;
  const auto kind = GENERATE(1u, 2u, 3u);
  fixture.state.action_slots[2][1].kind = kind;
  fixture.CaptureEnumerationFrame();
  VS::Battle::Ai::EnumerateLiveActionCandidates(fixture.frame, &fixture.state,
                                                -1, fixture.planning);
  REQUIRE(fixture.state.candidate_count == 1);
  const auto& selected = fixture.state.candidates[0];
  CHECK(selected.row == 2);
  CHECK(selected.column == 1);
  CHECK(selected.action == 42);
  CHECK(selected.target_id == 1);
  CHECK(selected.threshold == 0xFFFF);
  CHECK(selected.weight == 40);
  CHECK(selected.target_limb == (kind == 2 ? 2 : 0));
  CHECK(selected.height_offset == (kind == 3 ? 225 : 0));
}

TEST_CASE("Live enumeration retains an action beyond the legacy slot columns",
          "[ai][planning][dynamic-actions-live]") {
  DynamicEnumerationFixture fixture;
  fixture.Enumerate();
  const auto candidate = VS::Battle::Ai::ActionCandidate(
      std::bit_cast<VS::Battle::Ai::ActionCandidate::Words>(
          fixture.state.candidates[0]));
  CHECK(candidate.Action() == 51);
  CHECK(candidate.Row() == 2);
  CHECK(candidate.Column() == 0);
  CHECK(VS::Actors::LiveActorCandidateActionSlot(
            &fixture.battle_actor, &fixture.state.candidates[0]) ==
        VS::Actors::ActorActionSlotSelection{2, 4});
}

TEST_CASE("Live AI retains native action 256 through ranking and command issue",
          "[ai][planning][dynamic-actions-live]") {
  namespace ai = VS::Battle::Ai;
  DynamicEnumerationFixture fixture(4, 2, 256);
  fixture.planning.exclusions[1].insert(0);
  fixture.Enumerate();
  auto& state = fixture.state;
  const auto* selected = state.candidate_order[0];
  REQUIRE(selected != nullptr);
  CHECK(ai::ReadLiveActionCandidate(selected).Action() == 256);
  ai::LiveCandidateRanking ranking(
      reinterpret_cast<ai::ActionPlanView*>(&state), state.candidate_count);
  CHECK(ranking.Ranking().front().action == 256);
  CHECK(fixture.planning.exclusions[1].contains(256));
  CHECK(fixture.planning.fallback_selections[0].extended_action == 256);
  ai::CopyLiveActionCandidate(&state.current_choice, selected);
  state.current_candidate = &state.current_choice;
  state.actor = reinterpret_cast<ai::EngagementData*>(&fixture.battle_actor);
  ai::CaptureLiveFrameActorBindings(fixture.frame, ai::LiveActorStateStore());
  REQUIRE(ai::RefreshLiveAiActionUsability(&state, 2, 4));
  ai::IssueLiveActorCommand(fixture.frame, &state,
                            static_cast<int>(ai::CommandIntent::kAttack));
  const auto action = VS::Actors::LiveActorCommandAction(&fixture.battle_actor);
  REQUIRE(action);
  if (action) CHECK(action->action_id == 256);
  const ai::ActionCandidateRecord empty{};
  ai::CopyLiveActionCandidate(&state.current_choice, &empty);
  CHECK(ai::ReadLiveActionCandidate(&state.current_choice).Action() == 0);
}

TEST_CASE("AI roster snapshots preserve full action IDs in both slot sets",
          "[ai][planning][dynamic-actions-live]") {
  DynamicEnumerationFixture fixture(4, 2, 70000);
  fixture.target_stats.limb_actions[2][1].action_id = 65536;
  fixture.CaptureRoster();
  REQUIRE(fixture.frame.roster);
  if (!fixture.frame.roster) return;
  const auto& captured =
      fixture.frame.roster->inputs.target_action_usability[1];
  REQUIRE(captured);
  if (!captured) return;
  CHECK(captured->slot_actions.at(2).at(1) == 65536);
  CHECK(captured->dynamic_slot_actions.at(2).at(4) == 70000);
}

TEST_CASE("AI roster capture refuses mismatched body and action rows",
          "[ai][planning][dynamic-body-plans]") {
  DynamicEnumerationFixture fixture(0, 8);
  fixture.target_stats.limb_actions.pop_back();

  fixture.CaptureRoster();

  REQUIRE_FALSE(fixture.frame.roster.has_value());
  CHECK(fixture.frame.roster.error().find("limb action slots") !=
        std::string::npos);
}

TEST_CASE("Live candidate copies clear replaced dynamic action selections",
          "[ai][planning][dynamic-actions-live]") {
  DynamicEnumerationFixture fixture;
  fixture.Enumerate();
  auto& choice = fixture.state.current_choice;
  VS::Battle::Ai::CopyLiveActionCandidate(&choice,
                                          &fixture.state.candidates[0]);
  VS::Battle::Ai::CopyLiveActionCandidate(&choice, &choice);
  CHECK(VS::Actors::LiveActorCandidateActionSlot(&choice) ==
        VS::Actors::ActorActionSlotSelection{2, 4});

  VS::Battle::Ai::ActionCandidateRecord legacy{};
  legacy.column = 1;
  legacy.weight = 1;
  VS::Battle::Ai::CopyLiveActionCandidate(&choice, &legacy);
  CHECK_FALSE(VS::Actors::LiveActorCandidateActionSlot(&choice));
  CHECK(choice.column == 1);

  fixture.state.candidate_count = 0;
  fixture.state.actor =
      reinterpret_cast<VS::Battle::Ai::EngagementData*>(&fixture.battle_actor);
  VS::Battle::Ai::AppendLiveActionCandidate(&fixture.state, &legacy,
                                            fixture.planning);
  CHECK_FALSE(
      VS::Actors::LiveActorCandidateActionSlot(&fixture.state.candidates[0]));
}

TEST_CASE("Live AI commands retain full action indices and clear them",
          "[ai][planning][actor-commands][dynamic-actions-live][dynamic-body-"
          "plans]") {
  const auto [action_index, limb_index] =
      GENERATE(std::make_pair(std::size_t{4}, std::size_t{2}),
               std::make_pair(std::size_t{0x10005}, std::size_t{2}),
               std::make_pair(std::size_t{0}, std::size_t{6}),
               std::make_pair(std::size_t{4}, std::size_t{8}));
  DynamicEnumerationFixture fixture(action_index, limb_index);
  fixture.Enumerate();
  VS::Battle::Ai::CopyLiveActionCandidate(&fixture.state.current_choice,
                                          &fixture.state.candidates[0]);
  fixture.state.current_candidate = &fixture.state.current_choice;
  fixture.state.actor =
      reinterpret_cast<VS::Battle::Ai::EngagementData*>(&fixture.battle_actor);
  CHECK(VS::Battle::Ai::RefreshLiveAiActionUsability(
      &fixture.state, static_cast<int>(limb_index), action_index));
  VS::Battle::Ai::CaptureLiveFrameActorBindings(
      fixture.frame, VS::Battle::Ai::LiveActorStateStore());
  VS::Battle::Ai::IssueLiveActorCommand(
      fixture.frame, &fixture.state,
      static_cast<int>(VS::Battle::Ai::CommandIntent::kAttack));
  CHECK(
      fixture.battle_actor.command_arg0 ==
      static_cast<std::int32_t>(((action_index & 0xFFFFu) << 16) | limb_index));
  const auto selected =
      VS::Actors::LiveActorCommandActionSlot(&fixture.battle_actor);
  if (!selected) {
    FAIL("the attack command must retain its full action selection");
    return;
  }
  CHECK(selected->index == action_index);
  CHECK(selected->limb == limb_index);
  const auto action = VS::Actors::LiveActorCommandAction(&fixture.battle_actor);
  CHECK(action == VS::Actors::ActorLimbAction{.action_id = 51,
                                              .index = action_index,
                                              .effect_model = 3});

  VS::Battle::Ai::IssueLiveActorCommand(
      fixture.frame, &fixture.state,
      static_cast<int>(VS::Battle::Ai::CommandIntent::kStand));
  CHECK_FALSE(VS::Actors::LiveActorCommandActionSlot(&fixture.battle_actor));
}

TEST_CASE("Native enumeration caches and ranks without its old scratch records",
          "[ai][planning][candidate-enumeration-live]") {
  EnumerationFixture fixture;
  fixture.state.action_slots[2][1].kind = GENERATE(1u, 2u, 3u);
  fixture.CaptureEnumerationFrame();
  VS::Battle::Ai::EnumerateLiveActionCandidates(fixture.frame, &fixture.state,
                                                -1, fixture.planning);
  REQUIRE(fixture.state.candidate_count == 1);
  REQUIRE(fixture.planning.fallback_candidate_count == 1);
  const auto& selected = fixture.state.candidates[0];
  CHECK(fixture.state.candidate_order[0] == &selected);
  CHECK(fixture.planning.exclusions[1].contains(42));
  CHECK(fixture.planning.fallback_slot_mask == (1 << 9));
  CHECK(std::memcmp(&fixture.planning.fallback[0], &selected,
                    sizeof(selected)) == 0);
}

TEST_CASE("Live enumeration retains captured target inputs",
          "[ai][planning][candidate-enumeration-live]") {
  EnumerationFixture fixture;
  VS::Battle::Ai::PlanningWorkspace workspace;
  fixture.state.action_slots[2][1].kind = 1;
  auto frame = fixture.frame;
  frame.room_generation =
      VS::Battle::Ai::CaptureLiveFrameContinuation().room_generation;
  VS::Battle::Ai::CaptureLiveFrameActorBindings(
      frame, VS::Battle::Ai::LiveActorStateStore());
  frame.roster = VS::Battle::Ai::CaptureLiveFrameRoster(
      frame, VS::Battle::Ai::LiveActorStateStore());

  fixture.state.is_dead = 1;
  fixture.state.relations[1].classification = 0;
  fixture.target_stats.limbs[2].max_hp = 0;
  VS::Battle::Ai::EnumerateLiveActionCandidates(frame, &fixture.state, -1,
                                                workspace);

  REQUIRE(fixture.state.candidate_count == 1);
  CHECK(fixture.state.candidates[0].target_id == 1);
  CHECK(workspace.exclusions[1].contains(42));
  CHECK(workspace.fallback_candidate_count == 1);
  CHECK(workspace.fallback_slot_mask == (1 << 9));
}

TEST_CASE("Native enumeration keeps interleaved workspaces independent",
          "[ai][planning][candidate-enumeration-live][issue-57]") {
  EnumerationFixture fixture;
  fixture.state.action_slots[2][1].kind = 1;
  fixture.CaptureEnumerationFrame();
  VS::Battle::Ai::PlanningWorkspace first;
  VS::Battle::Ai::PlanningWorkspace second;

  VS::Battle::Ai::EnumerateLiveActionCandidates(fixture.frame, &fixture.state,
                                                -1, first);
  REQUIRE(fixture.state.candidate_count == 1);
  CheckFallbackList(first, 1, 1 << 9, 1);
  CheckFallbackList(second, 0, 0, 0);

  fixture.state.candidate_count = 0;
  VS::Core::SeedBiosRand(1);
  VS::Battle::Ai::EnumerateLiveActionCandidates(fixture.frame, &fixture.state,
                                                -1, second);
  REQUIRE(fixture.state.candidate_count == 1);
  CheckFallbackList(second, 1, 1 << 9, 1);
  CheckFallbackList(first, 1, 1 << 9, 1);
  CHECK(std::memcmp(&first.fallback[0], &second.fallback[0],
                    sizeof(first.fallback[0])) == 0);
}

TEST_CASE("Native enumeration rereads exclusions on repeated calls",
          "[ai][planning][candidate-enumeration-live]") {
  EnumerationFixture fixture;
  fixture.state.action_slots[2][1].kind = GENERATE(1u, 2u, 3u);
  fixture.CaptureEnumerationFrame();
  VS::Battle::Ai::EnumerateLiveActionCandidates(fixture.frame, &fixture.state,
                                                -1, fixture.planning);
  REQUIRE(fixture.state.candidate_count == 1);
  REQUIRE(fixture.planning.fallback_candidate_count == 1);
  REQUIRE_NOTHROW(VS::Battle::Ai::EnumerateLiveActionCandidates(
      fixture.frame, &fixture.state, 0, fixture.planning));
  CHECK(fixture.state.candidate_count == 1);
  CHECK(fixture.planning.fallback_candidate_count == 1);
}

TEST_CASE(
    "Native enumeration leaves disabled slots and existing lists untouched",
    "[ai][planning][candidate-enumeration-live]") {
  EnumerationFixture fixture;
  fixture.state.action_slots[2][1].usable = 0;
  fixture.state.candidate_count = 3;
  fixture.planning.fallback_candidate_count = 7;
  fixture.CaptureEnumerationFrame();
  using StateBytes = std::array<std::byte, sizeof(fixture.state)>;
  const auto before = std::bit_cast<StateBytes>(fixture.state);
  REQUIRE_NOTHROW(VS::Battle::Ai::EnumerateLiveActionCandidates(
      fixture.frame, &fixture.state, 70000, fixture.planning));
  CHECK(std::bit_cast<StateBytes>(fixture.state) == before);
  CHECK(fixture.planning.fallback_candidate_count == 7);
  CHECK(fixture.planning.fallback_slot_mask == 0);
  CHECK(VS::Core::BiosRand().State() == 1);
}

TEST_CASE("Completed action reconciliation ignores an absent performer state",
          "[ai][planning][completed-plan-live]") {
  CompletedPlanFixture fixture;
  const auto identity = VS::Actors::LiveActorIdentity(&fixture.actor);
  REQUIRE(VS::Actors::UnbindLiveActorAiState(identity, &fixture.state));
  REQUIRE(
      VS::Battle::Ai::LiveActorStateStore().Retire(identity, &fixture.state));
  fixture.Reconcile();
  CHECK_FALSE(VS::Battle::Ai::LiveActorStateStore().Find(identity));
  CHECK(VS::Actors::LiveActorAiState(identity) == nullptr);
}

TEST_CASE(
    "Completed action reconciliation ignores absent and position requests",
    "[ai][planning][completed-plan-live]") {
  CompletedPlanFixture fixture;
  const auto expected = fixture.Bytes();
  VS::Battle::Ai::ReconcileCompletedActionPlanEntry(nullptr);
  CHECK(fixture.Bytes() == expected);
  fixture.request.primary_target.targets_position = 1;
  fixture.Reconcile();
  CHECK(fixture.Bytes() == expected);
}

TEST_CASE("Completed action reconciliation leaves non-action commands",
          "[ai][planning][completed-plan-live]") {
  CompletedPlanFixture fixture;
  fixture.actor.command_opcode = 23;
  const auto expected = fixture.Bytes();
  fixture.Reconcile();
  CHECK(fixture.Bytes() == expected);
}

TEST_CASE(
    "Completed action reconciliation records the detour and remembers its "
    "target",
    "[ai][planning][completed-plan-live]") {
  CompletedPlanFixture fixture;
  fixture.object.object_info.object_id = GENERATE(0, 1, 3, 5, 6, 7);
  fixture.Reconcile();
  CHECK(fixture.state.detour_target == 5);
  CHECK(fixture.state.previous_tile == CompletedPlanFixture::kRememberedTile);
}

TEST_CASE(
    "Completed action reconciliation forgets for absent and kind 2 or 4 "
    "objects",
    "[ai][planning][completed-plan-live]") {
  CompletedPlanFixture fixture;
  const int kind = GENERATE(-1, 2, 4);
  if (kind < 0) {
    VS::Field::gimmickInstances[4] = nullptr;
  } else {
    fixture.object.object_info.object_id = kind;
  }
  fixture.Reconcile();
  CHECK(fixture.state.detour_target == 5);
  CHECK(fixture.state.previous_tile == -1);
}

TEST_CASE("Completed action reconciliation skips position targets",
          "[ai][planning][completed-plan-live]") {
  CompletedPlanFixture fixture;
  fixture.request.targets[0].target.target_actor = 200;
  fixture.request.targets[0].targets_position = 1;
  fixture.Reconcile();
  CHECK(fixture.state.detour_target == 5);
  CHECK(fixture.state.previous_tile == CompletedPlanFixture::kRememberedTile);
}

TEST_CASE(
    "Completed action reconciliation compares the full action and command "
    "halves",
    "[ai][planning][completed-plan-live]") {
  CompletedPlanFixture fixture;
  SECTION("an action ID past the candidate field") {
    fixture.request.action_id = 42 + 256;
  }
  SECTION("another column") { fixture.actor.command_arg0 = 3; }
  SECTION("a wider row half") { fixture.actor.command_arg0 = (1 << 16) | 11; }
  VS::Field::gimmickInstances[4] = nullptr;
  fixture.Reconcile();
  CHECK(fixture.state.detour_target == 0);
  CHECK(fixture.state.previous_tile == CompletedPlanFixture::kRememberedTile);
}

TEST_CASE("Completed action reconciliation reads the captured object and tile",
          "[ai][planning][completed-plan-live][issue-57]") {
  CompletedPlanFixture fixture;
  fixture.object.object_info.object_id = 1;
  const std::array<std::uint8_t, 4> tile{0xD4, 0xC3, 0xB2, 0xA1};
  std::memcpy(&fixture.model.instance.current_tile_x, tile.data(), tile.size());
  VS::Battle::Ai::FrameContext frame;
  VS::Battle::Ai::CaptureLiveFrameActorBindings(
      frame, VS::Battle::Ai::LiveActorStateStore());
  frame.models = VS::Battle::Ai::CaptureLiveFrameModelInputs();
  frame.gimmicks = VS::Battle::Ai::CaptureLiveFrameGimmickInputs();
  REQUIRE(frame.gimmicks.has_value());
  fixture.object.object_info.object_id = 2;
  fixture.model.instance.current_tile_x = 0;
  VS::Battle::Ai::ReconcileLiveCompletedActionPlan(frame, &fixture.request);
  CHECK(fixture.state.detour_target == 5);
  CHECK(fixture.state.previous_tile == CompletedPlanFixture::kRememberedTile);
  CHECK(fixture.state.remembered_target_tile == 0xA1B2C3D4U);
}

TEST_CASE("Completed action reconciliation retains its original module address",
          "[ai][planning][completed-plan-live]") {
  const auto symbols = VS::Content::ModuleSymbols();
  CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                          0x800DEB10) ==
        reinterpret_cast<const void*>(
            &VS::Battle::Ai::ReconcileCompletedActionPlanEntry));
}

TEST_CASE(
    "Native actor plan clears configured exclusions before the zero actor exit",
    "[ai][planning][actor-plan-live]") {
  ActorPlanFixture fixture;
  VS::Battle::Ai::PlanningWorkspace workspace;
  for (auto& target : workspace.exclusions) target = {0, 42, 43, 298};
  workspace.fallback_candidate_count = 7;
  workspace.fallback_slot_mask = -1;
  fixture.state.actor_id = 0;
  fixture.state.candidate_count = 5;
  VS::Battle::Ai::BuildLiveActorActionPlan(fixture.frame, &fixture.state,
                                           workspace);
  CHECK(fixture.state.candidate_count == 0);
  CHECK((workspace.fallback_candidate_count == 0 &&
         workspace.fallback_slot_mask == 0));
  CHECK_FALSE(workspace.exclusions[1].contains(0));
  CHECK_FALSE(workspace.exclusions[1].contains(42));
  CHECK(workspace.exclusions[1].contains(43));
  CHECK(workspace.exclusions[1].contains(298));
  CHECK(workspace.exclusions[3].contains(42));
  CHECK(fixture.planning.exclusions[1].contains(42));
  CHECK(fixture.room.readiness_level == 100);
}

TEST_CASE("Native actor plan preserves live stats without capture or restore",
          "[ai][planning][actor-plan-live]") {
  ActorPlanFixture fixture;
  VS::Battle::Ai::PlanningWorkspace workspace;
  fixture.stats.limb_actions[2][1].action_id = 0;
  const auto before = fixture.target_stats;
  const auto source_before = fixture.stats;
  VS::Battle::Ai::BuildLiveActorActionPlan(fixture.frame, &fixture.state,
                                           workspace);
  CHECK(fixture.target_stats == before);
  CHECK(fixture.stats == source_before);
  CHECK(fixture.room.readiness_level == 0);
  CHECK(fixture.state.candidate_count == 0);
  CHECK(fixture.state.plan_mode == 7);
  CHECK(VS::Core::BiosRand().State() == 1);
}

TEST_CASE("Native actor plan resets its workspace projection on each rebuild",
          "[ai][planning][actor-plan-live][issue-57]") {
  ActorPlanFixture fixture;
  fixture.stats.limb_actions[2][1].action_id = 0;
  VS::Battle::Ai::PlanningWorkspace workspace;
  workspace.simulated_stats_initialized.fill(true);
  workspace.simulated_actor_ids.fill(0xFF);
  workspace.fallback_candidate_count = 7;
  workspace.fallback_slot_mask = -1;
  for (int entry = 0; entry < 2; ++entry) {
    CAPTURE(entry);
    fixture.room.readiness_level = 100;
    VS::Battle::Ai::CaptureFrameRoomBinding(
        fixture.frame, VS::Battle::Ai::BattleRoomAiRuntime());
    VS::Core::SeedBiosRand(1);
    VS::Battle::Ai::BuildLiveActorActionPlan(fixture.frame, &fixture.state,
                                             workspace);
    CHECK(fixture.state.plan_mode == 7);
    CHECK(fixture.state.candidate_count == 0);
    CHECK(fixture.room.readiness_level == 0);
    CHECK(workspace.fallback_candidate_count == 0);
    CHECK(workspace.fallback_slot_mask == 0);
    CHECK(workspace.simulated_actor_ids[0] == 1);
  }
}

TEST_CASE("Preview stats reject retired or uncaptured actor bindings",
          "[ai][planning][actor-plan-live][resolution-stats][issue-541]") {
  ActorPlanFixture fixture;
  VS::Battle::ResolutionContext resolution{.frame = &fixture.frame,
                                           .preview = true};
  fixture.battle_actor.next = VS::Actors::SpawnedActor::kNone;
  VS::Battle::actors[0] = &fixture.battle_actor;
  fixture.battle_actor.id = -1;
  // The captured member no longer matches, and a fresh capture refuses the
  // list.
  CHECK(resolution.StatsAt(1) == nullptr);
  fixture.frame.planning_actors =
      VS::Battle::Ai::CaptureLiveFramePlanningActors();
  CHECK_FALSE(fixture.frame.planning_actors.has_value());
  CHECK(resolution.StatsAt(1) == nullptr);
  fixture.battle_actor.id = 1;
  fixture.frame.planning_actors =
      VS::Battle::Ai::CaptureLiveFramePlanningActors();
  auto* stats = resolution.StatsAt(1);
  REQUIRE(stats != nullptr);
  const auto original_hp = fixture.target_stats.current_hp;
  stats->current_hp = 25;
  CHECK(fixture.target_stats.current_hp == original_hp);
}

TEST_CASE("Each preview starts from live stats without requiring a restore",
          "[ai][planning][actor-plan-live][resolution-stats][issue-541]") {
  ActorPlanFixture fixture;
  const auto original_hp = fixture.target_stats.current_hp;
  for (int entry = 0; entry < 2; ++entry) {
    VS::Battle::ResolutionContext resolution{.frame = &fixture.frame,
                                             .preview = true};
    auto* stats = resolution.StatsAt(1);
    REQUIRE(stats != nullptr);
    CHECK(stats->current_hp == original_hp);
    stats->current_hp = 25;
    CHECK(fixture.target_stats.current_hp == original_hp);
  }
}

TEST_CASE("Nested previews isolate their writes from each other and live stats",
          "[ai][planning][actor-plan-live][resolution-stats][issue-541]") {
  ActorPlanFixture fixture;
  VS::Battle::ResolutionContext first{.frame = &fixture.frame, .preview = true};
  VS::Battle::ResolutionContext second{.frame = &fixture.frame,
                                       .preview = true};
  const auto original_hp = fixture.target_stats.current_hp;
  auto* outer = first.StatsAt(1);
  REQUIRE(outer != nullptr);
  outer->current_hp = 80;
  auto* inner = second.StatsAt(1);
  REQUIRE(inner != nullptr);
  CHECK(inner->current_hp == original_hp);
  inner->current_hp = 25;
  CHECK(outer->current_hp == 80);
  CHECK(fixture.target_stats.current_hp == original_hp);
}

TEST_CASE(
    "Native actor plan uses real pass storage ranking and final readiness",
    "[ai][planning][actor-plan-live]") {
  ActorPlanFixture fixture;
  const auto jitter = VS::Core::NextBiosRand() & 7;
  const auto expected_random = VS::Core::BiosRand().State();
  VS::Core::SeedBiosRand(1);
  VS::Battle::Ai::BuildLiveActorActionPlan(fixture.frame, &fixture.state,
                                           fixture.planning);
  REQUIRE(fixture.state.candidate_count == 1);
  CHECK(fixture.state.candidate_order[0] == &fixture.state.candidates[0]);
  CHECK(fixture.state.candidates[0].action == 42);
  CHECK(fixture.state.candidates[0].threshold == jitter);
  CHECK(fixture.planning.exclusions[1].contains(42));
  CHECK(VS::Core::BiosRand().State() == expected_random);
  const auto saved = std::bit_cast<VS::Battle::Ai::ActionCandidate::Words>(
      fixture.planning.candidates[0][0]);
  CHECK(VS::Battle::Ai::ActionCandidate(saved).Action() == 42);
}

TEST_CASE("Native actor plan reads the full arena command argument",
          "[ai][planning][actor-plan-live]") {
  ActorPlanFixture fixture;
  fixture.stats.limb_actions[2][1].action_id = 0;
  const int argument = GENERATE(4, 0x10004);
  auto& orbit = *fixture.scene.PublishArena(900);
  VS::Battle::Ai::CaptureFrameArenaInputs(fixture.frame, fixture.scene);
  orbit.plan_saved = 1;
  orbit.saved_plan_count = 9;
  fixture.battle_actor.command_opcode = 24;
  fixture.battle_actor.command_arg0 = argument;
  fixture.battle_actor.sub_type = 173;
  fixture.state.actor =
      reinterpret_cast<VS::Battle::Ai::EngagementData*>(&fixture.battle_actor);
  VS::State::SetLiveScriptFlag(0xA6, 4);
  VS::Battle::Ai::BuildLiveActorActionPlan(fixture.frame, &fixture.state,
                                           fixture.planning);
  CHECK(VS::State::LiveScriptFlag(0xA6) == (argument == 4 ? 5 : 4));
  CHECK(orbit.saved_plan_count == 0);
  CHECK(fixture.state.candidate_count == 0);
}

TEST_CASE("AI arena mutation requires the captured arena of the current room",
          "[ai][planning][issue-57]") {
  VS::Battle::Ai::SceneStateStore scene;
  auto* captured = scene.PublishArena(900);
  VS::Battle::Ai::FrameContext frame;
  frame.room_generation =
      VS::Battle::Ai::CaptureLiveFrameContinuation().room_generation;
  CHECK(frame.ArenaForMutation() == nullptr);
  VS::Battle::Ai::CaptureFrameArenaInputs(frame, scene);
  CHECK(frame.ArenaForMutation() == captured);
  (void)scene.PublishArena(900);
  CHECK(frame.ArenaForMutation() == nullptr);
  VS::Battle::Ai::CaptureFrameArenaInputs(frame, scene);
  ++frame.room_generation;
  CHECK(frame.ArenaForMutation() == nullptr);
}

TEST_CASE("Arena captures resolve only through their supplied scene owner",
          "[ai][planning][arena-owner-capture][issue-540]") {
  VS::Battle::Ai::SceneStateStore first;
  VS::Battle::Ai::SceneStateStore second;
  auto* first_arena = first.PublishArena(900);
  auto* second_arena = second.PublishArena(800);
  VS::Battle::Ai::FrameContext first_frame;
  VS::Battle::Ai::FrameContext second_frame;
  VS::Battle::Ai::CaptureFrameArenaInputs(first_frame, first);
  VS::Battle::Ai::CaptureFrameArenaInputs(second_frame, second);
  CHECK(first_frame.ArenaForMutation() == first_arena);
  CHECK(second_frame.ArenaForMutation() == second_arena);
  first.ReleaseArena();
  CHECK(first_frame.ArenaForMutation() == nullptr);
  CHECK(second_frame.ArenaForMutation() == second_arena);
}

TEST_CASE(
    "Native simulated results preserve row metadata maxima and target order",
    "[ai][planning][simulation-results-live]") {
  SimulationResultsFixture fixture;
  fixture.Action(42).kind = 3;
  fixture.Action(42).cost = 55;
  fixture.catalogs.Publish();
  fixture.workspace->primary_target.target.hp = 7;
  fixture.workspace->primary_target.hp_effect = 2;
  fixture.workspace->primary_target.remove_statuses = 3;
  fixture.workspace->primary_target.inflict_statuses = 1;
  fixture.workspace->target_count = 2;
  fixture.workspace->targets[0].target.target_actor = 0;
  fixture.workspace->targets[0].target.hp = 30;
  fixture.workspace->targets[0].hp_effect = 2;
  fixture.workspace->targets[1].target.target_actor = 0;
  fixture.workspace->targets[1].target.hp = 10;
  fixture.workspace->targets[1].inflict_statuses = 2;
  auto expected = fixture.rows;
  expected[0].hp = 27;
  expected[0].statuses = 0x80000000;
  using RowBytes = std::array<std::byte, sizeof(fixture.rows)>;
  REQUIRE(VS::Battle::Ai::ApplyLiveSimulatedActionResults(fixture.request,
                                                          fixture.rows));
  CHECK((std::bit_cast<RowBytes>(fixture.rows) ==
         std::bit_cast<RowBytes>(expected)));
}

TEST_CASE("Native simulated results decode all signed resource operations",
          "[ai][planning][simulation-results-live]") {
  for (const unsigned type : {1u, 3u, 6u}) {
    SimulationResultsFixture fixture;
    fixture.Action(42).kind = static_cast<std::uint8_t>(type);
    fixture.Action(42).cost = 5;
    fixture.catalogs.Publish();
    auto& performer = fixture.workspace->primary_target;
    performer.target.hp = 7;
    performer.hp_effect = 2;
    performer.target.mp = -9;
    performer.weapon_dp_change = 9;
    performer.weapon_dp_effect = 2;
    performer.armor_dp_change = -8;
    performer.armor_dp_effect = 3;
    performer.remove_statuses = 5;
    performer.inflict_statuses = 1;
    fixture.workspace->target_count = 1;
    auto& target = fixture.workspace->targets[0];
    target.target.target_actor = 1;
    target.target.mp = INT16_MAX;
    target.weapon_dp_change = 5;
    target.weapon_dp_effect = 2;
    target.armor_dp_change = INT16_MIN;
    auto expected = fixture.rows;
    expected[0].hp = type == 3 ? 52 : 57;
    expected[0].mp = type == 1 ? 44 : 49;
    expected[0].weapon_dp = type == 6 ? 34 : 39;
    expected[0].shield_dp = 28;
    expected[0].statuses = 0x80000004;
    expected[1].mp = 0;
    expected[1].weapon_dp = 35;
    expected[1].shield_dp = 100;
    using RowBytes = std::array<std::byte, sizeof(fixture.rows)>;
    REQUIRE(VS::Battle::Ai::ApplyLiveSimulatedActionResults(fixture.request,
                                                            fixture.rows));
    CHECK((std::bit_cast<RowBytes>(fixture.rows) ==
           std::bit_cast<RowBytes>(expected)));
  }
}

TEST_CASE("Native simulated results accept the complete native target capacity",
          "[ai][planning][simulation-results-live]") {
  SimulationResultsFixture fixture;
  fixture.workspace->primary_target.targets_position = 1;
  fixture.workspace->target_count =
      static_cast<std::uint16_t>(std::size(fixture.request->targets));
  using RowBytes = std::array<std::byte, sizeof(fixture.rows)>;
  const auto before = std::bit_cast<RowBytes>(fixture.rows);
  REQUIRE(VS::Battle::Ai::ApplyLiveSimulatedActionResults(fixture.request,
                                                          fixture.rows));
  CHECK((std::bit_cast<RowBytes>(fixture.rows) == before));
}

TEST_CASE(
    "Native simulated results ignore inactive records before action lookup",
    "[ai][planning][simulation-results-live]") {
  SimulationResultsFixture fixture;
  fixture.workspace->action_id = UINT16_MAX;
  fixture.workspace->primary_target.targets_position = -1;
  fixture.workspace->primary_target.target.target_actor = 255;
  fixture.workspace->target_count = 1;
  fixture.workspace->targets[0].targets_position = 1;
  fixture.workspace->targets[0].target.target_actor = 255;
  using RowBytes = std::array<std::byte, sizeof(fixture.rows)>;
  const auto before = std::bit_cast<RowBytes>(fixture.rows);
  REQUIRE(VS::Battle::Ai::ApplyLiveSimulatedActionResults(fixture.request,
                                                          fixture.rows));
  CHECK((std::bit_cast<RowBytes>(fixture.rows) == before));
}

TEST_CASE("Native simulated results refuse short tails and invalid actor slots",
          "[ai][planning][simulation-results-live]") {
  SimulationResultsFixture fixture;
  using RowBytes = std::array<std::byte, sizeof(fixture.rows)>;
  const auto before = std::bit_cast<RowBytes>(fixture.rows);
  fixture.workspace->target_count = 256;
  CHECK_FALSE(VS::Battle::Ai::ApplyLiveSimulatedActionResults(fixture.request,
                                                              fixture.rows));
  fixture.workspace->target_count = 0;
  fixture.workspace->primary_target.target.target_actor = 16;
  CHECK_FALSE(VS::Battle::Ai::ApplyLiveSimulatedActionResults(fixture.request,
                                                              fixture.rows));
  auto* short_workspace =
      VS::Core::Memory::AllocateLiveFromLowEnd(sizeof(VS::Battle::HitResult));
  REQUIRE(short_workspace != nullptr);
  CHECK_FALSE(VS::Battle::Ai::ApplyLiveSimulatedActionResults(
      reinterpret_cast<ActionRequestRecord*>(short_workspace), fixture.rows));
  CHECK_FALSE(
      VS::Battle::Ai::ApplyLiveSimulatedActionResults(nullptr, fixture.rows));
  CHECK((std::bit_cast<RowBytes>(fixture.rows) == before));
}

TEST_CASE("Native condition status score reads the row's own AI state",
          "[ai][planning][condition-terms-live][issue-57]") {
  // Candidate evaluation gates each roster actor's action cost status by that
  // actor's AI state as the frame roster captured it, not the deciding one's.
  CandidateFrameFixture fixture;
  REQUIRE(fixture.HasCapturedTargetInputs());
  REQUIRE((fixture.stats.statuses & (1u << 12)) == 0);
  REQUIRE((fixture.enemy_stats.statuses & (1u << 12)) != 0);
  const auto score = [&fixture] {
    fixture.CaptureRoster();
    ActionRequestRecord result{};
    auto candidate = fixture.state.candidates[0];
    REQUIRE(VS::Battle::Ai::EvaluateLiveActionCandidate(
        fixture.frame, &result, &fixture.state, &candidate, 0, nullptr));
    return candidate.opaque0;
  };
  const std::int32_t enabled = score();
  fixture.state.max_spell_cost = 1;
  CHECK(score() == enabled);
  fixture.peer.max_spell_cost = 0;
  // The hostile row loses the -51 status weight, scaled by the condition
  // status weight of 6 above the candidate's 7-bit weight.
  CHECK(enabled - score() == (51 * 6) << 7);
}

TEST_CASE("Native condition ratios read each term from the requested row",
          "[ai][planning][condition-terms-live]") {
  std::array<VS::Battle::Ai::ActionTiming,
             VS::Battle::Ai::kBattleActorSlotCount>
      rows{};
  for (std::size_t index = 0; index < rows.size(); ++index) {
    auto& row = rows[index];
    row.actor_id = static_cast<std::uint32_t>(rows.size() - 1 - index);
    row.hp = static_cast<std::int16_t>(2 * index);
    row.max_hp = 128;
    row.mp = static_cast<std::int16_t>(3 * index);
    row.max_mp = 128;
    row.weapon_dp = static_cast<std::int16_t>(5 * index);
    row.weapon_max_dp = 128;
    row.shield_dp = static_cast<std::int16_t>(7 * index);
    row.shield_max_dp = 128;
  }
  for (int id = 0; id < VS::Battle::Ai::kBattleActorSlotCount; ++id) {
    CHECK(VS::Battle::Ai::LiveActorHpRatio(rows.data(), id) == 2 * id);
    CHECK(VS::Battle::Ai::LiveActorMpRatio(rows.data(), id) == 3 * id);
    CHECK(VS::Battle::Ai::LiveActorEquipmentDpRatio(rows.data(), id) ==
          12 * id);
  }
}

TEST_CASE("Native condition ratios return unnarrowed signed quotients",
          "[ai][planning][condition-terms-live]") {
  std::array<VS::Battle::Ai::ActionTiming,
             VS::Battle::Ai::kBattleActorSlotCount>
      rows{};
  VS::Battle::Ai::ActionTiming& row = rows[9];
  row.hp = INT16_MIN;
  row.max_hp = 1;
  row.mp = -1;
  row.max_mp = 3;
  row.weapon_dp = INT16_MAX;
  row.weapon_max_dp = 1;
  row.shield_dp = INT16_MAX;
  row.shield_max_dp = 1;
  CHECK(VS::Battle::Ai::LiveActorHpRatio(rows.data(), 9) == -4194304);
  CHECK(VS::Battle::Ai::LiveActorMpRatio(rows.data(), 9) == -42);
  CHECK(VS::Battle::Ai::LiveActorEquipmentDpRatio(rows.data(), 9) ==
        2 * 4194176);
  CHECK(VS::Battle::Ai::LiveActorHpRatio(rows.data(), 8) == 0);
}

TEST_CASE(
    "Native candidate readiness preserves exact status byte and threshold",
    "[ai][planning][candidate-readiness-live]") {
  ReadinessFixture fixture;
  auto expected = fixture.state;
  expected.action_status = 1;
  fixture.CaptureRoster();
  CHECK(VS::Battle::Ai::RefreshLiveActionCandidateReadiness(
            fixture.frame, &fixture.state) == false);
  using StateBytes = std::array<std::byte, sizeof(fixture.state)>;
  CHECK((std::bit_cast<StateBytes>(fixture.state) ==
         std::bit_cast<StateBytes>(expected)));
  fixture.room.readiness_level = 101;
  CHECK(VS::Battle::Ai::RefreshActionCandidateReadinessEntry(
            reinterpret_cast<VS::Battle::Ai::CandidateReadinessView*>(
                &fixture.state)) == 0);
  CHECK(fixture.state.action_status == 0);
}

TEST_CASE("Native candidate readiness clears only weight and exhausted count",
          "[ai][planning][candidate-readiness-live]") {
  ReadinessFixture fixture;
  fixture.state.candidates[0].threshold = 100;
  fixture.state.relations[3].classification = 0;
  fixture.CaptureRoster();
  auto expected = fixture.state;
  expected.candidates[0].weight = 0;
  expected.candidate_count = 0;
  expected.action_status = 3;
  CHECK(VS::Battle::Ai::RefreshLiveActionCandidateReadiness(
            fixture.frame, &fixture.state) == true);
  using StateBytes = std::array<std::byte, sizeof(fixture.state)>;
  CHECK((std::bit_cast<StateBytes>(fixture.state) ==
         std::bit_cast<StateBytes>(expected)));
}

TEST_CASE("Native candidate readiness refreshes actual action slot usability",
          "[ai][planning][candidate-readiness-live]") {
  CandidateFrameFixture fixture;
  auto candidate = VS::Battle::Ai::ActionCandidate(
      std::bit_cast<VS::Battle::Ai::ActionCandidate::Words>(
          fixture.state.candidates[0]));
  candidate.SetThreshold(100);
  candidate.SetOption(VS::Battle::Ai::CandidateOption::kHarmful, true);
  fixture.state.candidates[0] =
      std::bit_cast<VS::Battle::Ai::ActionCandidateRecord>(
          candidate.RawWords());
  fixture.state.relations[3].classification = 3;
  fixture.SetAiFlags(42, 0x8000);
  fixture.CaptureRoster();
  fixture.stats.limbs[2].hp = 0;
  fixture.stats.statuses = 0x2000;
  CHECK(VS::Battle::Ai::RefreshLiveActionCandidateReadiness(
            fixture.frame, &fixture.state) == false);
  CHECK(fixture.state.candidates[0].weight == 17);
  CHECK(fixture.state.action_slots[2][1].usable == 1);
  CHECK(fixture.state.action_status == 0);
  fixture.frame.roster->inputs.target_action_usability[1].reset();
  fixture.state.action_status = 9;
  CHECK_FALSE(VS::Battle::Ai::RefreshLiveActionCandidateReadiness(
      fixture.frame, &fixture.state));
  CHECK(fixture.state.candidates[0].weight == 17);
  CHECK(fixture.state.action_status == 9);
}

TEST_CASE("Native candidate readiness reads the deciding actor's relations",
          "[ai][planning][candidate-readiness-live][issue-57]") {
  CandidateFrameFixture fixture;
  auto candidate = VS::Battle::Ai::ActionCandidate(
      std::bit_cast<VS::Battle::Ai::ActionCandidate::Words>(
          fixture.state.candidates[0]));
  candidate.SetThreshold(100);
  candidate.SetOption(VS::Battle::Ai::CandidateOption::kHarmful, true);
  fixture.state.candidates[0] =
      std::bit_cast<VS::Battle::Ai::ActionCandidateRecord>(
          candidate.RawWords());
  fixture.state.relations[3].classification = 3;
  fixture.SetAiFlags(42, 0x8000);
  fixture.CaptureRoster();
  // Perception decays a relation after the frame capture and before readiness.
  fixture.state.relations[3].classification = 1;
  CHECK(VS::Battle::Ai::RefreshLiveActionCandidateReadiness(
            fixture.frame, &fixture.state) == true);
  CHECK(fixture.state.candidates[0].weight == 0);
  CHECK(fixture.state.candidate_count == 0);
  CHECK(fixture.state.action_status == 3);
}

TEST_CASE("Native actor capture preserves explicit caller-managed records",
          "[ai][planning][ai-owned-binding-capture]") {
  VerticalMovementFixture fixture;
  VS::Battle::Ai::FrameContext frame;
  VS::Battle::Ai::ActorAiState caller{};
  frame.actors[3] = &caller;
  VS::Battle::Ai::CaptureLiveFrameActorBindings(
      frame, VS::Battle::Ai::LiveActorStateStore());
  CHECK(frame.Actor(1) == &fixture.state);
  CHECK(frame.Actor(3) == &caller);
}

TEST_CASE(
    "Native actor capture uses its supplied store rather than the live store",
    "[ai][planning][ai-owned-binding-capture]") {
  VerticalMovementFixture fixture;
  const auto identity = VS::Actors::LiveActorIdentity(&fixture.actor);
  VS::Battle::Ai::ActorStateStore supplied;
  const auto created = supplied.Create(identity);
  if (!created) throw std::runtime_error(created.error());
  REQUIRE(VS::Actors::UnbindLiveActorAiState(identity, &fixture.state));
  REQUIRE(VS::Actors::BindLiveActorAiState(identity, *created));
  VS::Battle::Ai::FrameContext frame;
  VS::Battle::Ai::CaptureLiveFrameActorBindings(frame, supplied);
  CHECK(frame.Actor(1) == *created);
  CHECK(frame.actors[1] != &fixture.state);
  REQUIRE(VS::Actors::UnbindLiveActorAiState(identity, *created));
  REQUIRE(VS::Actors::BindLiveActorAiState(identity, &fixture.state));
}

TEST_CASE("Native actor recapture clears retired bound records",
          "[ai][planning][ai-owned-binding-capture]") {
  VerticalMovementFixture fixture;
  VS::Battle::Ai::FrameContext frame;
  VS::Battle::Ai::CaptureLiveFrameActorBindings(
      frame, VS::Battle::Ai::LiveActorStateStore());
  VS::Actors::ResetLiveActorHandles();
  VS::Battle::actors.fill(nullptr);
  VS::Battle::Ai::CaptureLiveFrameActorBindings(
      frame, VS::Battle::Ai::LiveActorStateStore());
  CHECK(frame.Actor(1) == nullptr);
  CHECK_FALSE(frame.actor_bindings[1]);
}

TEST_CASE("Native actor capture refuses AI outside its owning store",
          "[.ai-owned-binding-capture-refusal]") {
  VerticalMovementFixture fixture;
  const auto identity = VS::Actors::LiveActorIdentity(&fixture.actor);
  VS::Battle::Ai::ActorAiState foreign{};
  REQUIRE(VS::Actors::UnbindLiveActorAiState(identity, &fixture.state));
  REQUIRE(VS::Actors::BindLiveActorAiState(identity, &foreign));
  VS::Battle::Ai::FrameContext frame;
  VS::Battle::Ai::CaptureLiveFrameActorBindings(
      frame, VS::Battle::Ai::LiveActorStateStore());
  FAIL("A native capture accepted AI outside its owner");
}

TEST_CASE("Roster target AI captures the native owned state",
          "[ai][planning][ai-owned-target-capture]") {
  VerticalMovementFixture fixture;
  VS::Battle::Ai::FrameContext frame;
  VS::Battle::Ai::CaptureLiveFrameActorBindings(
      frame, VS::Battle::Ai::LiveActorStateStore());
  fixture.state.low_hp = 1;
  fixture.state.max_spell_cost = 73;
  fixture.state.relations[3].classification = 3;
  const auto roster = VS::Battle::Ai::CaptureLiveFrameRoster(
      frame, VS::Battle::Ai::LiveActorStateStore());
  REQUIRE(roster);
  const auto& target = roster->inputs.target_ai[1];
  if (!target) {
    FAIL("Owned target AI must be captured");
    return;
  }
  CHECK(target->low_hp == 1);
  CHECK(target->max_spell_cost == 73);
  CHECK(target->classifications[3] == 3);
}

TEST_CASE("Target AI refresh captures updated owned state",
          "[ai][planning][ai-owned-target-capture]") {
  VerticalMovementFixture fixture;
  VS::Battle::Ai::FrameContext frame;
  VS::Battle::Ai::CaptureLiveFrameActorBindings(
      frame, VS::Battle::Ai::LiveActorStateStore());
  frame.roster = VS::Battle::Ai::CaptureLiveFrameRoster(
      frame, VS::Battle::Ai::LiveActorStateStore());
  fixture.state.low_mp = 1;
  VS::Battle::Ai::RefreshLiveFrameTargetAi(
      frame, VS::Battle::Ai::LiveActorStateStore());
  REQUIRE(frame.roster);
  const auto& target = frame.roster->inputs.target_ai[1];
  if (!target) {
    FAIL("Owned target AI must remain available during refresh");
    return;
  }
  CHECK(target->low_mp == 1);
}

TEST_CASE("Roster target AI refuses another store or binding generation",
          "[ai][planning][ai-owned-target-capture]") {
  VerticalMovementFixture fixture;
  VS::Battle::Ai::FrameContext frame;
  VS::Battle::Ai::CaptureLiveFrameActorBindings(
      frame, VS::Battle::Ai::LiveActorStateStore());
  const auto identity = VS::Actors::LiveActorIdentity(&fixture.actor);
  VS::Battle::Ai::ActorStateStore other;
  auto* source = &VS::Battle::Ai::LiveActorStateStore();
  SECTION("Another store owns its own record for this identity") {
    REQUIRE(other.Create(identity));
    source = &other;
  }
  SECTION("The same native AI address was unbound and rebound") {
    REQUIRE(VS::Actors::UnbindLiveActorAiState(identity, &fixture.state));
    REQUIRE(VS::Actors::BindLiveActorAiState(identity, &fixture.state));
  }
  const auto roster = VS::Battle::Ai::CaptureLiveFrameRoster(frame, *source);
  REQUIRE_FALSE(roster);
  CHECK(roster.error() ==
        "AI target capture requires its captured owned actor");
}

TEST_CASE("Roster target AI never borrows a retired owner's successor",
          "[ai][planning][ai-owned-target-capture]") {
  VerticalMovementFixture fixture;
  VS::Battle::Ai::FrameContext frame;
  VS::Battle::Ai::CaptureLiveFrameActorBindings(
      frame, VS::Battle::Ai::LiveActorStateStore());
  auto& successor = fixture.InstallState();
  successor.low_hp = 1;
  const auto retired = VS::Battle::Ai::CaptureLiveFrameRoster(
      frame, VS::Battle::Ai::LiveActorStateStore());
  REQUIRE(retired);
  CHECK_FALSE(retired->inputs.target_ai[1]);
  VS::Battle::Ai::CaptureLiveFrameActorBindings(
      frame, VS::Battle::Ai::LiveActorStateStore());
  const auto rebound = VS::Battle::Ai::CaptureLiveFrameRoster(
      frame, VS::Battle::Ai::LiveActorStateStore());
  REQUIRE(rebound);
  const auto& target = rebound->inputs.target_ai[1];
  if (!target) {
    FAIL("A fresh capture must resolve the successor");
    return;
  }
  CHECK(target->low_hp == 1);
}

TEST_CASE("Frame target AI refresh keeps the captured roster",
          "[ai][planning][query-context][issue-57]") {
  CandidateFrameFixture fixture;
  REQUIRE(fixture.HasCapturedTargetInputs());
  fixture.peer.low_mp = 1;
  fixture.peer.max_spell_cost = 0;
  fixture.peer.relations[1].classification = 3;
  fixture.enemy_stats.current_hp = 1;
  VS::Battle::Ai::RefreshLiveFrameTargetAi(
      fixture.frame, VS::Battle::Ai::LiveActorStateStore());
  REQUIRE(fixture.frame.roster);
  CheckRefreshedTargetRoster(fixture.frame.roster->inputs);
  fixture.frame.actors[3] = nullptr;
  VS::Battle::Ai::RefreshLiveFrameTargetAi(
      fixture.frame, VS::Battle::Ai::LiveActorStateStore());
  REQUIRE(fixture.frame.roster);
  CHECK_FALSE(fixture.frame.roster->inputs.target_ai[3]);
}

TEST_CASE(
    "Native candidate readiness promotes first survivor without compaction",
    "[ai][planning][candidate-readiness-live]") {
  ReadinessFixture fixture;
  fixture.state.candidate_count = 3;
  fixture.state.candidates[0].weight = 0;
  fixture.state.candidates[1].weight = 0;
  fixture.CaptureRoster();
  CHECK(VS::Battle::Ai::RefreshLiveActionCandidateReadiness(
            fixture.frame, &fixture.state) == true);
  CHECK(fixture.state.candidate_order[0] == &fixture.state.candidates[2]);
  CHECK(fixture.state.candidate_order[1] == &fixture.state.candidates[1]);
  CHECK(fixture.state.candidate_order[2] == &fixture.state.candidates[2]);
  CHECK(fixture.state.candidate_count == 3);
  CHECK(fixture.state.plan_mode == 1);
  CHECK(fixture.state.action_status == 1);
}

TEST_CASE("Native candidate readiness empty status checks actual hostile links",
          "[ai][planning][candidate-readiness-live]") {
  ReadinessFixture fixture;
  fixture.state.candidate_count = 0;
  fixture.hostile.id = 4;
  fixture.state.relations[4].classification = 3;
  REQUIRE(VS::Actors::InstallLiveActorInstance(
              0, &fixture.hostile, VS::Actors::ActorShape::kEquipped) !=
          VS::Actors::SpawnedActor::kNone);
  fixture.CaptureRoster();
  CHECK(VS::Battle::Ai::RefreshLiveActionCandidateReadiness(
            fixture.frame, &fixture.state) == false);
  CHECK(fixture.state.action_status == 2);
  fixture.state.relations[4].classification = 2;
  CHECK(VS::Battle::Ai::RefreshLiveActionCandidateReadiness(
            fixture.frame, &fixture.state) == false);
  CHECK(fixture.state.action_status == 3);
  fixture.hostile.next = VS::Actors::LiveActorIdentity(&fixture.hostile);
  fixture.CaptureRoster();
  CHECK_FALSE(VS::Battle::Ai::RefreshLiveActionCandidateReadiness(
      fixture.frame, &fixture.state));
}

TEST_CASE("Native candidate readiness refuses a retired room frame",
          "[ai][planning][candidate-readiness-live]") {
  ReadinessFixture fixture;
  fixture.state.candidate_count = 0;
  fixture.hostile.id = 4;
  fixture.state.relations[4].classification = 3;
  REQUIRE(VS::Actors::InstallLiveActorInstance(
              0, &fixture.hostile, VS::Actors::ActorShape::kEquipped) !=
          VS::Actors::SpawnedActor::kNone);
  fixture.CaptureRoster();
  const auto expected = fixture.state;
  ++fixture.frame.room_generation;
  CHECK_FALSE(VS::Battle::Ai::RefreshLiveActionCandidateReadiness(
      fixture.frame, &fixture.state));
  using StateBytes = std::array<std::byte, sizeof(fixture.state)>;
  CHECK((std::bit_cast<StateBytes>(fixture.state) ==
         std::bit_cast<StateBytes>(expected)));
}

TEST_CASE("Native candidate readiness refuses a retired roster actor",
          "[ai][planning][candidate-readiness-live]") {
  ReadinessFixture fixture;
  fixture.state.candidate_count = 0;
  fixture.hostile.id = 4;
  fixture.state.relations[4].classification = 3;
  REQUIRE(VS::Actors::InstallLiveActorInstance(
              0, &fixture.hostile, VS::Actors::ActorShape::kEquipped) !=
          VS::Actors::SpawnedActor::kNone);
  fixture.CaptureRoster();
  const auto expected = fixture.state;
  VS::Actors::ResetLiveActorHandles();
  CHECK_FALSE(VS::Battle::Ai::RefreshLiveActionCandidateReadiness(
      fixture.frame, &fixture.state));
  using StateBytes = std::array<std::byte, sizeof(fixture.state)>;
  CHECK((std::bit_cast<StateBytes>(fixture.state) ==
         std::bit_cast<StateBytes>(expected)));
}

TEST_CASE("Candidate readiness retains its original module address",
          "[ai][planning][candidate-readiness-live]") {
  const auto symbols = VS::Content::ModuleSymbols();
  CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                          0x800D85D8) ==
        reinterpret_cast<const void*>(
            &VS::Battle::Ai::RefreshActionCandidateReadinessEntry));
}

TEST_CASE("Native candidate readiness refuses absent malformed and short state",
          "[ai][planning][candidate-readiness-live]") {
  ReadinessFixture fixture;
  fixture.CaptureRoster();
  CHECK_FALSE(VS::Battle::Ai::RefreshLiveActionCandidateReadiness(fixture.frame,
                                                                  nullptr));
  fixture.state.candidate_count = 17;
  CHECK_FALSE(VS::Battle::Ai::RefreshLiveActionCandidateReadiness(
      fixture.frame, &fixture.state));
  fixture.state.candidate_count = 1;
  fixture.state.candidate_order[0] = nullptr;
  CHECK_FALSE(VS::Battle::Ai::RefreshLiveActionCandidateReadiness(
      fixture.frame, &fixture.state));
  std::array<std::byte, 4096> arena{};
  VS::Core::Memory::ScopedLiveGameHeap heap(arena);
  auto* state = VS::Core::Memory::AllocateLiveFromLowEnd(16);
  REQUIRE(state != nullptr);
  CHECK_FALSE(VS::Battle::Ai::RefreshLiveActionCandidateReadiness(
      fixture.frame, static_cast<VS::Battle::Ai::ActorAiState*>(state)));
}

TEST_CASE("AI target memory leaves empty and negative candidate sets untouched",
          "[ai][planning][target-memory]") {
  TargetMemoryFixture fixture(0);
  fixture.state.candidate_count = GENERATE(-1, 0);
  fixture.state.candidate_order[0] = nullptr;
  const auto expected = fixture.Bytes();
  fixture.Remember();
  CHECK(fixture.Bytes() == expected);
}

TEST_CASE("AI target memory preserves the original nonzero settings guard",
          "[ai][planning][target-memory]") {
  TargetMemoryFixture fixture(15);
  fixture.state.target_memory_disabled = static_cast<char>(GENERATE(1, 255));
  fixture.state.candidate_count = GENERATE(1, 16);
  fixture.state.candidate_order[0] = nullptr;
  const auto expected = fixture.Bytes();
  fixture.Remember();
  CHECK(fixture.Bytes() == expected);
}

TEST_CASE("AI target forgetting writes only the negative previous tile",
          "[ai][planning][target-forget-live]") {
  const int fill = GENERATE(0x00, 0x5A, 0xFF);
  VS::Battle::Ai::ActorAiState state{};
  std::memset(&state, fill, sizeof(state));
  std::array<std::byte, sizeof(state)> expected{};
  std::memcpy(expected.data(), &state, expected.size());
  std::memset(
      expected.data() + offsetof(VS::Battle::Ai::ActorAiState, previous_tile),
      0xFF, sizeof(state.previous_tile));
  VS::Battle::Ai::ForgetLiveAiActionTarget(&state);
  std::array<std::byte, sizeof(state)> actual{};
  std::memcpy(actual.data(), &state, actual.size());
  CHECK(actual == expected);
  CHECK(state.previous_tile == -1);
}

TEST_CASE("AI target forgetting keeps the remembered destination and lifetime",
          "[ai][planning][target-forget-live]") {
  TargetMemoryFixture fixture(5);
  fixture.state.tile.word = 0x00430201;
  fixture.Remember();
  REQUIRE(fixture.state.previous_tile == static_cast<int>(0x05430201));
  auto expected = fixture.Bytes();
  std::memset(
      expected.data() + offsetof(VS::Battle::Ai::ActorAiState, previous_tile),
      0xFF, sizeof(fixture.state.previous_tile));
  VS::Battle::Ai::ForgetLiveAiActionTarget(&fixture.state);
  CHECK(fixture.Bytes() == expected);
  CHECK(fixture.state.previous_tile == -1);
  CHECK(fixture.state.remembered_target_tile == 0xA1B2C3D4u);
  CHECK(fixture.state.target_memory_frames == 900);
}

static_assert(offsetof(VS::Battle::Ai::BlockedRecoveryView, is_stuck) ==
              offsetof(VS::Battle::Ai::ActorAiState, is_stuck));
static_assert(offsetof(VS::Battle::Ai::BlockedRecoveryView, opaque_1c) ==
              offsetof(VS::Battle::Ai::ActorAiState, holds_stall_tile));
static_assert(offsetof(VS::Battle::Ai::BlockedRecoveryView, tile) ==
              offsetof(VS::Battle::Ai::ActorAiState, tile));
static_assert(offsetof(VS::Battle::Ai::BlockedRecoveryView, previous_tile) ==
              offsetof(VS::Battle::Ai::ActorAiState, previous_tile));
static_assert(offsetof(VS::Battle::Ai::BlockedRecoveryView, detour_step) ==
              offsetof(VS::Battle::Ai::ActorAiState, detour_step));
static_assert(sizeof(VS::Battle::Ai::BlockedRecoveryView) <=
              sizeof(VS::Battle::Ai::ActorAiState));

TEST_CASE("Blocked movement forgets its target after exhausting detours",
          "[ai][movement][target-forget-live]") {
  VS::Battle::Ai::FrameContext frame;
  VS::Battle::Ai::SceneStateStore scene;
  VS::Battle::Ai::CaptureFrameArenaInputs(frame, scene);
  VS::Battle::Ai::ActorAiState state{};
  auto* view = reinterpret_cast<VS::Battle::Ai::BlockedRecoveryView*>(&state);
  view->tile.word = 0x00120034;
  view->previous_tile.word = 0x05120034;
  view->opaque_1c = 7;
  view->detour_step = static_cast<std::uint8_t>(GENERATE(5, 255));
  std::array<std::byte, sizeof(state)> expected{};
  std::memcpy(expected.data(), &state, expected.size());
  expected[offsetof(VS::Battle::Ai::ActorAiState, is_stuck)] = std::byte{1};
  expected[offsetof(VS::Battle::Ai::ActorAiState, holds_stall_tile)] =
      std::byte{0};
  expected[offsetof(VS::Battle::Ai::ActorAiState, detour_step)] = std::byte{0};
  std::memset(
      expected.data() + offsetof(VS::Battle::Ai::ActorAiState, previous_tile),
      0xFF, sizeof(state.previous_tile));
  const int result = VS::Battle::Ai::TryRecoverLiveBlockedMovement(frame, view);
  std::array<std::byte, sizeof(state)> actual{};
  std::memcpy(actual.data(), &state, actual.size());
  CHECK(result == 0);
  CHECK(actual == expected);
}

TEST_CASE("AI target forgetting retains its original module address",
          "[ai][planning][target-forget-live]") {
  const auto symbols = VS::Content::ModuleSymbols();
  CHECK(
      VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                        0x800E4CE8) ==
      reinterpret_cast<const void*>(&VS::Battle::Ai::ForgetLiveAiActionTarget));
}

namespace {
using VS::Battle::Ai::ActorAiState;
constexpr std::size_t kSlotBytes = sizeof(ActorAiState::action_slots);
using SlotBytes = std::array<std::byte, kSlotBytes>;

SlotBytes SlotBytesOf(const VS::Battle::Ai::ActorAiState& state) {
  SlotBytes bytes{};
  std::memcpy(bytes.data(), &state.action_slots, bytes.size());
  return bytes;
}

// Action 42 as a radial category-14 action reaching 96 units.
void DefineMetadataAction(unsigned type, VS::Content::ActionRule& native) {
  VS::Content::ActionRule cleared;
  cleared.id = native.id;
  cleared.name = native.name;
  native = std::move(cleared);
  native.kind = static_cast<std::uint8_t>(type);
  native.category.policy =
      VS::Content::ActionCategoryPolicy::kDirectLimbOrObject;
  native.cost = 30;
  native.range = {{1, 0, 4}, 1, 0};
  native.area.extent[1] = 3;
  native.behavior = 0x2000;
}
}  // namespace

TEST_CASE("A native spell retains its MP threshold in the live AI state",
          "[action-metadata-live][wide-cost]") {
  PlanningAdvanceFixture fixture;
  auto& action = fixture.Action(42);
  DefineMetadataAction(1, action);
  action.cost = 70000;
  fixture.catalogs.Publish();
  VS::Battle::Ai::BuildLiveAiActionMetadata(&fixture.state);
  CHECK(fixture.state.max_spell_cost == 70000);
  VS::Battle::Ai::ActorResources resources{};
  resources.mp = 69999;
  resources.max_mp = 70000;
  CHECK(VS::Battle::Ai::RefreshAiResourceRestrictions(
            resources, fixture.state.max_spell_cost)
            .low_mp);
  resources.mp = 70000;
  CHECK_FALSE(VS::Battle::Ai::RefreshAiResourceRestrictions(
                  resources, fixture.state.max_spell_cost)
                  .low_mp);
}

TEST_CASE("AI action metadata writes the typed slot fields and keeps the rest",
          "[ai][planning][action-metadata-live]") {
  const int fill = GENERATE(0x00, 0xA5, 0xFF);
  const unsigned type = GENERATE(0u, 1u);
  PlanningAdvanceFixture fixture;
  fixture.room.allows_non_spell_actions = 1;
  DefineMetadataAction(type, fixture.Action(42));
  fixture.catalogs.Publish();
  std::memset(&fixture.state.action_slots, fill,
              sizeof(fixture.state.action_slots));
  fixture.state.max_spell_cost = 10;
  VS::Battle::Ai::ActorAiState expected = fixture.state;
  for (auto& row : expected.action_slots) {
    for (auto& slot : row) {
      slot.excludes_self = 1;
      slot.kind = 2;
      slot.long_range = 0;
      slot.special = type == 0 ? 1u : 0u;
      slot.radius = 96;
      slot.range_squared = 96 * 96;
    }
  }
  VS::Battle::Ai::BuildLiveAiActionMetadata(&fixture.state);
  CHECK(SlotBytesOf(fixture.state) == SlotBytesOf(expected));
  CHECK(fixture.state.max_spell_cost == (type == 1 ? 30 : 10));
  const auto& slot = fixture.state.action_slots[3][2];
  CHECK(slot.reserved0_bit0 == (fill & 1u));
  CHECK(slot.ignores_obstruction == ((fill >> 2) & 1u));
  CHECK(slot.usable == ((fill >> 7) & 1u));
  CHECK(slot.reserved3_bit0 == static_cast<unsigned>(fill));
}

TEST_CASE("AI metadata uses a native action category's targeting policy",
          "[ai][planning][action-metadata-live][action-category-catalog]") {
  PlanningAdvanceFixture fixture;
  fixture.room.allows_non_spell_actions = 1;
  auto& action = fixture.Action(42);
  DefineMetadataAction(0, action);
  action.category.native_id = "action-category.reach-hostiles";
  fixture.catalogs.categories.native_rules.emplace(
      action.category.native_id,
      VS::Content::ActionCategoryRule{.needs_target_selection = true,
                                      .area_target = true,
                                      .targets_body_parts = true,
                                      .target_kinds = 4});
  fixture.catalogs.Publish();
  VS::Battle::Ai::BuildLiveAiActionMetadata(&fixture.state);
  const auto& slot = fixture.state.action_slots[2][1];
  CHECK(slot.excludes_self == 1);
  CHECK(slot.ignores_obstruction == 1);
  CHECK(slot.kind == static_cast<unsigned>(
                         VS::Battle::Ai::CandidateEnumerationKind::kAimed));
  CHECK(slot.special == 0);
}

TEST_CASE("AI action metadata reads weapon ranges from the actor's stats",
          "[ai][planning][action-metadata-live]") {
  PlanningAdvanceFixture fixture;
  auto& rule = fixture.Action(42);
  DefineMetadataAction(0, rule);
  rule.range.extent[0] = 255;
  rule.behavior = 0;
  fixture.catalogs.Publish();
  fixture.stats.current_range_z = 4;
  fixture.stats.current_attack_shape = 1;
  VS::Battle::Ai::BuildLiveAiActionMetadata(&fixture.state);
  CHECK(fixture.state.action_slots[0][0].range_squared == 96 * 96);
  CHECK(fixture.state.action_slots[5][3].range_squared == 96 * 96);
  CHECK(fixture.state.action_slots[0][0].radius == 0);
  CHECK(fixture.state.action_slots[0][0].special == 0);
}

TEST_CASE("AI action metadata only sets the player's threshold",
          "[ai][planning][action-metadata-live]") {
  VS::Battle::Ai::ActorAiState state{};
  std::memset(&state.action_slots, 0x5A, sizeof(state.action_slots));
  state.actor_id = 0;
  state.stats = nullptr;
  const SlotBytes slots = SlotBytesOf(state);
  VS::Battle::Ai::BuildLiveAiActionMetadata(&state);
  CHECK(state.max_spell_cost == 1);
  CHECK(SlotBytesOf(state) == slots);
}

TEST_CASE("AI action metadata retains its original module address",
          "[ai][planning][action-metadata-live]") {
  const auto symbols = VS::Content::ModuleSymbols();
  CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                          0x800E5710) ==
        reinterpret_cast<const void*>(
            &VS::Battle::Ai::BuildLiveAiActionMetadata));
}

TEST_CASE("AI candidates copy the complete record including overlapping input",
          "[ai][planning]") {
  const auto source_offset = GENERATE(0, 4);
  const auto destination_offset = GENERATE(0, 4, 8);
  alignas(VS::Battle::Ai::ActionCandidateRecord) std::array<unsigned char, 32>
      bytes{};
  for (std::size_t index = 0; index < bytes.size(); ++index) {
    bytes[index] = static_cast<unsigned char>(index + 1);
  }
  auto expected = bytes;
  std::memmove(expected.data() + destination_offset,
               expected.data() + source_offset, 20);
  VS::Battle::Ai::CopyLiveActionCandidate(
      reinterpret_cast<VS::Battle::Ai::ActionCandidateRecord*>(
          bytes.data() + destination_offset),
      reinterpret_cast<VS::Battle::Ai::ActionCandidateRecord*>(bytes.data() +
                                                               source_offset));
  CHECK(bytes == expected);
}

TEST_CASE(
    "AI append owns complete candidates and marks exact target/action pairs",
    "[ai][planning]") {
  PlanningFixture fixture;
  VS::Battle::Ai::ActionCandidateRecord candidate{};
  candidate.target_id = 15;
  candidate.action = 255;
  candidate.weight = 23;
  candidate.threshold = 0xCAFE;
  for (int index = 0; index < 16; ++index) {
    candidate.opaque0 = index - 5;
    VS::Battle::Ai::AppendLiveActionCandidate(&fixture.state, &candidate,
                                              fixture.planning);
    REQUIRE(fixture.state.candidate_count == index + 1);
    CHECK(fixture.state.candidate_order[index] ==
          &fixture.state.candidates[index]);
    CHECK(std::memcmp(&fixture.state.candidates[index], &candidate,
                      sizeof(candidate)) == 0);
  }
  CHECK(fixture.planning.exclusions[15].contains(255));
  candidate.target_id = 9;
  candidate.action = 81;
  VS::Battle::Ai::AppendLiveActionCandidate(&fixture.state, &candidate,
                                            fixture.planning);
  CHECK(fixture.state.candidate_count == 16);
  CHECK_FALSE(fixture.planning.exclusions[9].contains(81));
}

TEST_CASE("AI rejects zero-weight candidates without side effects",
          "[ai][planning]") {
  PlanningFixture fixture;
  VS::Battle::Ai::ActionCandidateRecord candidate{};
  candidate.target_id = 3;
  candidate.action = 42;
  VS::Battle::Ai::AppendLiveActionCandidate(&fixture.state, &candidate,
                                            fixture.planning);
  CHECK(fixture.state.candidate_count == 0);
  CHECK_FALSE(fixture.planning.exclusions[3].contains(42));
}

TEST_CASE(
    "AI ranking uses signed priorities and the original midpoint partition",
    "[ai][planning]") {
  VS::Battle::Ai::ActionPlanView plan{};
  const std::array<int, 6> scores{2, -3, 2, 9, 9, 0};
  const std::array<int, 6> expected{4, 3, 2, 0, 5, 1};
  plan.candidate_count = static_cast<int>(scores.size());
  for (std::size_t index = 0; index < scores.size(); ++index) {
    plan.candidates[index].score = scores[index];
    plan.candidate_order[index] = &plan.candidates[index];
  }
  VS::Battle::Ai::SortLiveActionCandidates(&plan);
  for (std::size_t index = 0; index < expected.size(); ++index) {
    CHECK(plan.candidate_order[index] == &plan.candidates[expected[index]]);
  }
}

TEST_CASE(
    "AI ranking lifecycle produces, consumes, resets and repeats real plans",
    "[ai][planning][pointer-sort]") {
  PlanningFixture fixture;
  auto saved_actor = VS::Battle::actors[0];
  VS::Battle::Actor listed{};
  listed.id = 3;
  VS::Battle::actors[0] = &listed;
  fixture.frame.room_generation =
      VS::Battle::Ai::CaptureLiveFrameContinuation().room_generation;
  fixture.frame.planning_actors =
      VS::Battle::Ai::CaptureLiveFramePlanningActors();
  auto& state = fixture.state;
  auto& plan = reinterpret_cast<VS::Battle::Ai::ActionPlanView&>(state);
  const std::array<int, 6> scores{2, -3, 2, 9, 9, 0};
  const std::array<std::size_t, 6> expected{4, 3, 2, 0, 5, 1};

  for (int entry = 0; entry < 2; ++entry) {
    CAPTURE(entry);
    AppendScoredCandidates(fixture, scores);
    REQUIRE(state.candidate_count == 6);
    VS::Battle::Ai::SortLiveActionCandidates(&plan);
    for (std::size_t index = 0; index < expected.size(); ++index) {
      CHECK(state.candidate_order[index] == &state.candidates[expected[index]]);
    }

    // state.actorId == 0 takes the planner's real reset-only path.
    state.actor_id = 0;
    VS::Battle::Ai::BuildLiveActorActionPlan(fixture.frame, &state,
                                             fixture.planning);
    state.actor_id = 1;
    CHECK(state.candidate_count == 0);
    for (std::size_t index = 0; index < scores.size(); ++index) {
      CHECK_FALSE(fixture.planning.exclusions[3].contains(40 + index));
    }
  }
  VS::Battle::actors[0] = saved_actor;
}

TEST_CASE("AI ranking producer refuses zero weights and a full candidate list",
          "[ai][planning][pointer-sort]") {
  PlanningFixture fixture;
  auto& state = fixture.state;
  VS::Battle::Ai::ActionCandidateRecord candidate{};
  candidate.target_id = 3;
  candidate.action = 42;
  VS::Battle::Ai::AppendLiveActionCandidate(&state, &candidate,
                                            fixture.planning);
  CHECK(state.candidate_count == 0);
  CHECK_FALSE(fixture.planning.exclusions[3].contains(42));

  candidate.weight = 1;
  for (int index = 0; index < 16; ++index) {
    candidate.opaque0 = index;
    VS::Battle::Ai::AppendLiveActionCandidate(&state, &candidate,
                                              fixture.planning);
  }
  REQUIRE(state.candidate_count == 16);
  const auto ordered = state.candidate_order;
  candidate.opaque0 = 99;
  VS::Battle::Ai::AppendLiveActionCandidate(&state, &candidate,
                                            fixture.planning);
  CHECK(state.candidate_count == 16);
  CHECK(state.candidate_order == ordered);
}

TEST_CASE("AI simulated stat deltas clamp add and subtract at real bounds",
          "[ai][planning]") {
  const int operation = GENERATE(0, 1, 2, 3);
  int16_t current = 50;
  int16_t maximum = 100;
  VS::Battle::Ai::ApplyLiveSimulatedStatDelta(&current, &maximum, 20,
                                              operation);
  CHECK(current == (operation == 2 ? 70 : 30));
  VS::Battle::Ai::ApplyLiveSimulatedStatDelta(&current, &maximum, 1000,
                                              operation);
  CHECK(current == (operation == 2 ? 100 : 0));
  CHECK(maximum == 100);
}

TEST_CASE("AI planning snapshots copy only the simulation stat ranges",
          "[ai][planning]") {
  VS::Battle::ActorStats source{};
  source.current_hp = 40000;
  source.ResizeBodyParts(7);
  source.limbs.back().hp = 50000;
  source.limbs.back().display_name = "seventh";
  VS::Battle::ActorStats destination{};
  destination.ResizeBodyParts(7);
  destination.weapon.current_dp = 321;
  destination.risk = 42;
  auto expected = source;
  expected.weapon.current_dp = destination.weapon.current_dp;
  expected.risk = destination.risk;
  VS::Battle::Ai::CopyLivePlanningActorStats(&source, &destination);
  CHECK(destination == expected);
  destination.limbs.back().hp = 1;
  CHECK(source.limbs.back().hp == 50000);
}

TEST_CASE("AI action usability applies resource thresholds to every limb slot",
          "[ai][planning]") {
  const int type = GENERATE(0, 1, 2, 3, 4, 5, 6, 7);
  const int row = GENERATE(0, 1, 2, 3, 4, 5);
  const int column = GENERATE(0, 1, 2, 3);
  PlanningFixture fixture;
  fixture.stats.limbs[row].hp = 2;
  fixture.stats.limb_actions[row][column].action_id = 42;
  auto& slot = fixture.state.action_slots[row][column];
  slot = std::bit_cast<VS::Battle::Ai::ActionSlotMetadataRecord>(
      std::array<uint32_t, 2>{0xA5CAFE13, 0xDEADBEAF});
  auto& action = fixture.Action(42);
  action.kind = static_cast<std::uint8_t>(type);
  action.cost = 10;
  fixture.catalogs.Publish();
  fixture.stats.current_hp = 59;
  fixture.stats.current_mp = 9;
  fixture.stats.weapon.current_pp = 9;
  CHECK(VS::Battle::Ai::RefreshLiveAiActionUsability(&fixture.state, row,
                                                     column) ==
        !(type == 1 || type == 3 || type == 4));
  fixture.stats.current_hp = 60;
  fixture.stats.current_mp = 10;
  fixture.stats.weapon.current_pp = 10;
  CHECK(VS::Battle::Ai::RefreshLiveAiActionUsability(&fixture.state, row,
                                                     column));
  CHECK(slot.usable == 1);
  CHECK(std::bit_cast<std::array<uint32_t, 2>>(slot) ==
        std::array<uint32_t, 2>{0xA5CAFE93, 0xDEADBEAF});
}

TEST_CASE("AI action usability applies status and damaged-limb restrictions",
          "[ai][planning]") {
  const auto type = GENERATE(0, 1, 2, 3, 4, 5, 6, 7);
  PlanningFixture fixture;
  fixture.Action(42).kind = static_cast<std::uint8_t>(type);
  fixture.catalogs.Publish();
  fixture.stats.statuses = 0x2000;
  CHECK(VS::Battle::Ai::RefreshLiveAiActionUsability(&fixture.state, 2, 1) ==
        (type == 1 || type == 2));
  fixture.stats.statuses = 0;
  fixture.stats.limbs[2].hp = 1;
  CHECK_FALSE(
      VS::Battle::Ai::RefreshLiveAiActionUsability(&fixture.state, 2, 1));
  CHECK(fixture.state.action_slots[2][1].usable == 0);
}

TEST_CASE(
    "AI resource conditions use unsigned halves and the actual status mask",
    "[ai][planning]") {
  PlanningFixture fixture;
  fixture.state.max_spell_cost = 10;
  fixture.stats.current_hp = 49;
  fixture.stats.current_mp = 9;
  fixture.stats.statuses = 0x90000;
  VS::Battle::Ai::RefreshLiveAiResourceRestrictions(&fixture.state);
  CHECK(fixture.state.reserved10[0] == 0);
  CHECK(fixture.state.reserved10[1] == 1);
  CHECK(fixture.state.reserved10[2] == 1);
  fixture.stats.current_hp = 50;
  fixture.stats.current_mp = 50;
  fixture.stats.statuses = 0x1000;
  VS::Battle::Ai::RefreshLiveAiResourceRestrictions(&fixture.state);
  CHECK(fixture.state.reserved10[0] == 1);
  CHECK(fixture.state.reserved10[1] == 0);
  CHECK(fixture.state.reserved10[2] == 0);
  fixture.state.max_spell_cost = 0;
  VS::Battle::Ai::RefreshLiveAiResourceRestrictions(&fixture.state);
  CHECK(fixture.state.reserved10[0] == 0);
}

namespace {
// Asks whether the slot 2/1 action may affect actor 3.
struct EligibilityFixture : ReadinessFixture {
  VS::Battle::Ai::ActionCandidateRecord candidate{};

  EligibilityFixture() {
    candidate.row = 2;
    candidate.column = 1;
    candidate.action = 42;
  }
  bool Affects() {
    return VS::Battle::Ai::CanLiveAiActionAffectActor(frame, &state, &candidate,
                                                      3);
  }
  // Relations and peer resource flags are read from the frame's roster.
  bool CaptureAndAffects() {
    CaptureRoster();
    return Affects();
  }
  void SetPeerMp(std::int16_t mp) {
    stats.current_mp = mp;
    VS::Battle::Ai::RefreshLiveAiResourceRestrictions(&peer);
  }
};
}  // namespace

TEST_CASE(
    "AI target eligibility observes relations, condition masks and self "
    "restrictions",
    "[ai][planning][issue-57]") {
  EligibilityFixture fixture;
  auto& options = fixture.candidate.options;
  fixture.state.relations[3].classification = 2;
  CHECK(fixture.CaptureAndAffects());
  options.opaque0_bit4 = 1;
  CHECK_FALSE(fixture.CaptureAndAffects());
  fixture.state.relations[3].classification = 3;
  CHECK(fixture.CaptureAndAffects());
  options.opaque0_bit4 = 0;
  options.opaque0_bit5 = 1;
  CHECK_FALSE(fixture.CaptureAndAffects());
  fixture.state.relations[3].classification = 2;
  fixture.peer.actor = &fixture.actor;
  fixture.peer.max_spell_cost = 10;
  fixture.SetPeerMp(9);
  fixture.SetAiFlags(42, 0x400);
  CHECK(fixture.CaptureAndAffects());
  fixture.SetPeerMp(50);
  CHECK_FALSE(fixture.CaptureAndAffects());
  // Live changes after the capture wait for the next frame.
  fixture.SetPeerMp(9);
  CHECK_FALSE(fixture.Affects());
  CHECK(fixture.CaptureAndAffects());
}

TEST_CASE(
    "AI movement setup stores the signed maximum step before byte packing",
    "[ai][planning][ai-owned-movement][issue-540]") {
  const std::array<std::array<int, 5>, 8> examples{{
      {8, 12, 8, 12, 12},
      {16, 6, 16, 6, 16},
      {4, 4, 4, 4, 4},
      {0, 255, 0, 255, 255},
      {256, 0, 0, 1, 0},
      {-1, 0, 255, 255, 0},
      {0, -1, 0, 255, 0},
      {-3, -7, 253, 255, 253},
  }};
  const auto index = GENERATE(0, 1, 2, 3, 4, 5, 6, 7);
  const auto& example = examples[index];
  VerticalMovementFixture fixture;
  VS::Battle::Ai::SetLiveActorVerticalMovementSteps(1, example[0], example[1]);
  CHECK(fixture.state.walk_step == example[2]);
  CHECK(fixture.state.run_step == example[3]);
  CHECK(fixture.state.max_range == example[4]);
}

TEST_CASE("AI movement setup leaves a retired owner absent",
          "[ai][planning][ai-owned-movement][issue-540]") {
  VerticalMovementFixture fixture;
  const auto identity = VS::Actors::LiveActorIdentity(&fixture.actor);
  REQUIRE(VS::Actors::UnbindLiveActorAiState(identity, &fixture.state));
  REQUIRE(VS::Battle::Ai::LiveActorStateStore()
              .Retire(identity, &fixture.state)
              .has_value());
  VS::Battle::Ai::SetLiveActorVerticalMovementSteps(1, 4, 8);
  CHECK(VS::Battle::Ai::LiveActorStateStore().Find(identity) == nullptr);
  CHECK(VS::Actors::LiveActorAiState(identity) == nullptr);
}

TEST_CASE("AI sorting covers empty/full lists and signed extremes without RNG",
          "[ai][planning]") {
  const auto count = GENERATE(0, 1, 2, 6, 16);
  const auto pattern = GENERATE(0, 1, 2);
  VS::Battle::Ai::ActionPlanView plan{};
  plan.candidate_count = count;
  const auto random_table = std::to_array(VS::Core::randomShuffleTable);
  const auto random_index = VS::Core::randomShuffleIndex;
  const auto interface_random = VS::Core::interfaceRandomState;
  for (int index = 0; index < count; ++index) {
    plan.candidates[index].score =
        pattern == 0 ? index : (pattern == 1 ? -index : 0);
    plan.candidate_order[index] = &plan.candidates[index];
  }
  if (count > 1 && pattern != 2) {
    plan.candidates[0].score = std::numeric_limits<int>::min();
    plan.candidates[count - 1].score = std::numeric_limits<int>::max();
  }
  const auto records = plan.candidates;
  VS::Battle::Ai::SortLiveActionCandidates(&plan);
  for (int index = 1; index < count; ++index) {
    CHECK(plan.candidate_order[index - 1]->score >=
          plan.candidate_order[index]->score);
  }
  CHECK(std::memcmp(records.data(), plan.candidates.data(),
                    sizeof(plan.candidates)) == 0);
  CHECK(std::to_array(VS::Core::randomShuffleTable) == random_table);
  CHECK(VS::Core::randomShuffleIndex == random_index);
  CHECK(VS::Core::interfaceRandomState == interface_random);
}

TEST_CASE("AI resource comparisons retain signed MP/PP and positive 32-bit HP",
          "[ai][planning]") {
  PlanningFixture fixture;
  auto& action = fixture.Action(42);
  action.cost = 10;
  action.kind = 1;
  fixture.catalogs.Publish();
  fixture.stats.current_mp = -1;
  CHECK_FALSE(
      VS::Battle::Ai::RefreshLiveAiActionUsability(&fixture.state, 2, 1));
  fixture.stats.current_mp = 10;
  fixture.stats.statuses = 0x1000;
  CHECK_FALSE(
      VS::Battle::Ai::RefreshLiveAiActionUsability(&fixture.state, 2, 1));
  fixture.stats.statuses = 0;
  action.kind = 4;
  fixture.catalogs.Publish();
  fixture.stats.weapon.current_pp = 9;
  CHECK_FALSE(
      VS::Battle::Ai::RefreshLiveAiActionUsability(&fixture.state, 2, 1));
  fixture.stats.weapon.current_pp = 0xFFFF;
  CHECK(VS::Battle::Ai::RefreshLiveAiActionUsability(&fixture.state, 2, 1));
  action.kind = 3;
  fixture.catalogs.Publish();
  fixture.stats.current_hp = 65535;
  CHECK(VS::Battle::Ai::RefreshLiveAiActionUsability(&fixture.state, 2, 1));
}

TEST_CASE("AI condition status mask rejects only the documented source bits",
          "[ai][planning]") {
  const auto bit =
      GENERATE(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18,
               19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31);
  PlanningFixture fixture;
  fixture.stats.statuses = std::bit_cast<int>(uint32_t{1} << bit);
  VS::Battle::Ai::RefreshLiveAiResourceRestrictions(&fixture.state);
  CHECK(fixture.state.resource_status_restricted ==
        (((uint32_t{1} << bit) & 0xE2B0) != 0));
}
