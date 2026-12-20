// Hand-maintained (tools/port/owned.csv).
// Live binding for the battle AI decision gates (DecisionPrimitives.cpp).
#include "Battle/Ai/DecisionPrimitivesLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <span>
#include <type_traits>

#include "Actors/ActorSpawningLive.hpp"
#include "Battle/Action.hpp"
#include "Battle/ActionTable.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/AiViews.hpp"
#include "Battle/Ai/EngagementLive.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/LiveRequire.hpp"
#include "Battle/Ai/PlanningPrimitivesLive.hpp"
#include "Battle/Ai/PlanningWorkspaceLive.hpp"
#include "Battle/Ai/RoomAiMap.hpp"
#include "Battle/Damage.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/RandomLive.hpp"
#include "Field/Gimmicks.hpp"

using VS::Battle::ActionDefinition;

namespace VS::Battle::Ai {
namespace {
static_assert(sizeof(VS::Battle::Ai::ActionCandidateRecord) ==
              sizeof(ActionCandidate::Words));
static_assert(sizeof(VS::Battle::Ai::CandidateEntryView) ==
              sizeof(ActionCandidate::Words));
static_assert(std::size(VS::Field::gimmickInstances) == kCandidateTargetSlots);
static_assert(std::size(VS::Battle::actionDefinitions) ==
              kActionDefinitionCount);
static_assert(std::tuple_size_v<
                  decltype(VS::Battle::Ai::ActorAiState::distances_squared)> ==
              kCandidateTargetSlots);
// Movement passes its target approach view, which aliases the AI state.
static_assert(offsetof(VS::Battle::Ai::TargetApproachView, distances_squared) ==
              offsetof(VS::Battle::Ai::ActorAiState, distances_squared));
constexpr std::uint32_t kRelationReady = 0x80000000;
constexpr std::uint32_t kRelationInSight = 1u << 2;
constexpr int kSteppingLocomotion = 1;

const VS::Battle::Ai::ActorAiState& StateOf(
    const VS::Battle::Ai::ActorAiState* state) {
  Require(state != nullptr, "AI decision gate requires an actor state");
  return *state;
}

const ActionDefinition& RequireActionDefinition(std::size_t runtime_index) {
  const ActionDefinition* definition =
      VS::Battle::ActionDefinitionAt(runtime_index);
  Require(definition != nullptr,
          "AI targeting flag requires an action in the action table");
  return *definition;
}

ActionCandidate CandidateOf(
    const VS::Battle::Ai::ActionCandidateRecord* candidate) {
  Require(candidate != nullptr, "AI decision gate requires a candidate");
  ActionCandidate result(std::bit_cast<ActionCandidate::Words>(*candidate));
  if (const auto index = VS::Actors::LiveActorCandidateActionSlot(candidate)) {
    result.SetSelection(*index);
  }
  return result;
}

ActionCooldown CooldownOf(const VS::Battle::Ai::ActorAiState& state) {
  return {.uses_room_action_delay = state.temporary_ashley_alliance != 0,
          .action_delay = state.action_delay,
          .minimum_action_delay = state.min_action_delay};
}

bool HasGimmick(unsigned target) {
  return VS::Field::gimmickInstances[target] != nullptr;
}

bool HasFrameGimmick(const VS::Battle::Ai::FrameContext& frame,
                     unsigned target) {
  const auto& gimmicks =
      Required(frame.gimmicks, "AI execution requires captured gimmick inputs");
  return gimmicks[target].has_value();
}

std::int16_t SignedHalf(int value) {
  return std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(value));
}

class FrameActorProximity {
 public:
  FrameActorProximity(const VS::Battle::Ai::FrameContext& frame,
                      const VS::Battle::Ai::ActorAiState& state) {
    const auto ids = frame.RosterInputs().order.Ids();
    for (const std::uint8_t id : ids) {
      Require(count_ < actors_.size() && id < kCandidateTargetSlots,
              "AI proximity frame requires bounded actor IDs");
      ActorProximity& entry = actors_.at(count_++);
      entry.classification = state.relations[id].classification;
      if (const auto* model = frame.Model(id)) {
        entry.tile =
            GridTile{.x = model->current_tile.x, .z = model->current_tile.z};
      }
    }
  }

  [[nodiscard]] std::span<const ActorProximity> Actors() const {
    return std::span(actors_).first(count_);
  }

 private:
  std::array<ActorProximity, kCandidateTargetSlots> actors_{};
  std::size_t count_ = 0;
};

std::optional<bool> FrameHostileNear(const VS::Battle::Ai::FrameContext& frame,
                                     const VS::Battle::Ai::ActorAiState& state,
                                     unsigned target) {
  const auto& gimmicks =
      Required(frame.gimmicks, "AI proximity requires captured gimmick inputs");
  Require(gimmicks[target].has_value(),
          "AI proximity check requires a captured target gimmick");
  const auto& gimmick = *gimmicks[target];
  const FrameActorProximity actors(frame, state);
  return HasNearbyEnemy(GridTile{.x = gimmick.tile_x, .z = gimmick.tile_z},
                        actors.Actors());
}

class LiveExecutionHost final : public ActionExecutionHost {
 public:
  LiveExecutionHost(const VS::Battle::Ai::FrameContext& frame,
                    const VS::Battle::Ai::ActorAiState& state)
      : frame_(frame), state_(state) {}

  [[nodiscard]] std::uint16_t ReadinessLevel() const override {
    return Required(frame_.room, "AI execution check requires room state")
        .readiness_level;
  }
  [[nodiscard]] ActionCooldown Cooldown() const override {
    return CooldownOf(state_);
  }
  [[nodiscard]] bool TargetIsGimmick(unsigned target) const override {
    return HasFrameGimmick(frame_, target);
  }
  [[nodiscard]] std::int32_t DistanceSquared(unsigned target) const override {
    return std::bit_cast<std::int32_t>(state_.distances_squared[target]);
  }
  [[nodiscard]] TargetRelation Relation(unsigned target) const override {
    const auto bits = std::bit_cast<std::uint32_t>(state_.relations[target]);
    return {.ready = (bits & kRelationReady) != 0,
            .in_sight = (bits & kRelationInSight) != 0,
            .obstructed = state_.relations[target].blocked != 0};
  }
  [[nodiscard]] std::optional<bool> HostileNearGimmick(
      unsigned target) const override {
    return FrameHostileNear(frame_, state_, target);
  }
  [[nodiscard]] std::optional<bool> AshleyMoving() const override {
    const auto* ashley = frame_.Model(0);
    if (ashley == nullptr) return std::nullopt;
    return ashley->movement_mode != 0 ||
           ashley->locomotion_state == kSteppingLocomotion;
  }

 private:
  const VS::Battle::Ai::FrameContext& frame_;
  const VS::Battle::Ai::ActorAiState& state_;
};

const VS::Battle::Actor& TargetActor(int action, int actor_id) {
  Require(action >= 0,
          "AI targeting flag requires an action in the action table");
  (void)RequireActionDefinition(static_cast<std::size_t>(action));
  Require(actor_id >= 0 && static_cast<std::size_t>(actor_id) <
                               std::size(VS::Battle::actors),
          "AI targeting flag requires an ID in the battle actor table");
  const VS::Battle::Actor* actor = VS::Battle::actors[actor_id];
  Require(actor != nullptr && actor->stats != nullptr,
          "AI targeting flag requires the actor's stats");
  return *actor;
}

unsigned TargetEnemyClass(const VS::Battle::Ai::FrameContext& frame, int action,
                          int actor_id) {
  Require(action >= 0,
          "AI targeting flag requires an action in the action table");
  (void)RequireActionDefinition(static_cast<std::size_t>(action));
  Require(actor_id >= 0 &&
              static_cast<std::size_t>(actor_id) < kCandidateTargetSlots,
          "AI targeting flag requires an ID in the battle actor table");
  return VS::Battle::Ai::Required(
      frame.RosterInputs().enemy_classes[static_cast<std::size_t>(actor_id)],
      "AI targeting flag requires the captured actor's stats");
}

std::uint16_t ActionAiFlags(unsigned action) {
  return std::bit_cast<std::uint16_t>(RequireActionDefinition(action).ai_flags);
}

class LiveFallbackCache final : public FallbackCandidateCache {
 public:
  LiveFallbackCache(VS::Battle::Ai::PlanningWorkspace& workspace,
                    std::size_t limb_count)
      : workspace_(workspace), limb_count_(limb_count) {}

  std::size_t LimbCount() const override { return limb_count_; }
  bool Contains(
      const Actors::ActorActionSlotSelection& selection) const override {
    for (int index = 0; index < workspace_.fallback_candidate_count &&
                        index < static_cast<int>(kFallbackCandidateCapacity);
         ++index) {
      const auto& stored = workspace_.fallback_selections[index];
      if (stored.limb == selection.limb && stored.index == selection.index) {
        return true;
      }
    }
    return false;
  }
  [[nodiscard]] std::uint32_t SlotMask() const override {
    return std::bit_cast<std::uint32_t>(workspace_.fallback_slot_mask);
  }
  void SetSlotMask(std::uint32_t mask) override {
    workspace_.fallback_slot_mask = std::bit_cast<std::int32_t>(mask);
  }
  [[nodiscard]] int Count() const override {
    return workspace_.fallback_candidate_count;
  }
  [[nodiscard]] bool Store(std::size_t index,
                           const ActionCandidate& candidate) override {
    if (index >= std::size(workspace_.fallback)) return false;
    std::span(workspace_.fallback)[index] =
        std::bit_cast<VS::Battle::Ai::CandidateEntryView>(candidate.RawWords());
    std::span(workspace_.fallback_selections)[index] = candidate.Selection();
    return true;
  }
  void SetCount(int count) override {
    workspace_.fallback_candidate_count = static_cast<std::int32_t>(count);
  }

 private:
  VS::Battle::Ai::PlanningWorkspace& workspace_;
  std::size_t limb_count_;
};

class LiveCandidateRandom final : public CandidateRandom {
 public:
  [[nodiscard]] int Next() override { return VS::Core::NextBiosRand(); }
};
}  // namespace

bool DoesLiveActionRequireCooldown(
    const VS::Battle::Ai::ActorAiState* state,
    const VS::Battle::Ai::ActionCandidateRecord* candidate) {
  const ActionCandidate typed = CandidateOf(candidate);
  return DoesActionRequireCooldown(CooldownOf(StateOf(state)), typed,
                                   HasGimmick(typed.TargetId()));
}

bool IsLiveActionCooldownReady(
    const VS::Battle::Ai::ActorAiState* state,
    const VS::Battle::Ai::ActionCandidateRecord* candidate) {
  const ActionCandidate typed = CandidateOf(candidate);
  return IsActionCooldownReady(CooldownOf(StateOf(state)), typed,
                               HasGimmick(typed.TargetId()));
}

bool HasLiveNearbyEnemy(const VS::Battle::Ai::FrameContext& frame,
                        const VS::Battle::Ai::ActorAiState* state, int target) {
  Require(target >= 0 && target < kCandidateTargetSlots,
          "AI proximity check requires a target in the gimmick table");
  const std::optional<bool> hostile_near =
      FrameHostileNear(frame, StateOf(state), static_cast<unsigned>(target));
  Require(hostile_near.has_value(),
          "AI proximity check requires each hostile actor's model");
  return *hostile_near;
}

bool CanExecuteLiveActionCandidate(
    const VS::Battle::Ai::FrameContext& frame,
    const VS::Battle::Ai::ActorAiState* state,
    const VS::Battle::Ai::ActionCandidateRecord* candidate) {
  const LiveExecutionHost host(frame, StateOf(state));
  const std::optional<bool> executable =
      CanExecuteActionCandidate(host, CandidateOf(candidate));
  Require(executable.has_value(),
          "AI execution check requires Ashley's and each hostile's model");
  return *executable;
}

int ScoreLiveActorCondition(int status, int hp, int mp, int dp) {
  const std::optional<std::int32_t> score =
      ScoreActorCondition({.status = status,
                           .hp = SignedHalf(hp),
                           .mp = SignedHalf(mp),
                           .dp = SignedHalf(dp)});
  Require(score.has_value(), "AI condition score overflows its signed range");
  return *score;
}

int IsLiveActionHarmfulToActor(int action, int actor_id) {
  const VS::Battle::Actor& actor = TargetActor(action, actor_id);
  const auto id = static_cast<unsigned>(action);
  return static_cast<int>(
      IsActionHarmfulToActor(id, ActionAiFlags(id), actor.stats->enemy_class));
}

int IsLiveActionBeneficialToActor(int action, int actor_id) {
  const VS::Battle::Actor& actor = TargetActor(action, actor_id);
  const auto id = static_cast<unsigned>(action);
  return static_cast<int>(IsActionBeneficialToActor(id, ActionAiFlags(id),
                                                    actor.stats->enemy_class));
}

int IsLiveActionHarmfulToActor(const VS::Battle::Ai::FrameContext& frame,
                               int action, int actor_id) {
  const unsigned enemy_class = TargetEnemyClass(frame, action, actor_id);
  const auto id = static_cast<unsigned>(action);
  return static_cast<int>(
      IsActionHarmfulToActor(id, ActionAiFlags(id), enemy_class));
}

int IsLiveActionBeneficialToActor(const VS::Battle::Ai::FrameContext& frame,
                                  int action, int actor_id) {
  const unsigned enemy_class = TargetEnemyClass(frame, action, actor_id);
  const auto id = static_cast<unsigned>(action);
  return static_cast<int>(
      IsActionBeneficialToActor(id, ActionAiFlags(id), enemy_class));
}

void CacheLiveFallbackActionCandidate(
    const VS::Battle::Ai::ActionCandidateRecord* candidate,
    const ActionDefinition* action,
    VS::Battle::Ai::PlanningWorkspace& workspace,
    std::optional<Actors::ActorActionSlotSelection> selection,
    std::size_t limb_count) {
  Require(action != nullptr, "AI fallback cache requires an action");
  LiveFallbackCache cache(workspace, limb_count);
  auto value = CandidateOf(candidate);
  if (selection) value.SetSelection(*selection);
  Require(CacheFallbackActionCandidate(cache, value,
                                       action->ai_flags.fallback_eligible != 0)
              .has_value(),
          "AI fallback cache requires a valid slot, count and storage");
}

void PromoteLiveRandomizedActionCandidate(VS::Battle::Ai::ActionPlanView* state,
                                          int count) {
  LiveCandidateRanking ranking(state, count);
  LiveCandidateRandom random;
  Require(
      PromoteRandomizedActionCandidate(ranking.Ranking(), random).has_value(),
      "AI candidate promotion cannot rank its candidates");
  ranking.Apply();
}

int NextLiveActorRandomMasked(VS::Battle::Ai::FrameContext& frame, int range) {
  ActorRandomState random{.accumulator = frame.randomState,
                          .step = frame.lastBudgetTick};
  const std::optional<int> value = NextActorRandomMasked(random, range);
  Require(value.has_value(),
          "AI random draw requires a positive range and a bounded sum");
  frame.randomState = random.accumulator;
  return *value;
}

bool IsLiveAiTargetBeyondNearRadius(const void* view, int target,
                                    int /*range*/) {
  Require(view != nullptr && target >= 0 && target < kCandidateTargetSlots,
          "AI near-target query requires a state and a valid target");
  const auto& state = *static_cast<const VS::Battle::Ai::ActorAiState*>(view);
  return IsAiTargetBeyondNearRadius(
      state.distances_squared[static_cast<std::size_t>(target)]);
}

bool CanApproachLiveEngagedTarget(
    VS::Battle::Ai::FrameContext& frame,
    const VS::Battle::Ai::ActorAiState* state,
    const VS::Battle::Ai::ActionCandidateRecord* candidate) {
  const VS::Battle::Ai::ActorAiState& actor = StateOf(state);
  const ActionCandidate typed = CandidateOf(candidate);
  std::optional<EngagementRoster> roster;
  if (frame.room) roster = frame.room->engagement;
  const std::optional<bool> approach = CanApproachEngagedTarget(
      actor.actor_id,
      {.engaged_frames = actor.engagement_frames,
       .cooldown_frames = actor.engagement_cooldown_frames,
       .grace_frames = actor.reengagement_grace_frames},
      roster.has_value() ? &*roster : nullptr,
      actor.relations[typed.TargetId()].active != 0);
  Require(approach.has_value(),
          "AI approach gate requires a valid actor and room state");
  return *approach;
}

bool CanApproachLiveEngagedTarget(
    const VS::Battle::Ai::ActorAiState* state,
    const VS::Battle::Ai::ActionCandidateRecord* candidate) {
  VS::Battle::Ai::FrameContext frame;
  CaptureFrameRoomBinding(frame, BattleRoomAiRuntime());
  return CanApproachLiveEngagedTarget(frame, state, candidate);
}
}  // namespace VS::Battle::Ai
