// Hand-maintained (tools/port/owned.csv).
// Live binding for the battle AI candidate list and planning checks
// (PlanningPrimitives.cpp).
#include "Battle/Ai/PlanningPrimitivesLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/ActorStateLive.hpp"
#include "Actors/Location.hpp"
#include "Battle/Action.hpp"
#include "Battle/ActionPreviewLive.hpp"
#include "Battle/ActionResolution.hpp"
#include "Battle/ActionTable.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActionPlanning.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/ActorStateStore.hpp"
#include "Battle/Ai/AiViews.hpp"
#include "Battle/Ai/ConditionSnapshotBinding.hpp"
#include "Battle/Ai/DecisionPrimitivesLive.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/LiveRequire.hpp"
#include "Battle/Ai/MovementBehaviorLive.hpp"
#include "Battle/Ai/OrbitingBoss.hpp"
#include "Battle/Ai/PlanningWorkspace.hpp"
#include "Battle/Ai/PlanningWorkspaceLive.hpp"
#include "Battle/Ai/RoomAiMap.hpp"
#include "Battle/CombatActionLive.hpp"
#include "Battle/Damage.hpp"
#include "Battle/StatusCatalogLive.hpp"
#include "Battle/TargetingLive.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Core/RandomLive.hpp"
#include "Field/GimmickPlacementLive.hpp"
#include "Field/Gimmicks.hpp"
#include "State/ScriptFlagsLive.hpp"

using VS::Core::Math::SVECTOR;

using VS::Battle::ActionDefinition;
using VS::Battle::ActionRequestRecord;

namespace VS::Battle::Ai {
namespace {
static_assert(sizeof(VS::Battle::Ai::ActionCandidateRecord) ==
              sizeof(ActionCandidate::Words));
static_assert(sizeof(VS::Battle::ActorStats) == kActorStatsRecordBytes);
static_assert(offsetof(VS::Battle::Ai::EngagementData, opaque9) ==
              offsetof(VS::Battle::Actor, command_opcode));
static_assert(offsetof(VS::Battle::Ai::EngagementData, stats) ==
              offsetof(VS::Battle::Actor, stats));
static_assert(offsetof(VS::Battle::ActorStats, current_hp) ==
              kSnapshotVitals.offset);
static_assert(offsetof(VS::Battle::ActorStats, risk) ==
              kSnapshotVitals.offset + kSnapshotVitals.size);
static_assert(offsetof(VS::Battle::ActorStats, walk_speed) ==
              kSnapshotMovement.offset);
static_assert(offsetof(VS::Battle::ActorStats, run_speed) ==
              kSnapshotMovement.offset + 4);
static_assert(offsetof(VS::Battle::ActorStats, movement_class) ==
              kSnapshotMovement.offset + 8);
static_assert(offsetof(VS::Battle::ActorStats, gait_class) ==
              kSnapshotMovement.offset + 9);
static_assert(offsetof(VS::Battle::ActorStats, gait_class) + 1 ==
              kSnapshotMovement.offset + kSnapshotMovement.size);
static_assert(offsetof(VS::Battle::ActorStats, limbs) == kSnapshotLimbs.offset);
static_assert(sizeof(VS::Battle::ActorStats::limbs) == kSnapshotLimbs.size);
static_assert(offsetof(VS::Battle::ActorStats, statuses) ==
              kSnapshotStatuses.offset);
static_assert(std::size(VS::Battle::actionDefinitions) ==
              kActionDefinitionCount);
static_assert(kFrameActorSlots == kCandidateTargetSlots);
static_assert(
    std::tuple_size_v<decltype(VS::Battle::Ai::ActorAiState::candidates)> ==
    kCandidateCapacity);
static_assert(std::tuple_size_v<
                  decltype(VS::Battle::Ai::ActionPlanView::candidate_order)> ==
              kCandidateCapacity);
constexpr int kRestoreOperation = 2;
constexpr int kAimedSimulationMode = 3;
constexpr auto kTargetOffset = offsetof(ReactionRecord, targets);
static_assert(std::tuple_size_v<decltype(ActionRequestRecord::targets)> ==
              kTargetPreviewCapacity);
static_assert(kTargetOffset == offsetof(ActionRequestRecord, targets));
static_assert(sizeof(VS::Battle::Ai::EngagementActor) ==
              sizeof(VS::Battle::HitResult));
static_assert(offsetof(VS::Battle::Ai::EngagementActor, hp) ==
              offsetof(VS::Battle::HitResult, target.hp));
static_assert(offsetof(VS::Battle::Ai::EngagementActor, mp) ==
              offsetof(VS::Battle::HitResult, target.mp));
static_assert(offsetof(VS::Battle::Ai::EngagementActor, added_statuses) ==
              offsetof(VS::Battle::HitResult, remove_statuses));
static_assert(offsetof(VS::Battle::Ai::EngagementActor, removed_statuses) ==
              offsetof(VS::Battle::HitResult, inflict_statuses));
static_assert(offsetof(VS::Battle::Ai::EngagementActor, reserved30) ==
              offsetof(VS::Battle::HitResult, limbs));
static_assert(offsetof(VS::Battle::Ai::EngagementActor, weapon_dp_change) ==
              offsetof(VS::Battle::HitResult, weapon_dp_change));
static_assert(offsetof(VS::Battle::Ai::EngagementActor, armor_dp_change) ==
              offsetof(VS::Battle::HitResult, armor_dp_change));
// func_800DEB10 reads the completed request through func_800DEEA4_t and the
// performer's command argument as two halves (lhu +0x0C, lhu +0x0E).
static_assert(offsetof(VS::Battle::Ai::ReactionRecord, primary_target) ==
              offsetof(ActionRequestRecord, primary_target));
static_assert(offsetof(VS::Battle::Ai::ReactionRecord, target_count) ==
              offsetof(ActionRequestRecord, target_count));
static_assert(offsetof(VS::Battle::Ai::EngagementActor, targets_position) ==
              offsetof(VS::Battle::HitResult, targets_position));
static_assert(offsetof(VS::Battle::Ai::EngagementData, opaque_c) ==
              offsetof(VS::Battle::Actor, command_arg0));
static_assert(offsetof(VS::Battle::Ai::EngagementData, opaque_e) ==
              offsetof(VS::Battle::Actor, command_arg0) +
                  sizeof(std::uint16_t));
static_assert(std::size(VS::Field::gimmickInstances) == kCandidateTargetSlots);

static_assert(sizeof(VS::Battle::Ai::CandidateEntryView) ==
              sizeof(ActionCandidate::Words));
static_assert(offsetof(VS::Battle::Ai::CandidateReadinessView,
                       candidate_count) ==
              offsetof(VS::Battle::Ai::ActorAiState, candidate_count));
static_assert(offsetof(VS::Battle::Ai::CandidateReadinessView,
                       candidate_order) ==
              offsetof(VS::Battle::Ai::ActorAiState, candidate_order));
static_assert(offsetof(VS::Battle::Ai::CandidateReadinessView, action_status) ==
              offsetof(VS::Battle::Ai::ActorAiState, action_status));
static_assert(offsetof(VS::Battle::Ai::CandidateReadinessView, relations) ==
              offsetof(VS::Battle::Ai::ActorAiState, relations));

bool ReadablePlanningBytes(const void* record, std::size_t bytes,
                           std::size_t alignment) {
  if (record == nullptr ||
      reinterpret_cast<std::uintptr_t>(record) % alignment != 0) {
    return false;
  }
  const auto allocation = Core::Memory::LivePayloadContaining(record);
  if (!allocation) {
    return allocation.error() == Core::Memory::HeapError::kOutsideArena;
  }
  const auto offset = reinterpret_cast<std::uintptr_t>(record) -
                      reinterpret_cast<std::uintptr_t>(allocation->data());
  return offset <= allocation->size() && bytes <= allocation->size() - offset;
}

template <class Record>
bool ReadablePlanningRecord(const Record* record) {
  return ReadablePlanningBytes(record, sizeof(Record), alignof(Record));
}

bool OverlappingPlanningBytes(const void* left, std::size_t left_bytes,
                              const void* right, std::size_t right_bytes) {
  const auto left_start = reinterpret_cast<std::uintptr_t>(left);
  const auto right_start = reinterpret_cast<std::uintptr_t>(right);
  return left_start <= right_start ? right_start - left_start < left_bytes
                                   : left_start - right_start < right_bytes;
}

SimulatedActorEffect SimulationEffectOf(
    const VS::Battle::Ai::EngagementActor& entry) {
  return {.actor_id = entry.target_actor,
          .ignored = entry.targets_position != 0,
          .hp = {entry.hp, static_cast<std::uint8_t>(entry.hp_effect)},
          .mp = {entry.mp, static_cast<std::uint8_t>(entry.mp_effect)},
          .weapon_dp = {entry.weapon_dp_change,
                        static_cast<std::uint8_t>(entry.weapon_dp_effect)},
          .shield_dp = {entry.armor_dp_change,
                        static_cast<std::uint8_t>(entry.armor_dp_effect)},
          .statuses_set = entry.added_statuses,
          .statuses_clear = entry.removed_statuses,
          .hit_threshold = entry.hit_threshold};
}

struct SimulationSnapshot {
  const VS::Battle::Ai::ReactionRecord* source = nullptr;
  VS::Battle::Ai::ReactionRecord header{};
  std::size_t bytes = 0;
  std::vector<SimulatedActorEffect> targets;
};

std::optional<SimulationSnapshot> ReadSimulationSnapshot(
    VS::Battle::Ai::ReactionRecord* workspace) {
  if (!ReadablePlanningRecord(workspace)) return std::nullopt;
  SimulationSnapshot result;
  result.source = workspace;
  std::memcpy(&result.header, workspace, sizeof(result.header));
  const auto count = static_cast<std::size_t>(result.header.target_count);
  result.bytes =
      kTargetOffset + count * sizeof(VS::Battle::Ai::EngagementActor);
  if (count > kTargetPreviewCapacity ||
      !ReadablePlanningBytes(workspace, result.bytes,
                             alignof(VS::Battle::Ai::ReactionRecord))) {
    return std::nullopt;
  }
  result.targets.reserve(count);
  const auto* source = reinterpret_cast<const std::byte*>(workspace);
  for (std::size_t index = 0; index < count; ++index) {
    VS::Battle::Ai::EngagementActor entry{};
    std::memcpy(&entry, source + kTargetOffset + index * sizeof(entry),
                sizeof(entry));
    result.targets.push_back(SimulationEffectOf(entry));
  }
  return result;
}

bool RefusePlanning(const char* message) {
  VS::Core::Debugf("ai", "%s", message);
  return false;
}

// The stats records of the battle list the frame captured. A member that has
// retired since the capture, including every member of a retired room, is
// counted instead of read; nullopt is a missing capture or an unreadable row.
struct PlanningStatsRows {
  std::array<PlanningActorStats, kBattleActorSlotCount> rows{};
  std::size_t count = 0;
  std::size_t retired = 0;

  [[nodiscard]] std::span<const PlanningActorStats> Live() const {
    return std::span(rows).first(count);
  }
};

std::optional<PlanningStatsRows> ReadPlanningStatsRows(
    const FrameContext& frame) {
  if (!frame.planning_actors) {
    VS::Core::Debugf("ai", "AI stat rows refused the planning capture: %s",
                     frame.planning_actors.error().c_str());
    return std::nullopt;
  }
  const auto& planning = *frame.planning_actors;
  if (planning.count > planning.entries.size()) return std::nullopt;
  PlanningStatsRows result;
  for (const auto& entry : std::span(planning.entries).first(planning.count)) {
    auto* actor = ResolveLiveFramePlanningActor(frame, entry.actor_id);
    if (actor == nullptr) {
      ++result.retired;
      continue;
    }
    if (!ReadablePlanningRecord(actor) ||
        !ReadablePlanningRecord(actor->stats)) {
      return std::nullopt;
    }
    result.rows.at(result.count++) = {
        .slot = entry.actor_id,
        .bytes = std::as_writable_bytes(
            std::span<VS::Battle::ActorStats, 1>(actor->stats, 1))};
  }
  return result;
}

ActorCondition SimulationConditionOf(const VS::Battle::Ai::ActionTiming& row) {
  return {row.hp,
          row.max_hp,
          row.mp,
          row.max_mp,
          row.statuses,
          row.weapon_dp,
          row.weapon_max_dp,
          row.shield_dp,
          row.shield_max_dp};
}

const VS::Battle::Ai::ActionTiming& ConditionRowOf(
    const VS::Battle::Ai::ActionTiming* rows, int id) {
  Require(rows != nullptr && id >= 0 && id < kBattleActorSlotCount,
          "AI actor condition requires a row in the planner's table");
  const VS::Battle::Ai::ActionTiming& row = rows[id];
  Require(ReadablePlanningRecord(&row), "AI actor condition row is unreadable");
  return row;
}

ActionCandidate CandidateOf(
    const VS::Battle::Ai::ActionCandidateRecord* candidate) {
  Require(candidate != nullptr, "AI planning requires a candidate");
  ActionCandidate result(std::bit_cast<ActionCandidate::Words>(*candidate));
  if (const auto index = VS::Actors::LiveActorCandidateActionSlot(candidate)) {
    result.SetActionIndex(*index);
  }
  return result;
}

VS::Battle::Ai::ActionCandidateRecord RecordOf(
    const ActionCandidate& candidate) {
  return std::bit_cast<VS::Battle::Ai::ActionCandidateRecord>(
      candidate.RawWords());
}

VS::Actors::ActorLimbActionMetadata NativeSlotMetadata(
    const ActionSlotMetadata& slot, bool usable) {
  return {.usable = usable,
          .excludes_self = slot.excludes_self,
          .ignores_obstruction = slot.ignores_obstruction,
          .kind = static_cast<std::uint8_t>(slot.kind),
          .long_range = slot.long_range,
          .fallback_eligible = slot.fallback_eligible,
          .radius = slot.radius,
          .range_squared = slot.range_squared};
}

ActionSlotMetadata PlanningSlotMetadata(
    const VS::Actors::ActorLimbActionMetadata& slot) {
  return {.excludes_self = slot.excludes_self,
          .ignores_obstruction = slot.ignores_obstruction,
          .kind = static_cast<CandidateEnumerationKind>(slot.kind),
          .long_range = slot.long_range,
          .fallback_eligible = slot.fallback_eligible,
          .radius = slot.radius,
          .range_squared = slot.range_squared};
}

std::size_t LiveActionSlotCount(const VS::Battle::Actor* actor, int row) {
  Require(row >= 0 && row < kLimbActionRows,
          "AI action slots require a valid limb row");
  const auto count = VS::Actors::LiveActorLimbActionCount(
      actor, static_cast<std::size_t>(row));
  Require(count.has_value(), "AI action slots require a live limb");
  return *count;
}

unsigned LiveActionId(const VS::Battle::Actor* actor, int row,
                      std::size_t column) {
  const auto action = VS::Actors::LiveActorLimbAction(
      actor, static_cast<std::size_t>(row), column);
  return action ? action->action_id : 0;
}

const VS::Battle::Actor* LiveBattleActor(
    const VS::Battle::Ai::ActorAiState* state) {
  if (state == nullptr) return nullptr;
  const FrameActorBinding binding(
      const_cast<VS::Battle::Ai::ActorAiState*>(state));
  return binding.BattleActorForCapture();
}

const VS::Battle::Actor* LiveBattleActor(
    const VS::Battle::Ai::FrameContext& frame,
    const VS::Battle::Ai::ActorAiState* state) {
  if (state == nullptr) return nullptr;
  if (state->actor_id < kBattleActorSlotCount) {
    if (auto* actor = ResolveLiveFramePlanningActor(frame, state->actor_id)) {
      return actor;
    }
  }
  return LiveBattleActor(state);
}

std::size_t LiveActionSlotCount(const VS::Battle::Ai::ActorAiState* state,
                                int row) {
  return LiveActionSlotCount(LiveBattleActor(state), row);
}

std::size_t LiveActionSlotCount(const VS::Battle::Ai::FrameContext& frame,
                                const VS::Battle::Ai::ActorAiState* state,
                                int row) {
  return LiveActionSlotCount(LiveBattleActor(frame, state), row);
}

unsigned LiveActionId(const VS::Battle::Ai::ActorAiState* state, int row,
                      std::size_t column) {
  if (state != nullptr && row >= 0 && row < kLimbActionRows &&
      column < kLimbActionColumns && ReadablePlanningRecord(state->stats)) {
    return state->stats->limb_actions[row][column].action_id;
  }
  return LiveActionId(LiveBattleActor(state), row, column);
}

unsigned LiveActionId(const VS::Battle::Ai::FrameContext& frame,
                      const VS::Battle::Ai::ActorAiState* state, int row,
                      std::size_t column) {
  if (state != nullptr && row >= 0 && row < kLimbActionRows &&
      column < kLimbActionColumns && ReadablePlanningRecord(state->stats)) {
    return state->stats->limb_actions[row][column].action_id;
  }
  return LiveActionId(LiveBattleActor(frame, state), row, column);
}

void StoreLiveCandidate(const VS::Battle::Actor* actor,
                        VS::Battle::Ai::ActionCandidateRecord& destination,
                        const ActionCandidate& candidate) {
  VS::Actors::ClearLiveActorCandidateActionSlot(&destination);
  destination = RecordOf(candidate);
  if (candidate.ActionIndex() >= kLimbActionColumns) {
    Require(VS::Actors::SetLiveActorCandidateActionSlot(
                actor, &destination, candidate.ActionIndex()),
            "AI candidate action slot could not be retained");
  }
}

class LiveCandidateSimulation final : public CandidateSimulationHost {
 public:
  LiveCandidateSimulation(
      const FrameContext& frame, ActionRequestRecord* result_workspace,
      VS::Battle::Ai::ActorAiState& state,
      std::span<VS::Battle::Ai::ActionTiming, kBattleActorSlotCount> rows)
      : frame_(frame),
        result_workspace_(result_workspace),
        state_(state),
        rows_(rows) {}

  std::optional<TargetPoint> TargetPosition(unsigned target) const override {
    return CaptureLiveCandidateTargetPosition(frame_, target);
  }

  std::optional<bool> PreviewLimb(const ActionCandidate& candidate) override {
    if (!Ready(candidate)) return std::nullopt;
    return PreviewLiveActionAgainstLimb(
               frame_, static_cast<int>(candidate.Action()), state_.actor_id,
               static_cast<int>(candidate.TargetId()),
               static_cast<int>(candidate.TargetLimb()),
               result_workspace_) != 0;
  }

  std::optional<bool> PreviewAimed(const ActionCandidate& candidate,
                                   const TargetPoint& source,
                                   const TargetPoint& target) override {
    if (!Ready(candidate)) return std::nullopt;
    SVECTOR source_position{source.x, source.y, source.z, source.pad};
    SVECTOR target_position{target.x, target.y, target.z, target.pad};
    return PreviewLiveActionAgainstActor(
               frame_, static_cast<int>(candidate.Action()), state_.actor_id,
               static_cast<int>(candidate.TargetId()),
               static_cast<int>(candidate.TargetLimb()), &source_position,
               &target_position, result_workspace_) != 0;
  }

  bool ApplyResults() override {
    return ApplyLiveSimulatedActionResults(result_workspace_, rows_);
  }

 private:
  bool Ready(const ActionCandidate& candidate) const {
    if (!frame_.RoomBindingIsCurrent() ||
        state_.actor_id >= kBattleActorSlotCount ||
        candidate.TargetId() >= kBattleActorSlotCount ||
        !ReadablePlanningBytes(result_workspace_, sizeof(ActionRequestRecord),
                               alignof(ActionRequestRecord))) {
      return false;
    }
    const auto* source = ResolveLiveFramePlanningActor(frame_, state_.actor_id);
    const auto* target =
        ResolveLiveFramePlanningActor(frame_, candidate.TargetId());
    return ReadablePlanningRecord(source) && ReadablePlanningRecord(target) &&
           ReadablePlanningRecord(source->stats) &&
           ReadablePlanningRecord(target->stats);
  }

  const FrameContext& frame_;
  ActionRequestRecord* result_workspace_;
  VS::Battle::Ai::ActorAiState& state_;
  std::span<VS::Battle::Ai::ActionTiming, kBattleActorSlotCount> rows_;
};

class LiveCandidateEvaluation final : public CandidateEvaluationHost {
 public:
  LiveCandidateEvaluation(VS::Battle::Ai::FrameContext& frame,
                          VS::Battle::Ai::ActorAiState& state,
                          VS::Battle::Ai::ActionCandidateRecord& candidate,
                          ActionRequestRecord* result_workspace)
      : frame_(frame),
        state_(state),
        candidate_(candidate),
        result_workspace_(result_workspace) {}

  int Random() override { return VS::Core::NextBiosRand(); }
  bool Capture(ActionCandidate& candidate) override {
    candidate_ = RecordOf(candidate);
    const auto& roster = frame_.RosterInputs();
    std::array<ActorConditionReading, kBattleActorSlotCount> readings{};
    std::size_t count = 0;
    for (const auto slot : roster.order.Ids()) {
      if (count >= readings.size() || slot >= roster.actor_ids.size()) {
        return false;
      }
      const auto actor_id = roster.actor_ids[slot];
      if (actor_id < 0 || actor_id >= kBattleActorSlotCount ||
          !roster.target_conditions[actor_id]) {
        return false;
      }
      readings[count++] = {actor_id, roster.target_conditions[actor_id]};
    }
    CaptureBattleActorConditions(
        std::span<const ActorConditionReading>(readings.data(), count), rows_);
    return true;
  }
  bool SpecialMode() const override {
    return state_.scores_special_actions != 0;
  }
  bool Simulate(ActionCandidate& candidate,
                CandidateSimulationMode mode) override {
    const std::size_t action_index = candidate.ActionIndex();
    candidate_ = RecordOf(candidate);
    if (!SimulateLiveActionCandidate(frame_, result_workspace_, &state_, rows_,
                                     &candidate_, mode)) {
      return false;
    }
    candidate = CandidateOf(&candidate_);
    candidate.SetActionIndex(action_index);
    return true;
  }
  std::optional<std::span<const SimulatedActorEffect>> Hits() override {
    auto snapshot = ReadSimulationSnapshot(
        reinterpret_cast<VS::Battle::Ai::ReactionRecord*>(result_workspace_));
    if (!snapshot) return std::nullopt;
    hits_ = std::move(snapshot->targets);
    return std::span<const SimulatedActorEffect>(hits_);
  }
  std::optional<std::span<const CandidateCondition>> Conditions() override {
    std::size_t count = 0;
    const auto& roster = frame_.RosterInputs();
    if (state_.actor_id >= roster.target_ai.size() ||
        !roster.target_ai[state_.actor_id]) {
      return std::nullopt;
    }
    const auto& deciding = *roster.target_ai[state_.actor_id];
    for (const auto slot : roster.order.Ids()) {
      if (count >= conditions_.size() || slot >= roster.actor_ids.size()) {
        return std::nullopt;
      }
      const auto actor_id = roster.actor_ids[slot];
      if (actor_id < 0 || actor_id >= kBattleActorSlotCount) {
        return std::nullopt;
      }
      auto& condition = conditions_[count++];
      condition.classification =
          deciding.classifications[static_cast<std::size_t>(actor_id)];
      if (condition.classification == 1) continue;
      const auto& ai_state = roster.target_ai[actor_id];
      if (!ai_state) return std::nullopt;
      condition.condition = SimulationConditionOf(rows_[actor_id]);
      condition.action_cost_enabled = ai_state->max_spell_cost != 0;
    }
    return std::span<const CandidateCondition>(conditions_).first(count);
  }

 private:
  VS::Battle::Ai::FrameContext& frame_;
  VS::Battle::Ai::ActorAiState& state_;
  VS::Battle::Ai::ActionCandidateRecord& candidate_;
  ActionRequestRecord* result_workspace_;
  std::array<VS::Battle::Ai::ActionTiming, kBattleActorSlotCount> rows_{};
  std::array<CandidateCondition, kBattleActorSlotCount> conditions_{};
  std::vector<SimulatedActorEffect> hits_;
};

bool EvaluateLiveActionCandidateInContext(
    VS::Battle::Ai::FrameContext& frame, ActionRequestRecord* result_workspace,
    VS::Battle::Ai::ActorAiState* state,
    VS::Battle::Ai::ActionCandidateRecord* candidate, int simulation_mode,
    const ActionDefinition* action,
    std::optional<std::size_t> action_index = std::nullopt) {
  if (!ReadablePlanningRecord(state) || !ReadablePlanningRecord(candidate) ||
      (action != nullptr && !ReadablePlanningRecord(action))) {
    return RefusePlanning(
        "AI evaluation requires readable state candidate and action");
  }
  CandidateEvaluationOptions options{
      .rarely_chosen = action != nullptr && action->ai_flags.rarely_chosen != 0,
      .special_action =
          action != nullptr && action->ai_flags.special_mode_action != 0};
  if (simulation_mode != 0) {
    options.simulation = simulation_mode == kAimedSimulationMode
                             ? CandidateSimulationMode::kAimed
                             : CandidateSimulationMode::kLimb;
  }
  auto value = CandidateOf(candidate);
  if (action_index) value.SetActionIndex(*action_index);
  LiveCandidateEvaluation host(frame, *state, *candidate, result_workspace);
  if (!EvaluateActionCandidate(value, options, host)) return false;
  if (action_index) {
    *candidate = RecordOf(value);
  } else {
    StoreLiveCandidate(LiveBattleActor(frame, state), *candidate, value);
  }
  return true;
}

const VS::Battle::ActorStats& StatsOf(VS::Battle::Ai::ActorAiState& state) {
  const FrameActorBinding binding(&state);
  const auto* actor = binding.BattleActorForCapture();
  Require(actor != nullptr && actor->stats != nullptr,
          "AI planning requires the actor's stats");
  return *actor->stats;
}

ActorResources ResourcesOf(const VS::Battle::ActorStats& stats,
                           const PlanningSimulationStats* simulated = nullptr) {
  return {.hp = simulated != nullptr ? simulated->hp.value : stats.current_hp,
          .max_hp = simulated != nullptr ? simulated->hp.maximum : stats.max_hp,
          .mp = simulated != nullptr ? simulated->mp.value : stats.current_mp,
          .max_mp = simulated != nullptr ? simulated->mp.maximum : stats.max_mp,
          .weapon_pp = static_cast<std::uint16_t>(stats.weapon.current_pp),
          .statuses = simulated != nullptr
                          ? simulated->statuses
                          : static_cast<std::uint32_t>(stats.statuses)};
}

constexpr unsigned kTileLayerShift = 8;
constexpr unsigned kTileZShift = 16;
constexpr unsigned kTileSpareShift = 24;

// The packed tile word an actor placement reports: X, layer, Z and spare from
// the low byte up.
std::uint32_t TileWordOf(const VS::Actors::PackedTile& tile) {
  return static_cast<std::uint32_t>(tile.x) |
         (static_cast<std::uint32_t>(tile.layer) << kTileLayerShift) |
         (static_cast<std::uint32_t>(tile.z) << kTileZShift) |
         (static_cast<std::uint32_t>(tile.spare) << kTileSpareShift);
}

class LiveTargetMemory final : public TargetMemoryHost {
 public:
  // Forgetting writes only the state; remembering needs the frame.
  explicit LiveTargetMemory(VS::Battle::Ai::ActorAiState& state)
      : state_(state) {}
  // Reads target tiles from the frame's captured models.
  LiveTargetMemory(const FrameContext& frame,
                   VS::Battle::Ai::ActorAiState& state)
      : state_(state), frame_(&frame) {}

  [[nodiscard]] int CandidateCount() const override {
    return state_.candidate_count;
  }
  [[nodiscard]] bool MemoryDisabled() const override {
    return state_.target_memory_disabled != 0;
  }
  [[nodiscard]] std::optional<unsigned> FirstRankedTarget() const override {
    const VS::Battle::Ai::ActionCandidateRecord* first =
        state_.candidate_order[0];
    if (first == nullptr) return std::nullopt;
    return first->target_id;
  }
  [[nodiscard]] std::uint32_t OwnTile() const override {
    return state_.tile.word;
  }
  [[nodiscard]] std::optional<std::uint32_t> TargetTile(
      unsigned target) const override {
    Require(frame_ != nullptr,
            "AI target memory reads target tiles from a captured frame");
    const FrameModelInputs* model = frame_->Model(static_cast<int>(target));
    if (model == nullptr) return std::nullopt;
    return TileWordOf(model->current_tile);
  }
  void Remember(const TargetMemory& memory) override {
    state_.previous_tile = static_cast<int>(memory.previous_tile);
    state_.remembered_target_tile = memory.remembered_target_tile;
    state_.target_memory_frames = memory.frames;
  }
  void SetPreviousTile(std::uint32_t tile) override {
    state_.previous_tile = static_cast<int>(tile);
  }

 private:
  VS::Battle::Ai::ActorAiState& state_;
  const FrameContext* frame_ = nullptr;
};

class LiveCandidateList final : public CandidateList {
 public:
  LiveCandidateList(VS::Battle::Ai::ActorAiState& state,
                    std::uint8_t (*exclusions)[kCandidateExclusionBytes])
      : state_(state), exclusions_(exclusions) {}
  LiveCandidateList(VS::Battle::Ai::FrameContext& frame,
                    VS::Battle::Ai::ActorAiState& state,
                    std::uint8_t (*exclusions)[kCandidateExclusionBytes])
      : frame_(&frame), state_(state), exclusions_(exclusions) {}

  [[nodiscard]] int Count() const override { return state_.candidate_count; }
  void Store(std::size_t slot, const ActionCandidate& candidate) override {
    VS::Battle::Ai::ActionCandidateRecord& stored =
        std::span(state_.candidates)[slot];
    StoreLiveCandidate(frame_ != nullptr ? LiveBattleActor(*frame_, &state_)
                                         : LiveBattleActor(&state_),
                       stored, candidate);
    std::span(state_.candidate_order)[slot] = &stored;
  }
  void SetCount(int count) override { state_.candidate_count = count; }
  [[nodiscard]] bool ExcludeTargetAction(unsigned target,
                                         unsigned action) override {
    if (exclusions_ == nullptr) return false;
    exclusions_[target][action] = 1;
    return true;
  }

 private:
  VS::Battle::Ai::FrameContext* frame_ = nullptr;
  VS::Battle::Ai::ActorAiState& state_;
  std::uint8_t (*exclusions_)[kCandidateExclusionBytes];
};

class LiveActorActionPlan final : public LiveFrameWorld<ActorActionPlanHost> {
 public:
  LiveActorActionPlan(FrameContext& frame, VS::Battle::Ai::ActorAiState& state,
                      VS::Battle::Ai::PlanningWorkspace& workspace)
      : LiveFrameWorld(frame),
        state_(state),
        initial_stats_(state.stats),
        workspace_(workspace),
        list_(frame, state, workspace.exclusions) {}

  CandidateList& Candidates() override { return list_; }
  void ResetFallbackCache() override {
    workspace_.fallback_candidate_count = 0;
    workspace_.fallback_slot_mask = 0;
    workspace_.fallback_action_indices.fill(0);
  }
  // Clears the deciding actor's configured actions for every member of the
  // battle list the frame captured.
  bool ClearConfiguredExclusions() override {
    const auto& planning = Frame().planning_actors;
    if (!planning || planning->count > planning->entries.size() ||
        !Frame().RoomBindingIsCurrent() ||
        !ReadablePlanningRecord(initial_stats_)) {
      return false;
    }
    const auto members = std::span(planning->entries).first(planning->count);
    const auto* actor = LiveBattleActor(Frame(), &state_);
    if (actor == nullptr) return false;
    for (int row = 0; row < kLimbActionRows; ++row) {
      const auto count = VS::Actors::LiveActorLimbActionCount(
          actor, static_cast<std::size_t>(row));
      if (!count) return false;
      for (std::size_t column = 0; column < *count; ++column) {
        unsigned action = 0;
        if (column < kLimbActionColumns) {
          if (!ReadablePlanningRecord(state_.stats)) return false;
          action = state_.stats->limb_actions[row][column].action_id;
        } else {
          const auto slot = VS::Actors::LiveActorLimbAction(
              actor, static_cast<std::size_t>(row), column);
          if (!slot) return false;
          action = slot->action_id;
        }
        for (const auto& member : members) {
          if (!ClearExclusion(member.actor_id, action)) return false;
        }
      }
    }
    return true;
  }
  std::uint8_t ActorId() const override { return state_.actor_id; }
  bool ValidateActors() override {
    const auto actors = ReadPlanningStatsRows(Frame());
    return actors && actors->retired == 0;
  }
  void ResetReadiness() noexcept override {
    auto* room = Frame().RoomForMutation();
    Require(room != nullptr,
            "Action plan requires a current room readiness clock");
    room->readiness_level = 0;
    RefreshLiveFrameRoomInputs(Frame());
  }
  std::optional<ActionPlanTiming> Timing() const override {
    if (!ReadablePlanningRecord(state_.stats)) return std::nullopt;
    return ActionPlanTiming{state_.min_action_delay,
                            state_.stats->action_recovery_timer};
  }
  void AdvanceSimulation(int step) override {
    AdvanceLivePlanningSimulation(Frame(), step, workspace_);
  }
  void Enumerate(std::uint16_t threshold) override {
    const auto fallback_index =
        VS::Actors::LiveActorCandidateActionSlot(&state_.current_choice);
    const auto* actor = LiveBattleActor(Frame(), &state_);
    VS::Actors::ClearLiveActorCandidateActionSlots(actor);
    if (fallback_index) {
      Require(VS::Actors::SetLiveActorCandidateActionSlot(
                  actor, &state_.current_choice, *fallback_index),
              "AI fallback action slot could not be retained");
    }
    Frame().roster = VS::Battle::Ai::CaptureLiveFrameRoster(
        Frame(), VS::Battle::Ai::LiveActorStateStore());
    EnumerateLiveActionCandidates(Frame(), &state_, threshold, workspace_);
  }
  void Sort() override { SortLiveActionCandidates(PlanView()); }
  std::optional<ActionCandidate> Ranked(std::size_t rank) const override {
    const auto* record = RankedRecord(rank);
    return record ? std::optional(CandidateOf(record)) : std::nullopt;
  }
  bool StorePass(std::size_t pass, std::size_t rank,
                 const ActionCandidate& candidate) override {
    auto* record = PassRecord(pass, rank);
    if (record == nullptr) return false;
    *record =
        std::bit_cast<VS::Battle::Ai::CandidateEntryView>(candidate.RawWords());
    std::span(workspace_.candidate_action_indices[pass])[rank] =
        candidate.ActionIndex();
    return true;
  }
  std::optional<ActionCandidate> Pass(std::size_t pass,
                                      std::size_t rank) const override {
    const auto* record = PassRecord(pass, rank);
    if (record == nullptr) return std::nullopt;
    ActionCandidate candidate(std::bit_cast<ActionCandidate::Words>(*record));
    candidate.SetActionIndex(
        std::span(workspace_.candidate_action_indices[pass])[rank]);
    return candidate;
  }
  bool ClearExclusion(unsigned target, unsigned action) override {
    auto* exclusions = Exclusions();
    if (target >= kCandidateTargetSlots || action >= kActionDefinitionCount ||
        !ReadablePlanningBytes(
            exclusions,
            std::size_t{kCandidateTargetSlots} * kActionDefinitionCount,
            alignof(std::uint8_t))) {
      return false;
    }
    exclusions[target][action] = 0;
    return true;
  }
  bool AllowsFallback() const override {
    return state_.allow_fallback_action != 0;
  }
  int FallbackCount() const override {
    return workspace_.fallback_candidate_count;
  }
  std::optional<ActionCandidate> Fallback(std::size_t rank) const override {
    if (rank >= kCandidateCapacity) return std::nullopt;
    ActionCandidate candidate(std::bit_cast<ActionCandidate::Words>(
        std::span(workspace_.fallback)[rank]));
    candidate.SetActionIndex(
        std::span(workspace_.fallback_action_indices)[rank]);
    return candidate;
  }
  void Promote(int count) override {
    PromoteLiveRandomizedActionCandidate(PlanView(), count);
  }
  bool SetRankedThreshold(std::size_t rank, std::uint16_t threshold) override {
    auto* record = RankedRecord(rank);
    if (record == nullptr) return false;
    record->threshold = threshold;
    return true;
  }
  int Random() override { return VS::Core::NextBiosRand(); }
  void RefreshReadiness() override {
    Require(RefreshLiveActionCandidateReadiness(Frame(), &state_).has_value(),
            "Action plan requires valid candidate readiness");
  }
  void SetPlanMode(std::uint8_t mode) override { state_.plan_mode = mode; }
  void SelectMovement() override {
    SelectLiveActionMovementMode(
        Frame(),
        reinterpret_cast<VS::Battle::Ai::CandidateReadinessView*>(&state_));
  }
  bool BeginArenaAdjustment() override {
    const auto& arena = Frame().arena_orbit;
    Require(arena.has_value(), "Action plan requires its captured arena state");
    if (*arena == nullptr) return false;
    arena_actor_ = FrameActorBinding(Frame(), &state_).BattleActorForCapture();
    return true;
  }
  std::uint8_t ArenaProgress() const override {
    return static_cast<std::uint8_t>(State::LiveScriptFlag(kArenaProgressFlag));
  }
  std::optional<ActionPlanCommand> ArenaCommand() const override {
    if (!ReadablePlanningRecord(arena_actor_)) return std::nullopt;
    return ActionPlanCommand{arena_actor_->command_opcode,
                             arena_actor_->command_arg0};
  }
  void SetArenaProgress(std::uint8_t progress) override {
    State::SetLiveScriptFlag(kArenaProgressFlag, progress);
  }
  bool ArenaPlanSaved() const override {
    const auto* arena = Frame().ArenaForMutation();
    Require(ReadablePlanningRecord(arena),
            "Action plan requires its current arena state");
    return arena->plan_saved != 0;
  }
  std::optional<std::uint16_t> ArenaActorSubtype() const override {
    if (!ReadablePlanningRecord(arena_actor_)) return std::nullopt;
    return arena_actor_->sub_type;
  }
  void SetSavedPlanCount(std::uint8_t count) override {
    auto* arena = Frame().ArenaForMutation();
    Require(ReadablePlanningRecord(arena),
            "Action plan requires writable arena state");
    arena->saved_plan_count = count;
  }

 private:
  static constexpr int kArenaProgressFlag = 0xA6;
  using ExclusionRow = std::uint8_t[kCandidateExclusionBytes];
  ExclusionRow* Exclusions() const { return workspace_.exclusions; }

  VS::Battle::Ai::ActionPlanView* PlanView() {
    return reinterpret_cast<VS::Battle::Ai::ActionPlanView*>(&state_);
  }
  VS::Battle::Ai::ActionCandidateRecord* RankedRecord(std::size_t rank) const {
    if (rank >= std::size(state_.candidate_order)) return nullptr;
    auto* record = std::span(state_.candidate_order)[rank];
    return ReadablePlanningRecord(record) ? record : nullptr;
  }
  VS::Battle::Ai::CandidateEntryView* PassRecord(std::size_t pass,
                                                 std::size_t rank) const {
    if (pass >= kActionPlanPassCount || rank >= kCandidateCapacity) {
      return nullptr;
    }
    return &std::span(std::span(workspace_.candidates)[pass])[rank];
  }

  VS::Battle::Ai::ActorAiState& state_;
  const VS::Battle::ActorStats* initial_stats_;
  VS::Battle::Ai::PlanningWorkspace& workspace_;
  LiveCandidateList list_;
  const VS::Battle::Actor* arena_actor_ = nullptr;
};

// Reconciles a completed action through the frame captured at its entry: the
// performer's AI state, gimmick kinds and target tiles come from that frame.
class LiveCompletedActionPlan final : public CompletedActionPlanHost {
 public:
  LiveCompletedActionPlan(const FrameContext& frame,
                          const ActionRequestRecord* request)
      : frame_(frame), request_(request) {}
  LiveCompletedActionPlan(const FrameContext& frame,
                          std::span<const CompletedActionTarget> targets)
      : frame_(frame), request_(nullptr), native_targets_(targets) {}

  std::optional<bool> SelectPerformer(unsigned slot) override {
    if (slot >= kFrameActorSlots || !frame_.RoomBindingIsCurrent()) {
      return std::nullopt;
    }
    auto* state = frame_.Actor(slot);
    if (state == nullptr) return false;
    if (!ReadablePlanningRecord(state)) return std::nullopt;
    state_ = state;
    return true;
  }
  std::optional<ActionPlanCommand> PerformerCommand() const override {
    const FrameActorBinding binding(frame_, &State());
    const auto* actor = binding.BattleActorForCapture();
    if (!ReadablePlanningRecord(actor)) return std::nullopt;
    return ActionPlanCommand{actor->command_opcode, actor->command_arg0};
  }
  int CandidateCount() const override { return State().candidate_count; }
  std::optional<ActionCandidate> Ranked(std::size_t rank) const override {
    if (rank >= std::size(State().candidate_order)) return std::nullopt;
    const auto* record = std::span(State().candidate_order)[rank];
    if (!ReadablePlanningRecord(record)) return std::nullopt;
    return CandidateOf(record);
  }
  void SetDetourTarget(std::uint8_t target) override {
    State().detour_target = target;
  }
  int TargetCount() const override {
    if (native_targets_) return static_cast<int>(native_targets_->size());
    return request_ == nullptr ? 0 : request_->target_count;
  }
  std::optional<CompletedActionTarget> Target(
      std::size_t index) const override {
    if (native_targets_) {
      if (index >= native_targets_->size()) return std::nullopt;
      return (*native_targets_)[index];
    }
    if (request_ == nullptr || index >= std::size(request_->targets) ||
        !ReadablePlanningBytes(
            request_,
            kTargetOffset + (index + 1) * sizeof(VS::Battle::HitResult),
            alignof(ActionRequestRecord))) {
      return std::nullopt;
    }
    const auto& target = std::span(request_->targets)[index];
    return CompletedActionTarget{
        .slot = target.target.target_actor,
        .targets_position = target.targets_position != 0};
  }
  std::optional<CompletedTargetObject> TargetObject(
      unsigned slot) const override {
    if (!frame_.gimmicks) {
      Core::Errorf("ai", "Completed action requires its captured gimmicks");
      return std::nullopt;
    }
    if (slot >= frame_.gimmicks->size()) return std::nullopt;
    const auto& object = (*frame_.gimmicks)[slot];
    if (!object) return CompletedTargetObject{};
    return CompletedTargetObject{.present = true, .kind = object->kind};
  }
  void ForgetTarget() override { ForgetLiveAiActionTarget(&State()); }
  void RememberTarget() override {
    RememberLiveAiActionTarget(frame_, &State());
  }

 private:
  VS::Battle::Ai::ActorAiState& State() const {
    Require(state_ != nullptr,
            "Completed action reconciliation requires a selected performer");
    return *state_;
  }

  const FrameContext& frame_;
  const ActionRequestRecord* request_;
  std::optional<std::span<const CompletedActionTarget>> native_targets_;
  VS::Battle::Ai::ActorAiState* state_ = nullptr;
};

class LiveFrameTargeting final : public ActionTargetingHost {
 public:
  // Enumeration reads the deciding actor's relations from the roster captured
  // for its plan. Readiness reads them from the state itself, as
  // func_800E4CF4 does, because perception decays them in the same pass.
  enum class Relations : std::uint8_t { kCaptured, kDecidingState };

  LiveFrameTargeting(const VS::Battle::Ai::FrameContext& frame,
                     const VS::Battle::Ai::ActorAiState& state,
                     Relations relations = Relations::kCaptured)
      : frame_(frame), state_(state), relations_(relations) {}

  int ActorId() const override { return state_.actor_id; }
  std::size_t SlotCount(int row) const override {
    return LiveActionSlotCount(frame_, &state_, row);
  }
  unsigned Classification(int actor_id) const override {
    Require(actor_id >= 0 && actor_id < kCandidateTargetSlots,
            "AI target classification requires a valid actor ID");
    if (relations_ == Relations::kDecidingState) {
      return state_.relations[actor_id].classification;
    }
    const auto& deciding = TargetAi(state_.actor_id);
    if (!deciding) {
      VS::Core::Errorf("ai",
                       "AI target classification requires captured relations");
      std::abort();
    }
    return deciding->classifications[static_cast<std::size_t>(actor_id)];
  }
  std::optional<ActorResourceConditions> PeerConditions(
      int actor_id) const override {
    const auto& peer = TargetAi(actor_id);
    if (!peer) return std::nullopt;
    return ActorResourceConditions{
        .status_restricted = (peer->resource_status_restricted & 1u) != 0,
        .low_mp = (peer->low_mp & 1u) != 0,
        .low_hp = (peer->low_hp & 1u) != 0};
  }
  std::uint16_t ActionAiFlags(unsigned action) const override {
    return std::bit_cast<std::uint16_t>(
        VS::Battle::actionDefinitions[action].ai_flags);
  }
  bool SlotExcludesSelf(int row, int column) const override {
    return state_.action_slots[row][column].excludes_self != 0;
  }
  bool SlotExcludesSelfAt(int row, std::size_t column) const override {
    if (column < kLimbActionColumns) {
      return SlotExcludesSelf(row, static_cast<int>(column));
    }
    const auto metadata = VS::Actors::LiveActorLimbActionMetadata(
        LiveBattleActor(frame_, &state_), static_cast<std::size_t>(row),
        column);
    Require(metadata.has_value(),
            "AI target eligibility requires dynamic slot metadata");
    return metadata->excludes_self;
  }

 private:
  const std::optional<FrameRosterInputs::TargetAi>& TargetAi(
      int actor_id) const {
    Require(actor_id >= 0 && actor_id < kCandidateTargetSlots,
            "AI target inputs require a valid actor ID");
    return frame_.RosterInputs().target_ai[static_cast<std::size_t>(actor_id)];
  }

  const VS::Battle::Ai::FrameContext& frame_;
  const VS::Battle::Ai::ActorAiState& state_;
  Relations relations_;
};

class LiveActionUsability final : public ActionUsabilityHost {
 public:
  LiveActionUsability(VS::Battle::Ai::ActorAiState& state,
                      const VS::Battle::ActorStats& stats,
                      const VS::Battle::Actor& actor,
                      const PlanningSimulationStats* simulated = nullptr)
      : state_(state), stats_(stats), actor_(actor), simulated_(simulated) {}

  std::size_t SlotCount(int row) const override {
    return LiveActionSlotCount(&actor_, row);
  }
  [[nodiscard]] unsigned SlotAction(int row, int column) const override {
    return stats_.limb_actions[row][column].action_id;
  }
  [[nodiscard]] unsigned SlotActionAt(int row,
                                      std::size_t column) const override {
    return column < kLimbActionColumns
               ? stats_.limb_actions[row][column].action_id
               : LiveActionId(&actor_, row, column);
  }
  [[nodiscard]] ActionCost Action(unsigned action_id) const override {
    const ActionDefinition& action = VS::Battle::actionDefinitions[action_id];
    return {.type = action.type, .cost = action.cost};
  }
  [[nodiscard]] std::int32_t LimbHp(int row) const override {
    return simulated_ != nullptr ? simulated_->limbs[row].value
                                 : stats_.limbs[row].hp;
  }
  [[nodiscard]] ActorResources Resources() const override {
    return ResourcesOf(stats_, simulated_);
  }
  void SetSlotUsable(int row, int column, bool usable) override {
    state_.action_slots[row][column].usable = usable ? 1u : 0u;
  }
  void SetSlotUsableAt(int row, std::size_t column, bool usable) override {
    if (column < kLimbActionColumns) {
      SetSlotUsable(row, static_cast<int>(column), usable);
      return;
    }
    auto metadata = VS::Actors::LiveActorLimbActionMetadata(
        &actor_, static_cast<std::size_t>(row), column);
    Require(metadata.has_value(),
            "AI action usability requires dynamic slot metadata");
    metadata->usable = usable;
    Require(VS::Actors::SetLiveActorLimbActionMetadata(
                &actor_, static_cast<std::size_t>(row), column, *metadata),
            "AI action usability could not store dynamic slot metadata");
  }

 private:
  VS::Battle::Ai::ActorAiState& state_;
  const VS::Battle::ActorStats& stats_;
  const VS::Battle::Actor& actor_;
  const PlanningSimulationStats* simulated_;
};

class FrameActionUsability final : public ActionUsabilityHost {
 public:
  FrameActionUsability(VS::Battle::Ai::ActorAiState& state,
                       const FrameRosterInputs::ActionUsability& inputs,
                       const VS::Battle::Actor& actor)
      : state_(state), inputs_(inputs), actor_(actor) {}

  std::size_t SlotCount(int row) const override {
    return inputs_.has_dynamic_slots
               ? inputs_.dynamic_slot_actions[static_cast<std::size_t>(row)]
                     .size()
               : kLimbActionColumns;
  }
  unsigned SlotAction(int row, int column) const override {
    return inputs_.slot_actions[row][column];
  }
  unsigned SlotActionAt(int row, std::size_t column) const override {
    const auto& dynamic =
        inputs_.dynamic_slot_actions[static_cast<std::size_t>(row)];
    if (inputs_.has_dynamic_slots) {
      return column < dynamic.size() ? dynamic[column] : 0;
    }
    return column < kLimbActionColumns ? inputs_.slot_actions[row][column] : 0;
  }
  ActionCost Action(unsigned action_id) const override {
    const ActionDefinition& action = VS::Battle::actionDefinitions[action_id];
    return {.type = action.type, .cost = action.cost};
  }
  std::int32_t LimbHp(int row) const override { return inputs_.limb_hp[row]; }
  ActorResources Resources() const override { return inputs_.resources; }
  void SetSlotUsable(int row, int column, bool usable) override {
    state_.action_slots[row][column].usable = usable ? 1u : 0u;
  }
  void SetSlotUsableAt(int row, std::size_t column, bool usable) override {
    if (column < kLimbActionColumns) {
      SetSlotUsable(row, static_cast<int>(column), usable);
      return;
    }
    auto metadata = VS::Actors::LiveActorLimbActionMetadata(
        &actor_, static_cast<std::size_t>(row), column);
    Require(metadata.has_value(),
            "AI frame usability requires dynamic slot metadata");
    metadata->usable = usable;
    Require(VS::Actors::SetLiveActorLimbActionMetadata(
                &actor_, static_cast<std::size_t>(row), column, *metadata),
            "AI frame usability could not store dynamic slot metadata");
  }

 private:
  VS::Battle::Ai::ActorAiState& state_;
  const FrameRosterInputs::ActionUsability& inputs_;
  const VS::Battle::Actor& actor_;
};

class LiveActionMetadata final : public ActionMetadataHost {
 public:
  LiveActionMetadata(VS::Battle::Ai::ActorAiState& state,
                     const RoomAiRuntime& room)
      : state_(state), room_(room) {}

  [[nodiscard]] unsigned ActorId() const override { return state_.actor_id; }
  [[nodiscard]] std::size_t SlotCount(int row) const override {
    return LiveActionSlotCount(&state_, row);
  }
  [[nodiscard]] unsigned SlotAction(int row, int column) const override {
    return Stats().limb_actions[row][column].action_id;
  }
  [[nodiscard]] unsigned SlotActionAt(int row,
                                      std::size_t column) const override {
    return LiveActionId(&state_, row, column);
  }
  [[nodiscard]] MetadataAction Action(unsigned action_id) const override {
    const ActionDefinition& action = VS::Battle::actionDefinitions[action_id];
    return {.type = action.type,
            .category = action.category,
            .cost = action.cost,
            .radial_area = action.ai_flags.radial_area != 0};
  }
  [[nodiscard]] std::uint32_t RangeSquared(unsigned action_id) override {
    return static_cast<std::uint32_t>(LiveCalculateActorActionRangeSquared(
        &Stats(), static_cast<int>(action_id)));
  }
  [[nodiscard]] std::int32_t AreaReach(unsigned action_id,
                                       std::uint32_t maximum_reach) override {
    return LiveCalculateActionAreaReach(0, static_cast<int>(action_id),
                                        maximum_reach);
  }
  [[nodiscard]] bool RoomAllowsNonSpellActions() const override {
    const auto* room = room_.PublishedState();
    Require(ReadablePlanningRecord(room),
            "AI action metadata requires the room AI state");
    return room->allows_non_spell_actions != 0;
  }
  [[nodiscard]] ActionSlotMetadata Slot(int row, int column) const override {
    const VS::Battle::Ai::ActionSlotMetadataRecord& slot =
        state_.action_slots[row][column];
    return {.excludes_self = slot.excludes_self != 0,
            .ignores_obstruction = slot.ignores_obstruction != 0,
            .kind = static_cast<CandidateEnumerationKind>(slot.kind),
            .long_range = slot.long_range != 0,
            .fallback_eligible = slot.special != 0,
            .radius = static_cast<std::uint16_t>(slot.radius),
            .range_squared = slot.range_squared};
  }
  [[nodiscard]] ActionSlotMetadata SlotAt(int row,
                                          std::size_t column) const override {
    if (column < kLimbActionColumns) {
      return Slot(row, static_cast<int>(column));
    }
    const auto metadata = VS::Actors::LiveActorLimbActionMetadata(
        LiveBattleActor(&state_), static_cast<std::size_t>(row), column);
    Require(metadata.has_value(),
            "AI action metadata requires dynamic slot state");
    return PlanningSlotMetadata(*metadata);
  }
  // The usable bit and the reserved bits keep their values.
  void SetSlot(int row, int column, const ActionSlotMetadata& slot) override {
    VS::Battle::Ai::ActionSlotMetadataRecord& entry =
        state_.action_slots[row][column];
    entry.excludes_self = slot.excludes_self ? 1u : 0u;
    entry.ignores_obstruction = slot.ignores_obstruction ? 1u : 0u;
    entry.kind = static_cast<unsigned>(slot.kind);
    entry.long_range = slot.long_range ? 1u : 0u;
    entry.special = slot.fallback_eligible ? 1u : 0u;
    entry.radius = slot.radius;
    entry.range_squared = slot.range_squared;
  }
  void SetSlotAt(int row, std::size_t column,
                 const ActionSlotMetadata& slot) override {
    if (column < kLimbActionColumns) {
      SetSlot(row, static_cast<int>(column), slot);
      return;
    }
    const auto current = VS::Actors::LiveActorLimbActionMetadata(
        LiveBattleActor(&state_), static_cast<std::size_t>(row), column);
    Require(current.has_value(),
            "AI action metadata requires dynamic slot state");
    Require(VS::Actors::SetLiveActorLimbActionMetadata(
                LiveBattleActor(&state_), static_cast<std::size_t>(row), column,
                NativeSlotMetadata(slot, current->usable)),
            "AI action metadata could not store dynamic slot state");
  }
  [[nodiscard]] std::uint8_t ActionCostThreshold() const override {
    return state_.max_spell_cost;
  }
  void SetActionCostThreshold(std::uint8_t threshold) override {
    state_.max_spell_cost = threshold;
  }

 private:
  // The player's path never reads the stats record.
  [[nodiscard]] const VS::Battle::ActorStats& Stats() const {
    Require(ReadablePlanningRecord(state_.stats),
            "AI action metadata requires the actor's stats record");
    return *state_.stats;
  }

  VS::Battle::Ai::ActorAiState& state_;
  const RoomAiRuntime& room_;
};
class LiveFallbackActionSelection final : public FallbackActionHost {
 public:
  explicit LiveFallbackActionSelection(VS::Battle::Ai::ActorAiState& state)
      : state_(state) {}

  std::size_t SlotCount(int row) const override {
    return LiveActionSlotCount(&state_, row);
  }
  std::optional<FallbackActionSlot> RefreshSlot(int row, int column) override {
    if (column < 0) return std::nullopt;
    return RefreshSlotAt(row, static_cast<std::size_t>(column));
  }
  std::optional<FallbackActionSlot> RefreshSlotAt(int row,
                                                  std::size_t column) override {
    const auto* actor = LiveBattleActor(&state_);
    if (!ReadablePlanningRecord(actor) ||
        !ReadablePlanningRecord(actor->stats)) {
      return std::nullopt;
    }
    const unsigned action = LiveActionId(&state_, row, column);
    LiveActionUsability usability(state_, *actor->stats, *actor);
    const auto usable = RefreshAiActionUsability(usability, row, column);
    if (!usable) return std::nullopt;
    std::optional<VS::Actors::ActorLimbActionMetadata> dynamic_metadata;
    if (column >= kLimbActionColumns) {
      dynamic_metadata = VS::Actors::LiveActorLimbActionMetadata(
          actor, static_cast<std::size_t>(row), column);
      Require(dynamic_metadata.has_value(),
              "AI fallback requires dynamic slot metadata");
    }
    const bool fallback_eligible =
        column < kLimbActionColumns
            ? state_.action_slots[row][column].special != 0
            : dynamic_metadata->fallback_eligible;
    const auto range_squared =
        column < kLimbActionColumns
            ? state_.action_slots[row][column].range_squared
            : dynamic_metadata->range_squared;
    const bool eligible = *usable && fallback_eligible;
    return FallbackActionSlot{.action = action,
                              .range_squared = eligible ? range_squared : 0,
                              .eligible = eligible};
  }
  bool IgnoresSight(unsigned action) const override {
    return VS::Battle::actionDefinitions[action].ai_flags.ignores_sight != 0;
  }

 private:
  VS::Battle::Ai::ActorAiState& state_;
};

class LivePlanningSimulation final : public PlanningSimulationHost {
 public:
  LivePlanningSimulation(VS::Battle::Ai::FrameContext& frame,
                         VS::Battle::Ai::PlanningWorkspace& workspace)
      : frame_(frame), workspace_(workspace) {
    if (!frame_.planning_actors) {
      VS::Core::Errorf("ai", "Planning simulation requires captured actors: %s",
                       frame_.planning_actors.error().c_str());
      std::abort();
    }
    const auto& actors = *frame_.planning_actors;
    Require(actors.count <= actors.entries.size(),
            "Planning simulation actor list exceeds its capacity");
    count_ = actors.count;
    for (std::size_t index = 0; index < count_; ++index) {
      const auto& actor = actors.entries[index];
      actor_ids_[index] = actor.actor_id;
      actor_bindings_[index] = actor.binding;
      if (auto* state = frame_.Actor(actor.actor_id)) {
        actor_states_[index].emplace(frame_, state);
      }
    }
  }
  std::uint16_t Readiness() const override {
    return Required(frame_.room,
                    "Planning simulation requires captured room inputs")
        .readiness_level;
  }
  void SetReadiness(std::uint16_t value) override {
    auto* room = frame_.RoomForMutation();
    Require(room != nullptr, "Planning simulation requires its captured room");
    room->readiness_level = value;
    RefreshLiveFrameRoomInputs(frame_);
  }
  std::size_t ActorCount() const override { return count_; }
  std::optional<PlanningSimulationStats> ReadActor(
      std::size_t index) const override {
    if (index >= count_) return std::nullopt;
    auto& actor = ActorAt(index);
    if (std::span(workspace_.simulated_stats_initialized)[index]) {
      if (std::span(workspace_.simulated_actor_ids)[index] !=
          actor_ids_[index]) {
        return std::nullopt;
      }
      return std::span(workspace_.simulated_stats)[index];
    }
    const auto* stats = actor.stats;
    if (!ReadablePlanningRecord(stats)) return std::nullopt;
    PlanningSimulationStats result{
        .hp = {stats->current_hp, stats->max_hp},
        .mp = {stats->current_mp, stats->max_mp},
        .mobility_limbs = {stats->mobility_limb0, stats->mobility_limb1},
        .statuses = static_cast<std::uint32_t>(stats->statuses)};
    for (std::size_t limb = 0; limb < result.limbs.size(); ++limb) {
      const auto& source = std::span(stats->limbs)[limb];
      result.limbs[limb] = {source.hp, source.max_hp};
    }
    std::copy_n(std::begin(stats->status_timers), result.status_timers.size(),
                result.status_timers.begin());
    std::span(workspace_.simulated_stats)[index] = result;
    std::span(workspace_.simulated_actor_ids)[index] = actor_ids_[index];
    std::span(workspace_.simulated_stats_initialized)[index] = true;
    return result;
  }
  void WriteActor(std::size_t index,
                  const PlanningSimulationStats& result) override {
    static_cast<void>(ActorAt(index));
    Require(Projected(index),
            "Planning simulation requires its captured projection");
    std::span(workspace_.simulated_stats)[index] = result;
  }
  bool RefreshRestrictions(std::size_t index) override {
    if (index >= count_) return false;
    auto& binding = actor_states_[index];
    if (!binding) return false;
    state_ = &binding->RequireCurrent();
    if (!ReadablePlanningRecord(state_) ||
        !ReadablePlanningRecord(state_->actor) ||
        !ReadablePlanningRecord(state_->actor->stats) || !Projected(index)) {
      return false;
    }
    auto& actor = ActorAt(index);
    if (!ReadablePlanningRecord(actor.stats)) return false;
    const auto conditions = RefreshAiResourceRestrictions(
        ResourcesOf(*actor.stats,
                    &std::span(workspace_.simulated_stats)[index]),
        state_->max_spell_cost);
    state_->resource_status_restricted = conditions.status_restricted ? 1 : 0;
    state_->low_mp = conditions.low_mp ? 1 : 0;
    state_->low_hp = conditions.low_hp ? 1 : 0;
    return true;
  }
  bool RefreshSlot(std::size_t index, int row, int column) override {
    if (column < 0) return false;
    return RefreshSlotAt(index, row, static_cast<std::size_t>(column));
  }
  std::size_t SlotCount(std::size_t index, int row) const override {
    return LiveActionSlotCount(&ActorAt(index), row);
  }
  bool RefreshSlotAt(std::size_t index, int row, std::size_t column) override {
    if (index >= count_ || state_ == nullptr || !Projected(index)) {
      return false;
    }
    auto& actor = ActorAt(index);
    if (!ReadablePlanningRecord(actor.stats)) return false;
    LiveActionUsability usability(
        *state_, *actor.stats, actor,
        &std::span(workspace_.simulated_stats)[index]);
    return RefreshAiActionUsability(usability, row, column).has_value();
  }

 private:
  bool Projected(std::size_t index) const {
    return index < count_ &&
           std::span(workspace_.simulated_stats_initialized)[index] &&
           std::span(workspace_.simulated_actor_ids)[index] ==
               actor_ids_[index];
  }

  VS::Battle::Actor& ActorAt(std::size_t index) const {
    Require(index < count_,
            "Planning simulation requires a captured actor index");
    const auto& binding = actor_bindings_[index];
    auto* actor = binding.actor;
    if (binding.identity != VS::Actors::SpawnedActor::kNone) {
      auto* current = VS::Actors::ResolveLiveActorInstance(binding.identity);
      Require(current == actor,
              "Planning simulation actor binding has retired");
    }
    Require(actor != nullptr,
            "Planning simulation requires its captured battle actor");
    Require(actor->id == actor_ids_[index],
            "Planning simulation actor ID changed after capture");
    return *actor;
  }

  VS::Battle::Ai::FrameContext& frame_;
  std::array<std::uint8_t, kBattleActorSlotCount> actor_ids_{};
  VS::Actors::ActorBindings actor_bindings_{};
  std::array<std::optional<VS::Battle::Ai::FrameActorBinding>,
             kBattleActorSlotCount>
      actor_states_{};
  VS::Battle::Ai::PlanningWorkspace& workspace_;
  std::size_t count_ = 0;
  VS::Battle::Ai::ActorAiState* state_ = nullptr;
};

class LiveCandidateEnumeration final : public CandidateEnumerationHost {
 public:
  LiveCandidateEnumeration(VS::Battle::Ai::FrameContext& frame,
                           VS::Battle::Ai::ActorAiState& state,
                           VS::Battle::Ai::PlanningWorkspace& workspace)
      : frame_(frame), state_(state), workspace_(workspace) {}

  std::size_t SlotCount(int row) const override {
    return LiveActionSlotCount(frame_, &state_, row);
  }
  std::optional<EnumerationSlot> ReadSlot(int row, int column) override {
    if (column < 0) return std::nullopt;
    return ReadSlotAt(row, static_cast<std::size_t>(column));
  }
  std::optional<EnumerationSlot> ReadSlotAt(int row,
                                            std::size_t column) override {
    if (!ReadablePlanningRecord(state_.stats)) return std::nullopt;
    std::optional<VS::Actors::ActorLimbActionMetadata> dynamic_metadata;
    if (column >= kLimbActionColumns) {
      dynamic_metadata = VS::Actors::LiveActorLimbActionMetadata(
          LiveBattleActor(frame_, &state_), static_cast<std::size_t>(row),
          column);
      if (!dynamic_metadata) return std::nullopt;
    }
    const auto action_id = LiveActionId(frame_, &state_, row, column);
    const bool usable = column < kLimbActionColumns
                            ? state_.action_slots[row][column].usable != 0
                            : dynamic_metadata->usable;
    const bool ignores_obstruction =
        column < kLimbActionColumns
            ? state_.action_slots[row][column].ignores_obstruction != 0
            : dynamic_metadata->ignores_obstruction;
    const auto radius = column < kLimbActionColumns
                            ? state_.action_slots[row][column].radius
                            : dynamic_metadata->radius;
    const auto range_squared =
        column < kLimbActionColumns
            ? state_.action_slots[row][column].range_squared
            : dynamic_metadata->range_squared;
    EnumerationSlot slot{.action = action_id, .usable = usable};
    if (!slot.usable || slot.action == 0 ||
        slot.action >= kActionDefinitionCount) {
      return slot;
    }
    const auto& action = VS::Battle::actionDefinitions[slot.action];
    slot.minimum_range =
        action.ai_flags.shaped_area != 0 || action.ai_flags.radial_area != 0;
    slot.ignores_sight = action.ai_flags.ignores_sight != 0;
    slot.ignores_obstruction = ignores_obstruction;
    slot.radius = static_cast<std::uint16_t>(radius);
    slot.range_squared = range_squared;
    return slot;
  }
  void BeginTargets() override {
    next_target_ = 0;
    current_id_.reset();
  }
  std::optional<EnumerationTarget> NextTarget() override {
    const auto ids = frame_.RosterInputs().order.Ids();
    if (next_target_ >= ids.size()) return std::nullopt;
    const auto slot = ids[next_target_++];
    const auto id = frame_.RosterInputs().actor_ids[slot];
    Require(id >= 0 && id < kBattleActorSlotCount,
            "AI enumeration requires a valid captured actor ID");
    current_id_ = static_cast<unsigned>(id);
    const auto target_id = Required(
        current_id_, "AI enumeration requires a current captured target");
    const auto target = Required(
        TargetAi(target_id), "AI enumeration requires each actor's AI state");
    return EnumerationTarget{.id = target_id, .dead = target.is_dead != 0};
  }
  bool Harmful(unsigned action, unsigned target) override {
    RequireCurrentTarget(target);
    return IsLiveActionHarmfulToActor(frame_, static_cast<int>(action),
                                      static_cast<int>(target)) != 0;
  }
  bool Beneficial(unsigned action, unsigned target) override {
    RequireCurrentTarget(target);
    return IsLiveActionBeneficialToActor(frame_, static_cast<int>(action),
                                         static_cast<int>(target)) != 0;
  }
  bool LongRange(int row, int column) const override {
    return state_.action_slots[row][column].long_range != 0;
  }
  bool LongRangeAt(int row, std::size_t column) const override {
    if (column < kLimbActionColumns) {
      return LongRange(row, static_cast<int>(column));
    }
    const auto metadata = VS::Actors::LiveActorLimbActionMetadata(
        LiveBattleActor(frame_, &state_), static_cast<std::size_t>(row),
        column);
    Require(metadata.has_value(),
            "AI enumeration requires dynamic slot metadata");
    return metadata->long_range;
  }
  bool CanAffect(const ActionCandidate& candidate, unsigned target) override {
    const LiveFrameTargeting host(frame_, state_);
    const auto affects =
        CanAiActionAffectActor(host, candidate, static_cast<int>(target));
    Require(affects.has_value(),
            "AI target eligibility requires captured actor inputs");
    return *affects;
  }
  bool Excluded(unsigned target, unsigned action) const override {
    Require(target < kCandidateTargetSlots && action < kActionDefinitionCount,
            "AI enumeration requires a bounded exclusion entry");
    return std::span(std::span(workspace_.exclusions)[target])[action] != 0;
  }
  CandidateEnumerationKind Kind(int row, int column) const override {
    return static_cast<CandidateEnumerationKind>(
        state_.action_slots[row][column].kind);
  }
  CandidateEnumerationKind KindAt(int row, std::size_t column) const override {
    if (column < kLimbActionColumns) {
      return Kind(row, static_cast<int>(column));
    }
    const auto metadata = VS::Actors::LiveActorLimbActionMetadata(
        LiveBattleActor(frame_, &state_), static_cast<std::size_t>(row),
        column);
    Require(metadata.has_value(),
            "AI enumeration requires dynamic slot metadata");
    return static_cast<CandidateEnumerationKind>(metadata->kind);
  }
  std::int32_t LimbMaximum(unsigned limb) const override {
    Require(current_id_.has_value() &&
                limb < static_cast<unsigned>(kLimbActionRows),
            "AI enumeration requires readable target limbs");
    const auto maximum =
        Required(frame_.RosterInputs().target_limb_max_hp[*current_id_],
                 "AI enumeration requires captured target limb maxima");
    return maximum[limb];
  }
  std::int16_t TargetHeight() const override {
    const auto target =
        Required(TargetAi(CurrentTarget()),
                 "AI enumeration requires the aimed actor's AI state");
    return target.point_height;
  }
  bool Evaluate(ActionCandidate& candidate, CandidateEnumerationKind kind,
                std::optional<unsigned> action) override {
    const std::size_t action_index = candidate.ActionIndex();
    auto record = RecordOf(candidate);
    const auto* definition =
        action ? &VS::Battle::actionDefinitions[*action] : nullptr;
    if (!EvaluateLiveActionCandidateInContext(
            frame_, &workspace_.result, &state_, &record,
            static_cast<int>(kind), definition, action_index)) {
      return false;
    }
    candidate = CandidateOf(&record);
    candidate.SetActionIndex(action_index);
    return true;
  }
  void Cache(const ActionCandidate& candidate, unsigned action) override {
    const auto record = RecordOf(candidate);
    CacheLiveFallbackActionCandidate(&record,
                                     &VS::Battle::actionDefinitions[action],
                                     workspace_, candidate.ActionIndex());
  }
  void Append(const ActionCandidate& candidate) override {
    LiveCandidateList list(frame_, state_, workspace_.exclusions);
    Require(AppendActionCandidate(list, candidate).has_value(),
            "AI candidate append requires a valid count and exclusion table");
  }
  int Random() override { return VS::Core::NextBiosRand(); }

 private:
  const std::optional<FrameRosterInputs::TargetAi>& TargetAi(
      unsigned id) const {
    Require(id < kCandidateTargetSlots,
            "AI enumeration requires a bounded target ID");
    return frame_.RosterInputs().target_ai[id];
  }

  void RequireCurrentTarget(unsigned id) const {
    Require(current_id_.has_value() && *current_id_ == id,
            "AI enumeration requires the current captured target");
  }

  unsigned CurrentTarget() const {
    Require(current_id_.has_value(),
            "AI enumeration requires a current captured target");
    return *current_id_;
  }

  VS::Battle::Ai::FrameContext& frame_;
  VS::Battle::Ai::ActorAiState& state_;
  VS::Battle::Ai::PlanningWorkspace& workspace_;
  std::size_t next_target_ = 0;
  std::optional<unsigned> current_id_;
};

class LiveCandidateReadiness final
    : public LiveFrameWorld<CandidateReadinessHost> {
 public:
  LiveCandidateReadiness(FrameContext& frame,
                         VS::Battle::Ai::ActorAiState& state)
      : LiveFrameWorld(frame), state_(state) {
    for (std::size_t index = 0; index < kFrameActorSlots; ++index) {
      if (Frame().actors[index] == &state_) slot_ = index;
    }
  }
  int Count() const override { return Valid() ? state_.candidate_count : -1; }
  std::optional<std::size_t> RankedHandle(std::size_t rank) const override {
    if (!Valid() || rank >= std::size(state_.candidate_order)) {
      return std::nullopt;
    }
    const auto* candidate = state_.candidate_order[rank];
    return ReadablePlanningRecord(candidate)
               ? std::optional(reinterpret_cast<std::size_t>(candidate))
               : std::nullopt;
  }
  std::optional<ActionCandidate> Candidate(std::size_t handle) const override {
    const auto* record = Record(handle);
    return record != nullptr ? std::optional(CandidateOf(record))
                             : std::nullopt;
  }
  std::uint16_t ReadinessLevel() const override {
    const auto& room = Frame().room;
    return Valid() && room ? room->readiness_level : 0;
  }
  std::optional<bool> CanAffect(std::size_t handle, unsigned target) override {
    const auto* record = Record(handle);
    if (record == nullptr) return std::nullopt;
    const LiveFrameTargeting host(
        Frame(), state_, LiveFrameTargeting::Relations::kDecidingState);
    const auto result = CanAiActionAffectActor(host, CandidateOf(record),
                                               static_cast<int>(target));
    return Valid() ? result : std::nullopt;
  }
  std::size_t SlotCount(unsigned row) const override {
    return LiveActionSlotCount(Frame(), &state_, static_cast<int>(row));
  }
  std::optional<bool> RefreshUsability(unsigned row, unsigned column) override {
    return RefreshUsabilityAt(row, column);
  }
  std::optional<bool> RefreshUsabilityAt(unsigned row,
                                         std::size_t column) override {
    if (!Valid() || state_.actor_id >= kCandidateTargetSlots) {
      return std::nullopt;
    }
    const auto& inputs =
        Frame()
            .RosterInputs()
            .target_action_usability[static_cast<std::size_t>(state_.actor_id)];
    if (!inputs) return std::nullopt;
    const auto* actor = LiveBattleActor(Frame(), &state_);
    if (actor == nullptr) return std::nullopt;
    FrameActionUsability host(state_, *inputs, *actor);
    const auto result =
        RefreshAiActionUsability(host, static_cast<int>(row), column);
    return Valid() ? result : std::nullopt;
  }
  bool ClearWeight(std::size_t handle) override {
    auto* record = Record(handle);
    if (record == nullptr) return false;
    record->weight = 0;
    return true;
  }
  bool SetFirstRank(std::size_t handle) override {
    auto* record = Record(handle);
    if (record == nullptr) return false;
    state_.candidate_order[0] = record;
    return true;
  }
  bool ClearCount() override {
    if (!Valid()) return false;
    state_.candidate_count = 0;
    return true;
  }
  bool SelectMovementMode() override {
    if (!Valid() || !ReadablePlanningRecord(state_.candidate_order[0])) {
      return false;
    }
    SelectLiveActionMovementMode(
        Frame(),
        reinterpret_cast<VS::Battle::Ai::CandidateReadinessView*>(&state_));
    return Valid();
  }
  std::optional<bool> HasHostileActor() const override {
    constexpr unsigned kHostile = 3;
    if (!Valid() || !Frame().roster) return std::nullopt;
    const auto& roster = Frame().RosterInputs();
    for (const auto slot : roster.order.Ids()) {
      if (slot >= roster.actor_ids.size()) {
        return std::nullopt;
      }
      if (FrameBattleActorBinding(Frame(), slot).Get() == nullptr) {
        return std::nullopt;
      }
      const auto actor_id = roster.actor_ids[slot];
      if (actor_id < 0 || actor_id >= kCandidateTargetSlots) {
        return std::nullopt;
      }
      if (state_.relations[actor_id].classification == kHostile) {
        return true;
      }
    }
    return false;
  }
  bool StoreActionStatus(std::uint8_t status) override {
    if (!Valid()) return false;
    state_.action_status = status;
    return true;
  }

 private:
  // The state must still occupy the slot the frame captured it in.
  bool Valid() const {
    return ReadablePlanningRecord(&state_) && Frame().RoomBindingIsCurrent() &&
           (!slot_ || Frame().Actor(*slot_) == &state_);
  }
  VS::Battle::Ai::ActionCandidateRecord* Record(std::size_t handle) const {
    auto* record =
        reinterpret_cast<VS::Battle::Ai::ActionCandidateRecord*>(handle);
    return Valid() && ReadablePlanningRecord(record) ? record : nullptr;
  }
  VS::Battle::Ai::ActorAiState& state_;
  std::optional<std::size_t> slot_;
};

void RunLivePlanningSimulation(VS::Battle::Ai::FrameContext& frame,
                               std::int32_t time_step,
                               VS::Battle::Ai::PlanningWorkspace& workspace) {
  Require(frame.room.has_value(),
          "Planning simulation requires captured room inputs");
  LivePlanningSimulation host(frame, workspace);
  PlanningSimulationRules rules{
      .poison_interval = RequireLiveStatusCatalog().timings.poison_interval,
      .regeneration_interval =
          RequireLiveStatusCatalog().timings.regeneration_interval};
  std::copy_n(std::begin(VS::Battle::Ai::kTimedStatusFlags),
              rules.timed_status_masks.size(),
              rules.timed_status_masks.begin());
  Require(AdvancePlanningSimulation(time_step, rules, host),
          "Planning simulation refused invalid actor inputs");
}
}  // namespace

bool ApplyLiveSimulatedActionResults(
    ActionRequestRecord* result_workspace,
    std::span<VS::Battle::Ai::ActionTiming, kBattleActorSlotCount> rows) {
  if (!ReadablePlanningBytes(rows.data(), rows.size_bytes(),
                             alignof(VS::Battle::Ai::ActionTiming))) {
    return false;
  }
  auto* workspace =
      reinterpret_cast<VS::Battle::Ai::ReactionRecord*>(result_workspace);
  const auto snapshot = ReadSimulationSnapshot(workspace);
  if (!snapshot) return false;
  const auto& header = snapshot->header;
  if (OverlappingPlanningBytes(rows.data(), rows.size_bytes(), snapshot->source,
                               snapshot->bytes)) {
    return false;
  }
  ActionCost cost{};
  if (header.primary_target.targets_position == 0) {
    if (header.action_id >= std::size(VS::Battle::actionDefinitions)) {
      return false;
    }
    const auto& action = VS::Battle::actionDefinitions[header.action_id];
    cost = {.type = action.type, .cost = action.cost};
  }
  std::array<ActorCondition, kBattleActorSlotCount> conditions{};
  for (std::size_t index = 0; index < rows.size(); ++index) {
    conditions[index] = SimulationConditionOf(rows[index]);
  }
  if (!ApplySimulatedActionResults(conditions, cost,
                                   SimulationEffectOf(header.primary_target),
                                   snapshot->targets) ||
      snapshot->source != workspace) {
    return false;
  }
  for (std::size_t index = 0; index < rows.size(); ++index) {
    rows[index].hp = conditions[index].hp;
    rows[index].mp = conditions[index].mp;
    rows[index].statuses = conditions[index].statuses;
    rows[index].weapon_dp = conditions[index].weapon_dp;
    rows[index].shield_dp = conditions[index].shield_dp;
  }
  return true;
}

std::optional<TargetPoint> CaptureLiveCandidateTargetPosition(
    const FrameContext& frame, unsigned target) {
  if (target >= VS::Actors::kActorTableSlots || !frame.RoomBindingIsCurrent() ||
      ResolveLiveFramePlanningActor(frame, target) == nullptr) {
    return std::nullopt;
  }
  const auto* model = frame.Model(static_cast<int>(target));
  if (model == nullptr) return std::nullopt;
  const auto& position = model->position;
  return TargetPoint{position.x, position.y, position.z};
}

bool SimulateLiveActionCandidate(
    const FrameContext& frame, ActionRequestRecord* result_workspace,
    VS::Battle::Ai::ActorAiState* state,
    std::span<VS::Battle::Ai::ActionTiming, kBattleActorSlotCount> rows,
    const VS::Battle::Ai::ActionCandidateRecord* candidate,
    CandidateSimulationMode mode) {
  if (!frame.RoomBindingIsCurrent()) {
    return RefusePlanning("AI simulation requires a current frame context");
  }
  if (!ReadablePlanningRecord(state) || !ReadablePlanningRecord(candidate) ||
      !ReadablePlanningBytes(rows.data(), rows.size_bytes(),
                             alignof(VS::Battle::Ai::ActionTiming))) {
    return RefusePlanning(
        "AI simulation requires readable state candidate and rows");
  }
  if (!ReadablePlanningBytes(result_workspace, sizeof(ActionRequestRecord),
                             alignof(ActionRequestRecord)) ||
      OverlappingPlanningBytes(rows.data(), rows.size_bytes(), result_workspace,
                               sizeof(ActionRequestRecord)) ||
      OverlappingPlanningBytes(state, sizeof(*state), result_workspace,
                               sizeof(ActionRequestRecord)) ||
      OverlappingPlanningBytes(candidate, sizeof(*candidate), result_workspace,
                               sizeof(ActionRequestRecord))) {
    return RefusePlanning(
        "AI simulation requires a separate complete result workspace");
  }
  LiveCandidateSimulation host(frame, result_workspace, *state, rows);
  return SimulateActionCandidate(host, CandidateOf(candidate), mode);
}

bool UpdateLiveCandidateHitWeight(
    ActionRequestRecord* result_workspace,
    VS::Battle::Ai::ActionCandidateRecord* candidate) {
  if (!ReadablePlanningRecord(candidate)) {
    return RefusePlanning("AI hit weighting requires a readable candidate");
  }
  const auto snapshot = ReadSimulationSnapshot(
      reinterpret_cast<VS::Battle::Ai::ReactionRecord*>(result_workspace));
  if (!snapshot) {
    return RefusePlanning("AI hit weighting requires a complete result tail");
  }
  auto value = CandidateOf(candidate);
  UpdateCandidateHitWeight(value, snapshot->targets);
  *candidate = RecordOf(value);
  return true;
}

bool EvaluateLiveActionCandidate(
    VS::Battle::Ai::FrameContext& frame, ActionRequestRecord* result_workspace,
    VS::Battle::Ai::ActorAiState* state,
    VS::Battle::Ai::ActionCandidateRecord* candidate, int simulation_mode,
    const ActionDefinition* action) {
  return EvaluateLiveActionCandidateInContext(
      frame, result_workspace, state, candidate, simulation_mode, action);
}

int LiveActorHpRatio(const VS::Battle::Ai::ActionTiming* rows, int id) {
  return ActorHpRatio(SimulationConditionOf(ConditionRowOf(rows, id)));
}

int LiveActorMpRatio(const VS::Battle::Ai::ActionTiming* rows, int id) {
  return ActorMpRatio(SimulationConditionOf(ConditionRowOf(rows, id)));
}

int LiveActorEquipmentDpRatio(const VS::Battle::Ai::ActionTiming* rows,
                              int id) {
  return ActorEquipmentDpRatio(SimulationConditionOf(ConditionRowOf(rows, id)));
}

std::optional<bool> RefreshLiveActionCandidateReadiness(
    VS::Battle::Ai::FrameContext& frame, VS::Battle::Ai::ActorAiState* state) {
  if (!frame.roster) {
    VS::Core::Debugf("ai", "AI readiness roster is unavailable: %s",
                     frame.roster.error().c_str());
    return std::nullopt;
  }
  if (!ReadablePlanningRecord(state) ||
      state->actor_id >= kCandidateTargetSlots || state->candidate_count < 0 ||
      state->candidate_count > static_cast<int>(kCandidateCapacity) ||
      !frame.RoomBindingIsCurrent() ||
      (state->candidate_count > 0 && !frame.room)) {
    VS::Core::Debugf("ai", "AI readiness state/count/room is unavailable");
    return std::nullopt;
  }
  LiveCandidateReadiness host(frame, *state);
  return RefreshActionCandidateReadiness(host);
}

LiveCandidateRanking::LiveCandidateRanking(
    VS::Battle::Ai::ActionPlanView* state, int count) {
  Require(state != nullptr, "AI candidate ranking requires a plan view");
  Require(count >= 0 && count <= state->candidate_count &&
              state->candidate_count <=
                  static_cast<int>(std::size(state->candidate_order)),
          "AI candidate ranking count is outside the candidate list");
  entries_ =
      std::span(state->candidate_order).first(static_cast<std::size_t>(count));
  for (std::size_t index = 0; index < entries_.size(); ++index) {
    const VS::Battle::Ai::CandidateEntryView* entry = entries_[index];
    Require(entry != nullptr, "AI candidate ranking contains a null entry");
    ranking_.at(index) = {.score = entry->score,
                          .action = entry->action,
                          .weight = entry->weight,
                          .handle = index};
  }
}

std::span<RankedCandidate> LiveCandidateRanking::Ranking() {
  return std::span(ranking_).first(entries_.size());
}

void LiveCandidateRanking::Apply() {
  std::array<VS::Battle::Ai::CandidateEntryView*, kCandidateCapacity> order{};
  for (std::size_t index = 0; index < entries_.size(); ++index) {
    const std::size_t handle = ranking_.at(index).handle;
    Require(handle < entries_.size(),
            "AI candidate ranking refers past its entries");
    order.at(index) = entries_[handle];
  }
  std::ranges::copy(std::span(order).first(entries_.size()), entries_.begin());
}

void RememberLiveAiActionTarget(const FrameContext& frame,
                                VS::Battle::Ai::ActorAiState* state) {
  Require(state != nullptr, "AI target memory requires an actor state");
  LiveTargetMemory host(frame, *state);
  Require(RememberAiActionTarget(host).has_value(),
          "AI target memory requires a ranked, placed target");
}

void ForgetLiveAiActionTarget(VS::Battle::Ai::ActorAiState* state) {
  Require(state != nullptr, "AI target memory requires an actor state");
  LiveTargetMemory host(*state);
  ForgetAiActionTarget(host);
}

void SelectLiveFallbackAction(VS::Battle::Ai::ActorAiState* state) {
  Require(ReadablePlanningRecord(state) && ReadablePlanningRecord(state->stats),
          "AI fallback selection requires a complete state and stats record");
  LiveFallbackActionSelection host(*state);
  auto choice = CandidateOf(&state->current_choice);
  Require(SelectFallbackAction(choice, host),
          "AI fallback selection refused invalid input");
  StoreLiveCandidate(LiveBattleActor(state), state->current_choice, choice);
}

void CopyLiveActionCandidate(
    VS::Battle::Ai::ActionCandidateRecord* destination,
    const VS::Battle::Ai::ActionCandidateRecord* source) {
  Require(destination != nullptr, "AI candidate copy requires a destination");
  ActionCandidate copy;
  CopyActionCandidate(copy, CandidateOf(source));
  const bool retained =
      VS::Actors::CopyLiveActorCandidateActionSlot(source, destination);
  Require(retained || copy.ActionIndex() < kLimbActionColumns,
          "AI candidate copy lost its action slot");
  *destination = RecordOf(copy);
}

void ApplyLiveSimulatedStatDelta(std::int16_t* value,
                                 const std::int16_t* maximum, int delta,
                                 int operation) {
  Require(value != nullptr && maximum != nullptr,
          "AI simulated stat delta requires a value and its maximum");
  const std::optional<std::int32_t> next = ApplySimulatedStatDelta(
      *value, *maximum, delta, operation == kRestoreOperation);
  Require(next.has_value(), "AI simulated stat delta overflows");
  // Between 0 and the 16-bit maximum, or the maximum itself.
  *value = static_cast<std::int16_t>(*next);
}

void AppendLiveActionCandidate(
    VS::Battle::Ai::ActorAiState* state,
    const VS::Battle::Ai::ActionCandidateRecord* candidate,
    VS::Battle::Ai::PlanningWorkspace& workspace,
    std::optional<std::size_t> action_index) {
  Require(state != nullptr, "AI candidate append requires an actor state");
  LiveCandidateList list(*state, workspace.exclusions);
  auto value = CandidateOf(candidate);
  if (action_index) value.SetActionIndex(*action_index);
  Require(AppendActionCandidate(list, value).has_value(),
          "AI candidate append requires a valid count and exclusion table");
}

void SortLiveActionCandidates(VS::Battle::Ai::ActionPlanView* state) {
  Require(state != nullptr, "AI candidate sort requires a plan view");
  LiveCandidateRanking ranking(state, state->candidate_count);
  Require(SortActionCandidates(ranking.Ranking()),
          "AI candidate sort exceeds the candidate list");
  ranking.Apply();
}

void CopyLivePlanningActorStats(const VS::Battle::ActorStats* source,
                                VS::Battle::ActorStats* destination) {
  Require(source != nullptr && destination != nullptr,
          "AI stat snapshot requires a source and destination");
  CopyPlanningActorStats(
      std::as_bytes(std::span<const VS::Battle::ActorStats, 1>(source, 1)),
      std::as_writable_bytes(
          std::span<VS::Battle::ActorStats, 1>(destination, 1)));
}

bool SnapshotLivePlanningActorStats(
    const FrameContext& frame, std::optional<PlanningStatsSnapshot>& snapshot) {
  if (snapshot) return RefusePlanning("AI stat capture is already active");
  const auto actors = ReadPlanningStatsRows(frame);
  if (!actors || actors->retired != 0) {
    return RefusePlanning("AI stat capture requires the captured actor list");
  }
  if (SnapshotPlanningActorStats(snapshot.emplace(), actors->Live())) {
    return true;
  }
  snapshot.reset();
  return RefusePlanning("AI stat capture requires a valid actor list");
}

void RestoreLivePlanningActorStats(
    const FrameContext& frame, std::optional<PlanningStatsSnapshot>& snapshot) {
  if (!snapshot) FailContract("AI stat restore requires an active capture");
  const auto actors = ReadPlanningStatsRows(frame);
  if (!actors) FailContract("AI stat restore requires the captured actor list");
  if (actors->retired != 0) {
    VS::Core::Debugf("ai", "AI stat restore skips %zu retired actors",
                     actors->retired);
  }
  Require(RestorePlanningActorStats(*snapshot, actors->Live()),
          "AI stat restore requires a valid captured actor list");
  snapshot.reset();
}

void BuildLiveActorActionPlan(VS::Battle::Ai::FrameContext& frame,
                              VS::Battle::Ai::ActorAiState* state,
                              VS::Battle::Ai::PlanningWorkspace& workspace) {
  Require(ReadablePlanningRecord(state),
          "Action planning requires a complete deciding actor state");
  workspace.ResetSimulation();
  LiveActorActionPlan host(frame, *state, workspace);
  Require(BuildActorActionPlan(host),
          "Actor action planning refused invalid inputs");
}

void ReconcileLiveCompletedActionPlan(const FrameContext& frame,
                                      const ActionRequestRecord* request) {
  std::optional<CompletedAction> action;
  if (request != nullptr) {
    Require(ReadablePlanningBytes(request, kTargetOffset,
                                  alignof(ActionRequestRecord)),
            "Completed action reconciliation requires a complete request");
    action = CompletedAction{
        .action_id = request->action_id,
        .performer = request->primary_target.target.target_actor,
        .performer_targets_position =
            request->primary_target.targets_position != 0};
  }
  LiveCompletedActionPlan host(frame, request);
  Require(ReconcileCompletedActionPlan(action, host),
          "Completed action reconciliation refused invalid input");
}

void ReconcileLiveCompletedCombatAction(const FrameContext& frame,
                                        const CombatActionResult& result) {
  const auto source = LiveCombatTarget(result.source);
  const CompletedAction action{
      .action_id = result.intent.action,
      .performer = static_cast<std::uint8_t>(source.target_actor),
      .performer_targets_position = source.targets_position};
  std::vector<CompletedActionTarget> targets;
  targets.reserve(result.hits.size());
  for (const auto& hit : result.hits) {
    const auto target = LiveCombatTarget(hit);
    targets.push_back(
        {.slot = static_cast<std::uint8_t>(target.target_actor),
         .targets_position = target.targets_position,
         .retired = std::holds_alternative<CombatActorTarget>(hit.target) &&
                    target.targets_position});
  }
  LiveCompletedActionPlan host(frame, targets);
  Require(ReconcileCompletedActionPlan(action, host),
          "Completed combat reconciliation refused invalid input");
}

void EnumerateLiveActionCandidates(
    VS::Battle::Ai::FrameContext& frame, VS::Battle::Ai::ActorAiState* state,
    std::int32_t readiness_threshold,
    VS::Battle::Ai::PlanningWorkspace& workspace) {
  Require(ReadablePlanningRecord(state),
          "AI enumeration requires a complete deciding actor state");
  LiveCandidateEnumeration host(frame, *state, workspace);
  Require(EnumerateActionCandidates(
              static_cast<std::uint16_t>(readiness_threshold), host),
          "AI candidate enumeration refused invalid planning inputs");
}

void AdvanceLivePlanningSimulation(VS::Battle::Ai::FrameContext& frame,
                                   std::int32_t time_step,
                                   PlanningWorkspace& workspace) {
  RunLivePlanningSimulation(frame, time_step, workspace);
}

bool CanLiveAiActionAffectActor(
    const VS::Battle::Ai::FrameContext& frame,
    const VS::Battle::Ai::ActorAiState* state,
    const VS::Battle::Ai::ActionCandidateRecord* candidate, int actor_id) {
  Require(state != nullptr, "AI target eligibility requires an actor state");
  const LiveFrameTargeting host(frame, *state);
  const std::optional<bool> affects =
      CanAiActionAffectActor(host, CandidateOf(candidate), actor_id);
  Require(affects.has_value(),
          "AI target eligibility requires an actor and slot in their tables");
  return *affects;
}

bool RefreshLiveAiActionUsability(VS::Battle::Ai::ActorAiState* state, int row,
                                  std::size_t column) {
  Require(state != nullptr, "AI action usability requires an actor state");
  const auto* actor = LiveBattleActor(state);
  Require(actor != nullptr && actor->stats != nullptr,
          "AI action usability requires the actor's battle record");
  LiveActionUsability host(*state, *actor->stats, *actor);
  const std::optional<bool> usable =
      RefreshAiActionUsability(host, row, column);
  Require(usable.has_value(),
          "AI action usability requires a slot and action in their tables");
  return *usable;
}

void RefreshLiveAiResourceRestrictions(VS::Battle::Ai::ActorAiState* state) {
  Require(state != nullptr, "AI resource restrictions require a state");
  const ActorResourceConditions conditions = RefreshAiResourceRestrictions(
      ResourcesOf(StatsOf(*state)), state->max_spell_cost);
  state->resource_status_restricted = conditions.status_restricted ? 1 : 0;
  state->low_mp = conditions.low_mp ? 1 : 0;
  state->low_hp = conditions.low_hp ? 1 : 0;
}

void BuildLiveAiActionMetadata(VS::Battle::Ai::ActorAiState* state) {
  Require(ReadablePlanningRecord(state),
          "AI action metadata requires an actor state");
  LiveActionMetadata host(*state, BattleRoomAiRuntime());
  Require(BuildAiActionMetadata(host),
          "AI action metadata requires slot actions in the action table");
}
}  // namespace VS::Battle::Ai

int VS::Battle::Ai::RefreshActionCandidateReadinessEntry(
    VS::Battle::Ai::CandidateReadinessView* state) {
  LiveFrameOperation frame;
  CaptureLiveActorAiQueryInputs(frame, LiveActorStateStore());
  return VS::Battle::Ai::RefreshLiveActionCandidateReadiness(
             frame, reinterpret_cast<VS::Battle::Ai::ActorAiState*>(state))
      .value_or(false);
}

void VS::Battle::Ai::SelectFallbackActionEntry(
    VS::Battle::Ai::ActorAiState* state) {
  VS::Battle::Ai::SelectLiveFallbackAction(state);
}

void VS::Battle::Ai::ReconcileCompletedActionPlanEntry(
    VS::Battle::Ai::ReactionRecord* completed_action) {
  LiveFrameOperation frame;
  CaptureLiveActorAiQueryInputs(frame, LiveActorStateStore());
  VS::Battle::Ai::ReconcileLiveCompletedActionPlan(
      frame, reinterpret_cast<const ActionRequestRecord*>(completed_action));
}
