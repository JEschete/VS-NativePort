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
#include "Battle/Ai/AiViews.hpp"
#include "Battle/Ai/ConditionSnapshotBinding.hpp"
#include "Battle/Ai/DecisionPrimitivesLive.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/LiveRequire.hpp"
#include "Battle/Ai/MovementBehaviorLive.hpp"
#include "Battle/Ai/OrbitingBoss.hpp"
#include "Battle/Ai/PlanningWorkspace.hpp"
#include "Battle/Ai/PlanningWorkspaceLive.hpp"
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

using VS::Core::Gte::SVECTOR;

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
static_assert(offsetof(VS::Battle::ActorStats, movement_class) ==
              kSnapshotMovement.offset);
static_assert(offsetof(VS::Battle::ActorStats, limbs) == kSnapshotLimbs.offset);
static_assert(sizeof(VS::Battle::ActorStats::limbs) == kSnapshotLimbs.size);
static_assert(offsetof(VS::Battle::ActorStats, statuses) ==
              kSnapshotStatuses.offset);
static_assert(std::size(VS::Battle::actionDefinitions) ==
              kActionDefinitionCount);
static_assert(std::size(VS::Battle::Ai::actorAiStates) ==
              kCandidateTargetSlots);
static_assert(
    std::tuple_size_v<decltype(VS::Battle::Ai::ActorAiState::candidates)> ==
    kCandidateCapacity);
static_assert(std::tuple_size_v<
                  decltype(VS::Battle::Ai::ActionPlanView::candidate_order)> ==
              kCandidateCapacity);
constexpr int kRestoreOperation = 2;
constexpr int kAimedSimulationMode = 3;
constexpr auto kTargetOffset = offsetof(ReactionRecord, targets);
PlanningStatsSnapshot liveStatsSnapshot;
static_assert(std::tuple_size_v<decltype(ActionRequestRecord::targets)> ==
              kTargetPreviewCapacity);
static_assert(kTargetOffset == offsetof(ActionRequestRecord, targets));
static_assert(sizeof(VS::Battle::Ai::EngagementActor) ==
              sizeof(VS::Battle::HitResult));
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

std::optional<std::span<const PlanningActorStats>> ReadPlanningStatsRows(
    std::array<PlanningActorStats, kBattleActorSlotCount>& rows,
    const PlanningStatsSnapshot& snapshot) {
  std::size_t count = 0;
  for (const auto* actor = VS::Battle::actors[0]; actor != nullptr;
       actor = VS::Actors::ResolveLiveActorInstance(actor->next)) {
    if (count >= rows.size() || !ReadablePlanningRecord(actor) ||
        actor->id < 0 || actor->id >= kBattleActorSlotCount ||
        !ReadablePlanningRecord(actor->stats)) {
      return std::nullopt;
    }
    auto bytes = std::as_writable_bytes(
        std::span<VS::Battle::ActorStats, 1>(actor->stats, 1));
    if (OverlappingPlanningBytes(bytes.data(), bytes.size(),
                                 snapshot.bytes.data(),
                                 snapshot.bytes.size())) {
      return std::nullopt;
    }
    rows[count++] = {.slot = static_cast<std::size_t>(actor->id),
                     .bytes = bytes};
  }
  return std::span<const PlanningActorStats>(rows).first(count);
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
  return ActionCandidate(std::bit_cast<ActionCandidate::Words>(*candidate));
}

VS::Battle::Ai::ActionCandidateRecord RecordOf(
    const ActionCandidate& candidate) {
  return std::bit_cast<VS::Battle::Ai::ActionCandidateRecord>(
      candidate.RawWords());
}

VS::Battle::Actor* FindFramePlanningActor(const FrameContext& frame,
                                          unsigned actor_id) {
  if (actor_id >= kBattleActorSlotCount ||
      actor_id >= std::size(VS::Battle::actors) || !frame.planning_actors) {
    return nullptr;
  }
  const auto& planning = *frame.planning_actors;
  if (planning.count > planning.entries.size()) return nullptr;
  const FramePlanningActor* captured = nullptr;
  for (std::size_t index = 0; index < planning.count; ++index) {
    const auto& entry = planning.entries[index];
    if (entry.actor_id != actor_id) continue;
    if (captured != nullptr) return nullptr;
    captured = &entry;
  }
  auto* actor =
      captured != nullptr ? ResolveLiveFramePlanningActor(*captured) : nullptr;
  return actor == VS::Battle::actors[actor_id] ? actor : nullptr;
}

class LiveCandidateSimulation final : public CandidateSimulationHost {
 public:
  LiveCandidateSimulation(
      const FrameContext* frame, ActionRequestRecord* result_workspace,
      VS::Battle::Ai::ActorAiState& state,
      std::span<VS::Battle::Ai::ActionTiming, kBattleActorSlotCount> rows)
      : frame_(frame),
        result_workspace_(result_workspace),
        state_(state),
        rows_(rows) {}

  std::optional<TargetPoint> TargetPosition(unsigned target) const override {
    if (frame_ != nullptr) {
      return CaptureLiveCandidateTargetPosition(*frame_, target);
    }
    if (target >= std::size(VS::Actors::actorRecords)) return std::nullopt;
    const auto* actor = VS::Actors::actorRecords[target];
    if (!ReadablePlanningRecord(actor)) return std::nullopt;
    const auto& position = actor->instance.position;
    return TargetPoint{position.vx, position.vy, position.vz};
  }

  std::optional<bool> PreviewLimb(const ActionCandidate& candidate) override {
    if (!Ready(candidate)) return std::nullopt;
    const auto action = static_cast<int>(candidate.Action());
    const auto target = static_cast<int>(candidate.TargetId());
    const auto limb = static_cast<int>(candidate.TargetLimb());
    return frame_ != nullptr
               ? PreviewLiveActionAgainstLimb(*frame_, action, state_.actor_id,
                                              target, limb,
                                              result_workspace_) != 0
               : PreviewLiveActionAgainstLimb(action, state_.actor_id, target,
                                              limb, result_workspace_) != 0;
  }

  std::optional<bool> PreviewAimed(const ActionCandidate& candidate,
                                   const TargetPoint& source,
                                   const TargetPoint& target) override {
    if (!Ready(candidate)) return std::nullopt;
    SVECTOR source_position{source.x, source.y, source.z, source.pad};
    SVECTOR target_position{target.x, target.y, target.z, target.pad};
    const auto action = static_cast<int>(candidate.Action());
    const auto target_id = static_cast<int>(candidate.TargetId());
    const auto limb = static_cast<int>(candidate.TargetLimb());
    return frame_ != nullptr
               ? PreviewLiveActionAgainstActor(
                     *frame_, action, state_.actor_id, target_id, limb,
                     &source_position, &target_position, result_workspace_) != 0
               : PreviewLiveActionAgainstActor(
                     action, state_.actor_id, target_id, limb, &source_position,
                     &target_position, result_workspace_) != 0;
  }

  bool ApplyResults() override {
    return ApplyLiveSimulatedActionResults(result_workspace_, rows_);
  }

 private:
  bool Ready(const ActionCandidate& candidate) const {
    if ((frame_ != nullptr && !frame_->RoomBindingIsCurrent()) ||
        state_.actor_id >= std::size(VS::Battle::actors) ||
        candidate.TargetId() >= std::size(VS::Battle::actors) ||
        (frame_ != nullptr &&
         (state_.actor_id >= kBattleActorSlotCount ||
          candidate.TargetId() >= kBattleActorSlotCount)) ||
        !ReadablePlanningBytes(result_workspace_, sizeof(ActionRequestRecord),
                               alignof(ActionRequestRecord))) {
      return false;
    }
    const auto* source = ActorAt(state_.actor_id);
    const auto* target = ActorAt(candidate.TargetId());
    return ReadablePlanningRecord(source) && ReadablePlanningRecord(target) &&
           ReadablePlanningRecord(source->stats) &&
           ReadablePlanningRecord(target->stats);
  }

  const VS::Battle::Actor* ActorAt(unsigned actor_id) const {
    if (frame_ == nullptr) {
      return actor_id < std::size(VS::Battle::actors)
                 ? VS::Battle::actors[actor_id]
                 : nullptr;
    }
    return FindFramePlanningActor(*frame_, actor_id);
  }

  const FrameContext* frame_;
  ActionRequestRecord* result_workspace_;
  VS::Battle::Ai::ActorAiState& state_;
  std::span<VS::Battle::Ai::ActionTiming, kBattleActorSlotCount> rows_;
};

class LiveCandidateEvaluation final : public CandidateEvaluationHost {
 public:
  LiveCandidateEvaluation(VS::Battle::Ai::FrameContext* frame,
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
    if (frame_ == nullptr) {
      CaptureBattleActorConditions(rows_);
      return true;
    }
    const auto& roster = frame_->RosterInputs();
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
    candidate_ = RecordOf(candidate);
    const bool simulated =
        frame_ != nullptr
            ? SimulateLiveActionCandidate(*frame_, result_workspace_, &state_,
                                          rows_, &candidate_, mode)
            : SimulateLiveActionCandidate(result_workspace_, &state_, rows_,
                                          &candidate_, mode);
    if (!simulated) {
      return false;
    }
    candidate = CandidateOf(&candidate_);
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
    if (frame_ != nullptr) {
      const auto& roster = frame_->RosterInputs();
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
    for (const auto* actor = VS::Battle::actors[0]; actor != nullptr;
         actor = VS::Actors::ResolveLiveActorInstance(actor->next)) {
      if (count >= conditions_.size() || !ReadablePlanningRecord(actor) ||
          actor->id >= kBattleActorSlotCount) {
        return std::nullopt;
      }
      auto& condition = conditions_[count++];
      condition.classification = state_.relations[actor->id].classification;
      if (condition.classification == 1) continue;
      const auto& row = rows_[actor->id];
      const auto* ai_state = VS::Battle::Ai::actorAiStates[row.actor_id];
      if (!ReadablePlanningRecord(ai_state)) return std::nullopt;
      condition.condition = SimulationConditionOf(row);
      condition.action_cost_enabled = ai_state->max_spell_cost != 0;
    }
    return std::span<const CandidateCondition>(conditions_).first(count);
  }

 private:
  VS::Battle::Ai::FrameContext* frame_;
  VS::Battle::Ai::ActorAiState& state_;
  VS::Battle::Ai::ActionCandidateRecord& candidate_;
  ActionRequestRecord* result_workspace_;
  std::array<VS::Battle::Ai::ActionTiming, kBattleActorSlotCount> rows_{};
  std::array<CandidateCondition, kBattleActorSlotCount> conditions_{};
  std::vector<SimulatedActorEffect> hits_;
};

bool EvaluateLiveActionCandidateInContext(
    VS::Battle::Ai::FrameContext* frame, ActionRequestRecord* result_workspace,
    VS::Battle::Ai::ActorAiState* state,
    VS::Battle::Ai::ActionCandidateRecord* candidate, int simulation_mode,
    const ActionDefinition* action) {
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
  LiveCandidateEvaluation host(frame, *state, *candidate, result_workspace);
  if (!EvaluateActionCandidate(value, options, host)) return false;
  *candidate = RecordOf(value);
  return true;
}

const VS::Battle::ActorStats& StatsOf(VS::Battle::Ai::ActorAiState& state) {
  const FrameActorBinding binding(&state);
  const auto* actor = binding.BattleActorForCapture();
  Require(actor != nullptr && actor->stats != nullptr,
          "AI planning requires the actor's stats");
  return *actor->stats;
}

std::uint16_t Half(int value) { return static_cast<std::uint16_t>(value); }

ActorResources ResourcesOf(const VS::Battle::ActorStats& stats,
                           const PlanningSimulationStats* simulated = nullptr) {
  return {
      .hp = Half(simulated != nullptr ? simulated->hp.value : stats.current_hp),
      .max_hp =
          Half(simulated != nullptr ? simulated->hp.maximum : stats.max_hp),
      .mp = Half(simulated != nullptr ? simulated->mp.value : stats.current_mp),
      .max_mp =
          Half(simulated != nullptr ? simulated->mp.maximum : stats.max_mp),
      .weapon_pp = Half(stats.weapon.current_pp),
      .statuses = simulated != nullptr
                      ? simulated->statuses
                      : static_cast<std::uint32_t>(stats.statuses)};
}

class LiveTargetMemory final : public TargetMemoryHost {
 public:
  explicit LiveTargetMemory(VS::Battle::Ai::ActorAiState& state)
      : state_(state) {}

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
    if (VS::Actors::actorRecords[target] == nullptr) return std::nullopt;
    VS::Actors::ActorLocationQuery placement{};
    if (VS::Actors::LiveActorPlacement(static_cast<int>(target), &placement) !=
        0) {
      return std::nullopt;
    }
    return static_cast<std::uint32_t>(placement.location.packed_tile.word);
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
};

class LiveCandidateList final : public CandidateList {
 public:
  LiveCandidateList(VS::Battle::Ai::ActorAiState& state,
                    std::uint8_t (*exclusions)[kCandidateExclusionBytes])
      : state_(state), exclusions_(exclusions) {}

  [[nodiscard]] int Count() const override { return state_.candidate_count; }
  void Store(std::size_t slot, const ActionCandidate& candidate) override {
    VS::Battle::Ai::ActionCandidateRecord& stored =
        std::span(state_.candidates)[slot];
    stored = RecordOf(candidate);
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
  VS::Battle::Ai::ActorAiState& state_;
  std::uint8_t (*exclusions_)[kCandidateExclusionBytes];
};

class LiveActorActionPlan final : public LiveFrameWorld<ActorActionPlanHost> {
 public:
  LiveActorActionPlan(FrameContext& frame, VS::Battle::Ai::ActorAiState& state,
                      ActionRequestRecord* result_workspace)
      : LiveFrameWorld(frame),
        state_(state),
        initial_stats_(state.stats),
        list_(state, VS::Battle::Ai::candidateExclusions),
        result_workspace_(result_workspace) {}

  LiveActorActionPlan(FrameContext& frame, VS::Battle::Ai::ActorAiState& state,
                      VS::Battle::Ai::PlanningWorkspace& workspace)
      : LiveFrameWorld(frame),
        state_(state),
        initial_stats_(state.stats),
        workspace_(&workspace),
        list_(state, workspace.exclusions),
        result_workspace_(&workspace.result) {}

  CandidateList& Candidates() override { return list_; }
  void ResetFallbackCache() override {
    if (workspace_ != nullptr) {
      workspace_->fallback_candidate_count = 0;
      workspace_->fallback_slot_mask = 0;
      return;
    }
    VS::Battle::Ai::fallbackCandidateCount = 0;
    VS::Battle::Ai::fallbackSlotMask = 0;
  }
  bool ClearConfiguredExclusions() override {
    for (int row = 0; row < kLimbActionRows; ++row) {
      for (int column = 0; column < kLimbActionColumns; ++column) {
        std::size_t visited = 0;
        for (auto* actor = VS::Battle::actors[0]; actor != nullptr;
             actor = VS::Actors::ResolveLiveActorInstance(actor->next)) {
          if (++visited > kBattleActorSlotCount ||
              !ReadablePlanningRecord(actor) || actor->id < 0 ||
              actor->id >= kBattleActorSlotCount ||
              !ReadablePlanningRecord(initial_stats_)) {
            return false;
          }
          const auto action =
              initial_stats_->limb_actions[row][column].action_id;
          if (!ClearExclusion(static_cast<unsigned>(actor->id), action)) {
            return false;
          }
        }
      }
    }
    return true;
  }
  std::uint8_t ActorId() const override { return state_.actor_id; }
  bool SnapshotStats() override {
    if (workspace_ != nullptr) {
      return SnapshotLivePlanningActorStats(workspace_->stats_snapshot);
    }
    return SnapshotLivePlanningActorStats();
  }
  void RestoreStats() noexcept override {
    if (workspace_ != nullptr) {
      RestoreLivePlanningActorStats(workspace_->stats_snapshot);
      return;
    }
    RestoreLivePlanningActorStats();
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
    if (workspace_ != nullptr) {
      AdvanceLivePlanningSimulation(Frame(), step, *workspace_);
      return;
    }
    AdvanceLivePlanningSimulation(Frame(), step);
  }
  void Enumerate(std::uint16_t threshold) override {
    Frame().roster = VS::Battle::Ai::CaptureLiveFrameRoster();
    if (workspace_ != nullptr) {
      EnumerateLiveActionCandidates(Frame(), &state_, threshold, *workspace_);
    } else {
      EnumerateLiveActionCandidates(Frame(), &state_, threshold,
                                    result_workspace_);
    }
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
    return true;
  }
  std::optional<ActionCandidate> Pass(std::size_t pass,
                                      std::size_t rank) const override {
    const auto* record = PassRecord(pass, rank);
    if (record == nullptr) return std::nullopt;
    return ActionCandidate(std::bit_cast<ActionCandidate::Words>(*record));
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
    if (workspace_ != nullptr) return workspace_->fallback_candidate_count;
    return VS::Battle::Ai::fallbackCandidateCount;
  }
  std::optional<ActionCandidate> Fallback(std::size_t rank) const override {
    const auto* fallback = workspace_ != nullptr
                               ? workspace_->fallback
                               : VS::Battle::Ai::fallbackCandidates;
    if (rank >= kCandidateCapacity ||
        !ReadablePlanningBytes(
            fallback,
            sizeof(VS::Battle::Ai::CandidateEntryView) * kCandidateCapacity,
            alignof(VS::Battle::Ai::CandidateEntryView))) {
      return std::nullopt;
    }
    return ActionCandidate(
        std::bit_cast<ActionCandidate::Words>(fallback[rank]));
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
    if (VS::Battle::Ai::arenaOrbit == nullptr) return false;
    arena_actor_ = reinterpret_cast<const VS::Battle::Actor*>(state_.actor);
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
    Require(ReadablePlanningRecord(VS::Battle::Ai::arenaOrbit),
            "Action plan requires its current arena state");
    return VS::Battle::Ai::arenaOrbit->plan_saved != 0;
  }
  std::optional<std::uint16_t> ArenaActorSubtype() const override {
    if (!ReadablePlanningRecord(arena_actor_)) return std::nullopt;
    return arena_actor_->sub_type;
  }
  void SetSavedPlanCount(std::uint8_t count) override {
    Require(ReadablePlanningRecord(VS::Battle::Ai::arenaOrbit),
            "Action plan requires writable arena state");
    VS::Battle::Ai::arenaOrbit->saved_plan_count = count;
  }

 private:
  static constexpr int kArenaProgressFlag = 0xA6;
  using ExclusionRow = std::uint8_t[kCandidateExclusionBytes];
  ExclusionRow* Exclusions() const {
    return workspace_ != nullptr ? workspace_->exclusions
                                 : VS::Battle::Ai::candidateExclusions;
  }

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
    auto* passes = workspace_ != nullptr
                       ? workspace_->candidates
                       : VS::Battle::Ai::planningPassCandidates;
    constexpr auto kPassBytes = sizeof(*passes) * kActionPlanPassCount;
    if (pass >= kActionPlanPassCount || rank >= kCandidateCapacity ||
        !ReadablePlanningBytes(passes, kPassBytes,
                               alignof(VS::Battle::Ai::CandidateEntryView)) ||
        OverlappingPlanningBytes(passes, kPassBytes, &state_, sizeof(state_))) {
      return nullptr;
    }
    return &passes[pass][rank];
  }

  VS::Battle::Ai::ActorAiState& state_;
  const VS::Battle::ActorStats* initial_stats_;
  VS::Battle::Ai::PlanningWorkspace* workspace_ = nullptr;
  LiveCandidateList list_;
  ActionRequestRecord* result_workspace_;
  const VS::Battle::Actor* arena_actor_ = nullptr;
};

class LiveCompletedActionPlan final : public CompletedActionPlanHost {
 public:
  explicit LiveCompletedActionPlan(const ActionRequestRecord* request)
      : request_(request) {}
  explicit LiveCompletedActionPlan(
      std::span<const CompletedActionTarget> targets)
      : request_(nullptr), native_targets_(targets) {}

  std::optional<bool> SelectPerformer(unsigned slot) override {
    if (slot >= std::size(VS::Battle::Ai::actorAiStates)) return std::nullopt;
    auto* state = std::span(VS::Battle::Ai::actorAiStates)[slot];
    if (state == nullptr) return false;
    if (!ReadablePlanningRecord(state)) return std::nullopt;
    state_ = state;
    return true;
  }
  std::optional<ActionPlanCommand> PerformerCommand() const override {
    const auto* actor =
        reinterpret_cast<const VS::Battle::Actor*>(State().actor);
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
    if (slot >= std::size(VS::Field::gimmickInstances)) return std::nullopt;
    const auto* object = std::span(VS::Field::gimmickInstances)[slot];
    if (object == nullptr) return CompletedTargetObject{};
    if (!Field::IsLiveGimmickPrefixReadable(object)) return std::nullopt;
    return CompletedTargetObject{.present = true,
                                 .kind = object->object_info.object_id};
  }
  void ForgetTarget() override { ForgetLiveAiActionTarget(&State()); }
  void RememberTarget() override { RememberLiveAiActionTarget(&State()); }

 private:
  VS::Battle::Ai::ActorAiState& State() const {
    Require(state_ != nullptr,
            "Completed action reconciliation requires a selected performer");
    return *state_;
  }

  const ActionRequestRecord* request_;
  std::optional<std::span<const CompletedActionTarget>> native_targets_;
  VS::Battle::Ai::ActorAiState* state_ = nullptr;
};

class LiveTargeting final : public ActionTargetingHost {
 public:
  explicit LiveTargeting(const VS::Battle::Ai::ActorAiState& state)
      : state_(state) {}

  [[nodiscard]] int ActorId() const override { return state_.actor_id; }
  [[nodiscard]] unsigned Classification(int actor_id) const override {
    return state_.relations[actor_id].classification;
  }
  [[nodiscard]] std::optional<ActorResourceConditions> PeerConditions(
      int actor_id) const override {
    const VS::Battle::Ai::ActorAiState* peer =
        VS::Battle::Ai::actorAiStates[actor_id];
    if (peer == nullptr) return std::nullopt;
    return ActorResourceConditions{
        .status_restricted = (peer->resource_status_restricted & 1u) != 0,
        .low_mp = (peer->low_mp & 1u) != 0,
        .low_hp = (peer->low_hp & 1u) != 0};
  }
  [[nodiscard]] std::uint16_t ActionAiFlags(unsigned action) const override {
    return std::bit_cast<std::uint16_t>(
        VS::Battle::actionDefinitions[action].ai_flags);
  }
  [[nodiscard]] bool SlotExcludesSelf(int row, int column) const override {
    return state_.action_slots[row][column].excludes_self != 0;
  }

 private:
  const VS::Battle::Ai::ActorAiState& state_;
};

class LiveFrameTargeting final : public ActionTargetingHost {
 public:
  LiveFrameTargeting(const VS::Battle::Ai::FrameContext& frame,
                     const VS::Battle::Ai::ActorAiState& state)
      : frame_(frame), state_(state) {}

  int ActorId() const override { return state_.actor_id; }
  unsigned Classification(int actor_id) const override {
    Require(actor_id >= 0 && actor_id < kCandidateTargetSlots,
            "AI target classification requires a valid actor ID");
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

 private:
  const std::optional<FrameRosterInputs::TargetAi>& TargetAi(
      int actor_id) const {
    Require(actor_id >= 0 && actor_id < kCandidateTargetSlots,
            "AI target inputs require a valid actor ID");
    return frame_.RosterInputs().target_ai[static_cast<std::size_t>(actor_id)];
  }

  const VS::Battle::Ai::FrameContext& frame_;
  const VS::Battle::Ai::ActorAiState& state_;
};

class LiveActionUsability final : public ActionUsabilityHost {
 public:
  LiveActionUsability(VS::Battle::Ai::ActorAiState& state,
                      const VS::Battle::ActorStats& stats,
                      const PlanningSimulationStats* simulated = nullptr)
      : state_(state), stats_(stats), simulated_(simulated) {}

  [[nodiscard]] unsigned SlotAction(int row, int column) const override {
    return stats_.limb_actions[row][column].action_id;
  }
  [[nodiscard]] ActionCost Action(unsigned action_id) const override {
    const ActionDefinition& action = VS::Battle::actionDefinitions[action_id];
    return {.type = action.type, .cost = action.cost};
  }
  [[nodiscard]] std::int16_t LimbHp(int row) const override {
    return simulated_ != nullptr ? simulated_->limbs[row].value
                                 : stats_.limbs[row].hp;
  }
  [[nodiscard]] ActorResources Resources() const override {
    return ResourcesOf(stats_, simulated_);
  }
  void SetSlotUsable(int row, int column, bool usable) override {
    state_.action_slots[row][column].usable = usable ? 1u : 0u;
  }

 private:
  VS::Battle::Ai::ActorAiState& state_;
  const VS::Battle::ActorStats& stats_;
  const PlanningSimulationStats* simulated_;
};

class FrameActionUsability final : public ActionUsabilityHost {
 public:
  FrameActionUsability(VS::Battle::Ai::ActorAiState& state,
                       const FrameRosterInputs::ActionUsability& inputs)
      : state_(state), inputs_(inputs) {}

  unsigned SlotAction(int row, int column) const override {
    return inputs_.slot_actions[row][column];
  }
  ActionCost Action(unsigned action_id) const override {
    const ActionDefinition& action = VS::Battle::actionDefinitions[action_id];
    return {.type = action.type, .cost = action.cost};
  }
  std::int16_t LimbHp(int row) const override { return inputs_.limb_hp[row]; }
  ActorResources Resources() const override { return inputs_.resources; }
  void SetSlotUsable(int row, int column, bool usable) override {
    state_.action_slots[row][column].usable = usable ? 1u : 0u;
  }

 private:
  VS::Battle::Ai::ActorAiState& state_;
  const FrameRosterInputs::ActionUsability& inputs_;
};

class LiveActionMetadata final : public ActionMetadataHost {
 public:
  explicit LiveActionMetadata(VS::Battle::Ai::ActorAiState& state)
      : state_(state) {}

  [[nodiscard]] unsigned ActorId() const override { return state_.actor_id; }
  [[nodiscard]] unsigned SlotAction(int row, int column) const override {
    return Stats().limb_actions[row][column].action_id;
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
    Require(ReadablePlanningRecord(VS::Battle::Ai::roomAiState),
            "AI action metadata requires the room AI state");
    return VS::Battle::Ai::roomAiState->allows_non_spell_actions != 0;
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
};
class LiveFallbackActionSelection final : public FallbackActionHost {
 public:
  LiveFallbackActionSelection(VS::Battle::Ai::ActorAiState& state,
                              const VS::Battle::ActorStats& stats)
      : state_(state), stats_(stats) {}

  std::optional<FallbackActionSlot> RefreshSlot(int row, int column) override {
    const unsigned action = stats_.limb_actions[row][column].action_id;
    if (!ReadablePlanningRecord(state_.actor) ||
        !ReadablePlanningRecord(state_.actor->stats)) {
      return std::nullopt;
    }
    LiveActionUsability usability(state_, *state_.actor->stats);
    const auto usable = RefreshAiActionUsability(usability, row, column);
    if (!usable) return std::nullopt;
    const auto& slot = state_.action_slots[row][column];
    const bool eligible = *usable && slot.special != 0;
    return FallbackActionSlot{
        .action = action,
        .range_squared = eligible ? slot.range_squared : 0,
        .eligible = eligible};
  }
  bool IgnoresSight(unsigned action) const override {
    return VS::Battle::actionDefinitions[action].ai_flags.ignores_sight != 0;
  }

 private:
  VS::Battle::Ai::ActorAiState& state_;
  const VS::Battle::ActorStats& stats_;
};

class LivePlanningSimulation final : public PlanningSimulationHost {
 public:
  explicit LivePlanningSimulation(
      VS::Battle::Ai::FrameContext& frame,
      VS::Battle::Ai::PlanningWorkspace* workspace = nullptr)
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
      if (auto* state = VS::Battle::Ai::actorAiStates[actor.actor_id]) {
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
    if (workspace_ != nullptr &&
        workspace_->simulated_stats_initialized[index]) {
      if (workspace_->simulated_actor_ids[index] != actor_ids_[index]) {
        return std::nullopt;
      }
      return workspace_->simulated_stats[index];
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
    if (workspace_ != nullptr) {
      workspace_->simulated_stats[index] = result;
      workspace_->simulated_actor_ids[index] = actor_ids_[index];
      workspace_->simulated_stats_initialized[index] = true;
    }
    return result;
  }
  void WriteActor(std::size_t index,
                  const PlanningSimulationStats& result) override {
    if (workspace_ != nullptr) {
      static_cast<void>(ActorAt(index));
      Require(index < count_ &&
                  workspace_->simulated_stats_initialized[index] &&
                  workspace_->simulated_actor_ids[index] == actor_ids_[index],
              "Planning simulation requires its captured projection");
      workspace_->simulated_stats[index] = result;
      return;
    }
    auto& actor = ActorAt(index);
    Require(ReadablePlanningRecord(actor.stats),
            "Planning simulation requires writable captured actor stats");
    auto& stats = *actor.stats;
    stats.current_hp = result.hp.value;
    stats.current_mp = result.mp.value;
    stats.statuses = std::bit_cast<std::int32_t>(result.statuses);
    for (std::size_t limb = 0; limb < result.limbs.size(); ++limb) {
      std::span(stats.limbs)[limb].hp = result.limbs[limb].value;
    }
  }
  bool RefreshRestrictions(std::size_t index) override {
    if (index >= count_) return false;
    auto& binding = actor_states_[index];
    if (!binding) return false;
    state_ = &binding->RequireCurrent();
    if (!ReadablePlanningRecord(state_) ||
        !ReadablePlanningRecord(state_->actor) ||
        !ReadablePlanningRecord(state_->actor->stats)) {
      return false;
    }
    if (workspace_ != nullptr) {
      if (!workspace_->simulated_stats_initialized[index] ||
          workspace_->simulated_actor_ids[index] != actor_ids_[index]) {
        return false;
      }
      auto& actor = ActorAt(index);
      if (!ReadablePlanningRecord(actor.stats)) return false;
      const auto conditions = RefreshAiResourceRestrictions(
          ResourcesOf(*actor.stats, &workspace_->simulated_stats[index]),
          state_->max_spell_cost);
      state_->resource_status_restricted = conditions.status_restricted ? 1 : 0;
      state_->low_mp = conditions.low_mp ? 1 : 0;
      state_->low_hp = conditions.low_hp ? 1 : 0;
      return true;
    }
    RefreshLiveAiResourceRestrictions(state_);
    return true;
  }
  bool RefreshSlot(std::size_t index, int row, int column) override {
    if (workspace_ != nullptr) {
      if (index >= count_ || state_ == nullptr ||
          !workspace_->simulated_stats_initialized[index] ||
          workspace_->simulated_actor_ids[index] != actor_ids_[index]) {
        return false;
      }
      auto& actor = ActorAt(index);
      if (!ReadablePlanningRecord(actor.stats)) return false;
      LiveActionUsability usability(*state_, *actor.stats,
                                    &workspace_->simulated_stats[index]);
      return RefreshAiActionUsability(usability, row, column).has_value();
    }
    static_cast<void>(RefreshLiveAiActionUsability(state_, row, column));
    return true;
  }

 private:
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
  VS::Battle::Ai::PlanningWorkspace* workspace_;
  std::size_t count_ = 0;
  VS::Battle::Ai::ActorAiState* state_ = nullptr;
};

class LiveCandidateEnumeration final : public CandidateEnumerationHost {
 public:
  LiveCandidateEnumeration(VS::Battle::Ai::FrameContext& frame,
                           VS::Battle::Ai::ActorAiState& state,
                           ActionRequestRecord* result_workspace)
      : frame_(frame), state_(state), result_workspace_(result_workspace) {}

  LiveCandidateEnumeration(VS::Battle::Ai::FrameContext& frame,
                           VS::Battle::Ai::ActorAiState& state,
                           VS::Battle::Ai::PlanningWorkspace& workspace)
      : frame_(frame),
        state_(state),
        result_workspace_(&workspace.result),
        workspace_(&workspace) {}

  std::optional<EnumerationSlot> ReadSlot(int row, int column) override {
    if (!ReadablePlanningRecord(state_.stats)) return std::nullopt;
    const auto& metadata = state_.action_slots[row][column];
    EnumerationSlot slot{
        .action = state_.stats->limb_actions[row][column].action_id,
        .usable = metadata.usable != 0};
    if (!slot.usable || slot.action == 0 ||
        slot.action >= kActionDefinitionCount) {
      return slot;
    }
    const auto& action = VS::Battle::actionDefinitions[slot.action];
    slot.minimum_range =
        action.ai_flags.shaped_area != 0 || action.ai_flags.radial_area != 0;
    slot.ignores_sight = action.ai_flags.ignores_sight != 0;
    slot.ignores_obstruction = metadata.ignores_obstruction != 0;
    slot.radius = static_cast<std::uint16_t>(metadata.radius);
    slot.range_squared = metadata.range_squared;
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
  bool CanAffect(const ActionCandidate& candidate, unsigned target) override {
    const LiveFrameTargeting host(frame_, state_);
    const auto affects =
        CanAiActionAffectActor(host, candidate, static_cast<int>(target));
    Require(affects.has_value(),
            "AI target eligibility requires captured actor inputs");
    return *affects;
  }
  bool Excluded(unsigned target, unsigned action) const override {
    const auto* exclusions = workspace_ != nullptr
                                 ? workspace_->exclusions
                                 : VS::Battle::Ai::candidateExclusions;
    Require(ReadablePlanningBytes(
                exclusions,
                std::size_t{kCandidateTargetSlots} * kActionDefinitionCount,
                alignof(std::uint8_t)),
            "AI enumeration requires a complete exclusion table");
    return exclusions[target][action] != 0;
  }
  CandidateEnumerationKind Kind(int row, int column) const override {
    return static_cast<CandidateEnumerationKind>(
        state_.action_slots[row][column].kind);
  }
  std::int16_t LimbMaximum(unsigned limb) const override {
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
    auto record = RecordOf(candidate);
    const auto* definition =
        action ? &VS::Battle::actionDefinitions[*action] : nullptr;
    if (!EvaluateLiveActionCandidateInContext(
            &frame_, result_workspace_, &state_, &record,
            static_cast<int>(kind), definition)) {
      return false;
    }
    candidate = CandidateOf(&record);
    return true;
  }
  void Cache(const ActionCandidate& candidate, unsigned action) override {
    const auto record = RecordOf(candidate);
    if (workspace_ != nullptr) {
      CacheLiveFallbackActionCandidate(
          &record, &VS::Battle::actionDefinitions[action], *workspace_);
    } else {
      CacheLiveFallbackActionCandidate(&record,
                                       &VS::Battle::actionDefinitions[action]);
    }
  }
  void Append(const ActionCandidate& candidate) override {
    const auto record = RecordOf(candidate);
    if (workspace_ != nullptr) {
      AppendLiveActionCandidate(&state_, &record, *workspace_);
    } else {
      AppendLiveActionCandidate(&state_, &record);
    }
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
  ActionRequestRecord* result_workspace_;
  VS::Battle::Ai::PlanningWorkspace* workspace_ = nullptr;
  std::size_t next_target_ = 0;
  std::optional<unsigned> current_id_;
};

class LiveCandidateReadiness final
    : public LiveFrameWorld<CandidateReadinessHost> {
 public:
  LiveCandidateReadiness(FrameContext& frame,
                         VS::Battle::Ai::ActorAiState& state)
      : LiveFrameWorld(frame), state_(state) {
    for (std::size_t index = 0;
         index < std::size(VS::Battle::Ai::actorAiStates); ++index) {
      if (VS::Battle::Ai::actorAiStates[index] == &state_) slot_ = index;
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
    const LiveFrameTargeting host(Frame(), state_);
    const auto result = CanAiActionAffectActor(host, CandidateOf(record),
                                               static_cast<int>(target));
    return Valid() ? result : std::nullopt;
  }
  std::optional<bool> RefreshUsability(unsigned row, unsigned column) override {
    if (!Valid() || state_.actor_id >= kCandidateTargetSlots) {
      return std::nullopt;
    }
    const auto& inputs =
        Frame()
            .RosterInputs()
            .target_action_usability[static_cast<std::size_t>(state_.actor_id)];
    if (!inputs) return std::nullopt;
    FrameActionUsability host(state_, *inputs);
    const auto result = RefreshAiActionUsability(host, static_cast<int>(row),
                                                 static_cast<int>(column));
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
    if (!Valid() || !Frame().roster ||
        state_.actor_id >= Frame().RosterInputs().target_ai.size()) {
      return std::nullopt;
    }
    const auto& roster = Frame().RosterInputs();
    const auto& deciding = roster.target_ai[state_.actor_id];
    if (!deciding) return std::nullopt;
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
      if (deciding->classifications[static_cast<std::size_t>(actor_id)] ==
          kHostile) {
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
  bool Valid() const {
    return ReadablePlanningRecord(&state_) && Frame().RoomBindingIsCurrent() &&
           (!slot_ || VS::Battle::Ai::actorAiStates[*slot_] == &state_);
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
                               VS::Battle::Ai::PlanningWorkspace* workspace) {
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
    std::span<VS::Battle::Ai::ActionTiming, kBattleActorSlotCount> rows) {
  return ApplyLiveSimulatedActionResults(
      reinterpret_cast<ActionRequestRecord*>(VS::Battle::Ai::planningWorkspace),
      rows);
}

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
      FindFramePlanningActor(frame, target) == nullptr) {
    return std::nullopt;
  }
  const auto* model = frame.Model(static_cast<int>(target));
  if (model == nullptr) return std::nullopt;
  const auto& position = model->position;
  return TargetPoint{position.x, position.y, position.z};
}

namespace {
bool SimulateLiveActionCandidateInContext(
    const FrameContext* frame, ActionRequestRecord* result_workspace,
    VS::Battle::Ai::ActorAiState* state,
    std::span<VS::Battle::Ai::ActionTiming, kBattleActorSlotCount> rows,
    const VS::Battle::Ai::ActionCandidateRecord* candidate,
    CandidateSimulationMode mode) {
  if (frame != nullptr && !frame->RoomBindingIsCurrent()) {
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
}  // namespace

bool SimulateLiveActionCandidate(
    VS::Battle::Ai::ActorAiState* state,
    std::span<VS::Battle::Ai::ActionTiming, kBattleActorSlotCount> rows,
    const VS::Battle::Ai::ActionCandidateRecord* candidate,
    CandidateSimulationMode mode) {
  return SimulateLiveActionCandidate(
      reinterpret_cast<ActionRequestRecord*>(VS::Battle::Ai::planningWorkspace),
      state, rows, candidate, mode);
}

bool SimulateLiveActionCandidate(
    const FrameContext& frame, ActionRequestRecord* result_workspace,
    VS::Battle::Ai::ActorAiState* state,
    std::span<VS::Battle::Ai::ActionTiming, kBattleActorSlotCount> rows,
    const VS::Battle::Ai::ActionCandidateRecord* candidate,
    CandidateSimulationMode mode) {
  return SimulateLiveActionCandidateInContext(&frame, result_workspace, state,
                                              rows, candidate, mode);
}

bool SimulateLiveActionCandidate(
    ActionRequestRecord* result_workspace, VS::Battle::Ai::ActorAiState* state,
    std::span<VS::Battle::Ai::ActionTiming, kBattleActorSlotCount> rows,
    const VS::Battle::Ai::ActionCandidateRecord* candidate,
    CandidateSimulationMode mode) {
  return SimulateLiveActionCandidateInContext(nullptr, result_workspace, state,
                                              rows, candidate, mode);
}

bool UpdateLiveCandidateHitWeight(
    VS::Battle::Ai::ActionCandidateRecord* candidate) {
  return UpdateLiveCandidateHitWeight(
      reinterpret_cast<ActionRequestRecord*>(VS::Battle::Ai::planningWorkspace),
      candidate);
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
    VS::Battle::Ai::ActorAiState* state,
    VS::Battle::Ai::ActionCandidateRecord* candidate, int simulation_mode,
    const ActionDefinition* action) {
  return EvaluateLiveActionCandidate(
      reinterpret_cast<ActionRequestRecord*>(VS::Battle::Ai::planningWorkspace),
      state, candidate, simulation_mode, action);
}

bool EvaluateLiveActionCandidate(
    ActionRequestRecord* result_workspace, VS::Battle::Ai::ActorAiState* state,
    VS::Battle::Ai::ActionCandidateRecord* candidate, int simulation_mode,
    const ActionDefinition* action) {
  return EvaluateLiveActionCandidateInContext(
      nullptr, result_workspace, state, candidate, simulation_mode, action);
}

bool EvaluateLiveActionCandidate(
    VS::Battle::Ai::FrameContext& frame, ActionRequestRecord* result_workspace,
    VS::Battle::Ai::ActorAiState* state,
    VS::Battle::Ai::ActionCandidateRecord* candidate, int simulation_mode,
    const ActionDefinition* action) {
  return EvaluateLiveActionCandidateInContext(
      &frame, result_workspace, state, candidate, simulation_mode, action);
}

int LiveActorStatusConditionScore(const VS::Battle::Ai::ActionTiming* row) {
  Require(row != nullptr && ReadablePlanningRecord(row),
          "AI actor status score requires a condition row");
  const VS::Battle::Ai::ActorAiState* state =
      VS::Battle::Ai::actorAiStates[row->actor_id];
  Require(state != nullptr,
          "AI actor status score requires the actor's AI state");
  return ActorStatusConditionScore(SimulationConditionOf(*row),
                                   state->max_spell_cost != 0);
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

void RememberLiveAiActionTarget(VS::Battle::Ai::ActorAiState* state) {
  Require(state != nullptr, "AI target memory requires an actor state");
  LiveTargetMemory host(*state);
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
  LiveFallbackActionSelection host(*state, *state->stats);
  auto choice = CandidateOf(&state->current_choice);
  Require(SelectFallbackAction(choice, host),
          "AI fallback selection refused invalid input");
  state->current_choice = RecordOf(choice);
}

void CopyLiveActionCandidate(
    VS::Battle::Ai::ActionCandidateRecord* destination,
    const VS::Battle::Ai::ActionCandidateRecord* source) {
  Require(destination != nullptr, "AI candidate copy requires a destination");
  ActionCandidate copy;
  CopyActionCandidate(copy, CandidateOf(source));
  *destination = RecordOf(copy);
}

void ApplyLiveSimulatedStatDelta(std::int16_t* value,
                                 const std::int16_t* maximum, int delta,
                                 int operation) {
  Require(value != nullptr && maximum != nullptr,
          "AI simulated stat delta requires a value and its maximum");
  const std::optional<std::int16_t> next = ApplySimulatedStatDelta(
      *value, *maximum, delta, operation == kRestoreOperation);
  Require(next.has_value(), "AI simulated stat delta overflows");
  *value = *next;
}

void AppendLiveActionCandidate(
    VS::Battle::Ai::ActorAiState* state,
    const VS::Battle::Ai::ActionCandidateRecord* candidate) {
  Require(state != nullptr, "AI candidate append requires an actor state");
  LiveCandidateList list(*state, VS::Battle::Ai::candidateExclusions);
  Require(AppendActionCandidate(list, CandidateOf(candidate)).has_value(),
          "AI candidate append requires a valid count and exclusion table");
}

void AppendLiveActionCandidate(
    VS::Battle::Ai::ActorAiState* state,
    const VS::Battle::Ai::ActionCandidateRecord* candidate,
    VS::Battle::Ai::PlanningWorkspace& workspace) {
  Require(state != nullptr, "AI candidate append requires an actor state");
  LiveCandidateList list(*state, workspace.exclusions);
  Require(AppendActionCandidate(list, CandidateOf(candidate)).has_value(),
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

bool SnapshotLivePlanningActorStats() {
  if (!liveStatsSnapshot.bytes.empty() ||
      VS::Battle::Ai::planningStatsSnapshot != nullptr) {
    return RefusePlanning("AI stat capture is already active");
  }
  if (!SnapshotLivePlanningActorStats(liveStatsSnapshot)) return false;
  VS::Battle::Ai::planningStatsSnapshot =
      reinterpret_cast<VS::Battle::ActorStats*>(liveStatsSnapshot.bytes.data());
  return true;
}

bool SnapshotLivePlanningActorStats(PlanningStatsSnapshot& snapshot) {
  if (!snapshot.bytes.empty()) {
    return RefusePlanning("AI stat capture is already active");
  }
  auto* storage = static_cast<std::byte*>(
      Core::Memory::AllocateLiveFromHighEnd(kPlanningStatsTableBytes));
  if (storage == nullptr) {
    return RefusePlanning("AI stat capture has no snapshot storage");
  }
  snapshot = {.bytes = std::span<std::byte>(storage, kPlanningStatsTableBytes)};
  std::array<PlanningActorStats, kBattleActorSlotCount> rows{};
  const auto actors = ReadPlanningStatsRows(rows, snapshot);
  if (actors && SnapshotPlanningActorStats(snapshot, *actors)) {
    return true;
  }
  Core::Memory::FreeLiveFromHighEnd(storage);
  snapshot = {};
  return RefusePlanning("AI stat capture requires a valid disjoint actor list");
}

void RestoreLivePlanningActorStats() {
  const auto storage = liveStatsSnapshot.bytes;
  Require(!storage.empty() &&
              reinterpret_cast<std::byte*>(
                  VS::Battle::Ai::planningStatsSnapshot) == storage.data(),
          "AI stat restore requires its live snapshot allocation");
  RestoreLivePlanningActorStats(liveStatsSnapshot);
  VS::Battle::Ai::planningStatsSnapshot = nullptr;
}

void RestoreLivePlanningActorStats(PlanningStatsSnapshot& snapshot) {
  const auto storage = snapshot.bytes;
  const auto allocation = Core::Memory::LivePayloadContaining(storage.data());
  Require(!storage.empty() && allocation.has_value() &&
              allocation->data() == storage.data() &&
              allocation->size() >= kPlanningStatsTableBytes &&
              storage.size() == kPlanningStatsTableBytes,
          "AI stat restore requires its live snapshot allocation");
  std::array<PlanningActorStats, kBattleActorSlotCount> rows{};
  const auto actors = ReadPlanningStatsRows(rows, snapshot);
  Require(actors.has_value() && RestorePlanningActorStats(snapshot, *actors),
          "AI stat restore requires a valid captured actor list");
  Core::Memory::FreeLiveFromHighEnd(storage.data());
  snapshot = {};
}

void BuildLiveActorActionPlan(VS::Battle::Ai::FrameContext& frame,
                              VS::Battle::Ai::ActorAiState* state) {
  BuildLiveActorActionPlan(frame, state,
                           reinterpret_cast<ActionRequestRecord*>(
                               VS::Battle::Ai::planningWorkspace));
}

void BuildLiveActorActionPlan(VS::Battle::Ai::FrameContext& frame,
                              VS::Battle::Ai::ActorAiState* state,
                              ActionRequestRecord* result_workspace) {
  Require(ReadablePlanningRecord(state),
          "Action planning requires a complete deciding actor state");
  LiveActorActionPlan host(frame, *state, result_workspace);
  Require(BuildActorActionPlan(host),
          "Actor action planning refused invalid inputs");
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

void ReconcileLiveCompletedActionPlan(const ActionRequestRecord* request) {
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
  LiveCompletedActionPlan host(request);
  Require(ReconcileCompletedActionPlan(action, host),
          "Completed action reconciliation refused invalid input");
}

void ReconcileLiveCompletedCombatAction(const CombatActionResult& result) {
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
  LiveCompletedActionPlan host(targets);
  Require(ReconcileCompletedActionPlan(action, host),
          "Completed combat reconciliation refused invalid input");
}

void EnumerateLiveActionCandidates(VS::Battle::Ai::ActorAiState* state,
                                   std::int32_t readiness_threshold) {
  VS::Battle::Ai::FrameContext frame;
  frame.room_generation =
      VS::Battle::Ai::CaptureLiveFrameContinuation().room_generation;
  VS::Battle::Ai::CaptureLiveFrameActorBindings(frame);
  frame.roster = VS::Battle::Ai::CaptureLiveFrameRoster();
  EnumerateLiveActionCandidates(frame, state, readiness_threshold);
}

void EnumerateLiveActionCandidates(VS::Battle::Ai::FrameContext& frame,
                                   VS::Battle::Ai::ActorAiState* state,
                                   std::int32_t readiness_threshold) {
  EnumerateLiveActionCandidates(frame, state, readiness_threshold,
                                reinterpret_cast<ActionRequestRecord*>(
                                    VS::Battle::Ai::planningWorkspace));
}

void EnumerateLiveActionCandidates(VS::Battle::Ai::FrameContext& frame,
                                   VS::Battle::Ai::ActorAiState* state,
                                   std::int32_t readiness_threshold,
                                   ActionRequestRecord* result_workspace) {
  Require(ReadablePlanningRecord(state),
          "AI enumeration requires a complete deciding actor state");
  LiveCandidateEnumeration host(frame, *state, result_workspace);
  Require(EnumerateActionCandidates(
              static_cast<std::uint16_t>(readiness_threshold), host),
          "AI candidate enumeration refused invalid planning inputs");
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

void AdvanceLivePlanningSimulation(std::int32_t time_step) {
  VS::Battle::Ai::FrameContext frame;
  frame.room_generation =
      VS::Battle::Ai::CaptureLiveFrameContinuation().room_generation;
  frame.room =
      VS::Battle::Ai::CaptureFrameRoomInputs(VS::Battle::Ai::roomAiState);
  VS::Battle::Ai::CaptureLiveFrameActorBindings(frame);
  frame.planning_actors = VS::Battle::Ai::CaptureLiveFramePlanningActors();
  AdvanceLivePlanningSimulation(frame, time_step);
}

void AdvanceLivePlanningSimulation(VS::Battle::Ai::FrameContext& frame,
                                   std::int32_t time_step) {
  RunLivePlanningSimulation(frame, time_step, nullptr);
}

void AdvanceLivePlanningSimulation(VS::Battle::Ai::FrameContext& frame,
                                   std::int32_t time_step,
                                   PlanningWorkspace& workspace) {
  RunLivePlanningSimulation(frame, time_step, &workspace);
}

void InvalidateLivePlanningStatsSnapshot() {
  liveStatsSnapshot = {};
  VS::Battle::Ai::planningStatsSnapshot = nullptr;
}

bool CanLiveAiActionAffectActor(
    const VS::Battle::Ai::ActorAiState* state,
    const VS::Battle::Ai::ActionCandidateRecord* candidate, int actor_id) {
  Require(state != nullptr, "AI target eligibility requires an actor state");
  const LiveTargeting host(*state);
  const std::optional<bool> affects =
      CanAiActionAffectActor(host, CandidateOf(candidate), actor_id);
  Require(affects.has_value(),
          "AI target eligibility requires an actor and slot in their tables");
  return *affects;
}

bool RefreshLiveAiActionUsability(VS::Battle::Ai::ActorAiState* state, int row,
                                  int column) {
  Require(state != nullptr, "AI action usability requires an actor state");
  LiveActionUsability host(*state, StatsOf(*state));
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
  LiveActionMetadata host(*state);
  Require(BuildAiActionMetadata(host),
          "AI action metadata requires slot actions in the action table");
}
}  // namespace VS::Battle::Ai

int VS::Battle::Ai::RefreshActionCandidateReadinessEntry(
    VS::Battle::Ai::CandidateReadinessView* state) {
  LiveFrameOperation frame;
  CaptureLiveActorAiQueryInputs(frame);
  return VS::Battle::Ai::RefreshLiveActionCandidateReadiness(
             frame, reinterpret_cast<VS::Battle::Ai::ActorAiState*>(state))
      .value_or(false);
}

void VS::Battle::Ai::ApplySimulatedActionResultsEntry(
    VS::Battle::Ai::ActionTiming* rows) {
  if (rows == nullptr) return;
  static_cast<void>(VS::Battle::Ai::ApplyLiveSimulatedActionResults(
      std::span<VS::Battle::Ai::ActionTiming,
                VS::Battle::Ai::kBattleActorSlotCount>(
          rows, VS::Battle::Ai::kBattleActorSlotCount)));
}

void VS::Battle::Ai::SimulateActionCandidateEntry(
    VS::Battle::Ai::ActorAiState* state, VS::Battle::Ai::ActionTiming* rows,
    VS::Battle::Ai::ActionCandidateRecord* candidate, int mode) {
  constexpr int kAimedMode = 3;
  if (rows != nullptr &&
      VS::Battle::Ai::SimulateLiveActionCandidate(
          state,
          std::span<VS::Battle::Ai::ActionTiming,
                    VS::Battle::Ai::kBattleActorSlotCount>(
              rows, VS::Battle::Ai::kBattleActorSlotCount),
          candidate,
          mode == kAimedMode
              ? VS::Battle::Ai::CandidateSimulationMode::kAimed
              : VS::Battle::Ai::CandidateSimulationMode::kLimb)) {
    return;
  }
  VS::Core::Errorf("ai", "AI candidate simulation entry refused invalid input");
  std::abort();
}

void VS::Battle::Ai::UpdateCandidateHitWeightEntry(
    VS::Battle::Ai::ActionCandidateRecord* candidate) {
  if (VS::Battle::Ai::UpdateLiveCandidateHitWeight(candidate)) return;
  VS::Core::Errorf("ai", "AI candidate hit-weight entry refused invalid input");
  std::abort();
}

void VS::Battle::Ai::EvaluateActionCandidateEntry(
    VS::Battle::Ai::ActorAiState* state,
    VS::Battle::Ai::ActionCandidateRecord* candidate, int mode,
    ActionDefinition* action) {
  if (VS::Battle::Ai::EvaluateLiveActionCandidate(state, candidate, mode,
                                                  action)) {
    return;
  }
  VS::Core::Errorf("ai", "AI candidate evaluation entry refused invalid input");
  std::abort();
}

void VS::Battle::Ai::SelectFallbackActionEntry(
    VS::Battle::Ai::ActorAiState* state) {
  VS::Battle::Ai::SelectLiveFallbackAction(state);
}

void VS::Battle::Ai::AdvancePlanningSimulationEntry(int time_step) {
  VS::Battle::Ai::AdvanceLivePlanningSimulation(time_step);
}

void VS::Battle::Ai::EnumerateActionCandidatesEntry(
    VS::Battle::Ai::ActorAiState* state, int readiness_threshold) {
  VS::Battle::Ai::EnumerateLiveActionCandidates(state, readiness_threshold);
}

void VS::Battle::Ai::BuildActorActionPlanEntry(
    VS::Battle::Ai::ActorAiState* state) {
  LiveFrameOperation frame;
  CaptureLiveActorAiQueryInputs(frame);
  VS::Battle::Ai::BuildLiveActorActionPlan(frame, state);
}

void VS::Battle::Ai::ReconcileCompletedActionPlanEntry(
    VS::Battle::Ai::ReactionRecord* completed_action) {
  VS::Battle::Ai::ReconcileLiveCompletedActionPlan(
      reinterpret_cast<const ActionRequestRecord*>(completed_action));
}
