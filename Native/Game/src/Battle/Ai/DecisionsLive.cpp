// Hand-maintained (tools/port/owned.csv).
// Live binding for the decision behaviours and movement dispatcher
// (Decisions.cpp).
#include "Battle/Ai/DecisionsLive.hpp"

#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <optional>

#include "Battle/Actor.hpp"
#include "Battle/Ai/ActionExecutionLive.hpp"
#include "Battle/Ai/ActorCleanupLive.hpp"
#include "Battle/Ai/ActorCommandsLive.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/AiViews.hpp"
#include "Battle/Ai/BlockedMovementLive.hpp"
#include "Battle/Ai/CandidateMovementLive.hpp"
#include "Battle/Ai/EngagementLive.hpp"
#include "Battle/Ai/LiveRequire.hpp"
#include "Battle/Ai/Movement.hpp"
#include "Battle/Ai/MovementBehaviorLive.hpp"
#include "Core/Diagnostics.hpp"

namespace VS::Battle::Ai {
namespace {
static_assert(std::size(VS::Battle::Ai::decisionCallbacks) ==
              kDecisionBehaviorCount);
constexpr int kFleeVisibleMode = 1;
constexpr unsigned kFirstNonLocomotionCommand = 9;
constexpr int kAllyRelationship = 2;

VS::Battle::Ai::ActorAiState& StateOf(VS::Battle::Ai::ActorAiState* state) {
  Require(state != nullptr, "AI decision behaviour requires an actor state");
  return *state;
}

VS::Battle::Ai::ActorAiState& StateOf(
    VS::Battle::Ai::DecisionDispatchView* view) {
  return StateOf(reinterpret_cast<VS::Battle::Ai::ActorAiState*>(view));
}

class LiveDecisionActor final : public LiveFrameWorld<DecisionActor> {
 public:
  LiveDecisionActor(FrameContext& frame, VS::Battle::Ai::ActorAiState& state)
      : LiveFrameWorld(frame), binding_(frame, &state) {}

  [[nodiscard]] ActorAiState& State() const {
    return binding_.RequireCurrent();
  }

  [[nodiscard]] bool Fleeing() const override {
    return State().should_flee != 0;
  }
  [[nodiscard]] unsigned ActionStatus() const override {
    return State().action_status;
  }
  int FleeVisibleEnemies() override {
    return FleeLiveVisibleEnemies(
        Frame(),
        reinterpret_cast<VS::Battle::Ai::CandidateMovementView*>(&State()),
        kFleeVisibleMode);
  }
  void WanderAroundSavedCenter() override {
    WanderAroundLiveSavedCenter(Frame(), &State());
  }
  int UpdateCombatPursuit() override {
    return UpdateLiveCombatPursuit(Frame(), &State());
  }
  void PatrolWaypoints() override { PatrolLiveWaypoints(Frame(), &State()); }
  [[nodiscard]] std::optional<PursuitCandidate> BestCandidate() const override {
    const VS::Battle::Ai::ActionCandidateRecord* candidate =
        State().candidate_order[0];
    if (candidate == nullptr) return std::nullopt;
    const auto flies = binding_.CaptureFlightFlag();
    if (!flies) return std::nullopt;
    return PursuitCandidate{.target = static_cast<int>(candidate->target_id),
                            .distance_squared = static_cast<std::uint32_t>(
                                candidate->distance_squared),
                            .extended_reach = *flies};
  }
  int ApproachActor(int target, int distance) override {
    return ApproachLiveActor(Frame(), &State(), target, distance, 0);
  }
  int TrackActorPosition(int target) override {
    return TrackLiveActorPosition(Frame(), &State(), target);
  }
  std::optional<SupportTarget> FindSupportTarget() override {
    std::uint32_t tile = 0;
    const int target = FindLiveActorByRelationship(Frame(), &State(), &tile,
                                                   kAllyRelationship);
    if (target < 0 || static_cast<std::size_t>(target) >=
                          std::size(State().distances_squared)) {
      return std::nullopt;
    }
    return SupportTarget{
        .tile = tile,
        .distance_squared =
            State().distances_squared[static_cast<std::size_t>(target)]};
  }
  void MoveToTile(unsigned tile) override {
    MoveLiveActorToTile(
        Frame(),
        reinterpret_cast<VS::Battle::Ai::CandidateMovementView*>(&State()),
        tile, 0);
  }
  void WanderAroundTile(unsigned tile, int radius) override {
    WanderAroundLiveTile(
        Frame(),
        reinterpret_cast<VS::Battle::Ai::CandidateMovementView*>(&State()),
        tile, radius);
  }
  [[nodiscard]] bool EngagementReady() override {
    return IsLiveEngagementReady(&State());
  }
  [[nodiscard]] int BehaviorMode() const override {
    return State().behavior_mode;
  }
  void ClearBehaviorMode() override { State().behavior_mode = 0; }
  [[nodiscard]] bool CommandIsLocomotion() const override {
    const auto* actor =
        reinterpret_cast<const VS::Battle::Actor*>(State().actor);
    Require(actor != nullptr, "AI locomotion update requires a battle actor");
    return actor->command_opcode < kFirstNonLocomotionCommand;
  }
  void ReleaseReservations() override {
    ReleaseLiveActorAiReservations(Frame(), &State());
  }
  void IssueCommand(int command) override {
    IssueLiveActorCommand(Frame(), &State(), command);
  }
  bool TryExecutePlannedActions() override {
    return TryExecuteLivePlannedActions(Frame(), &State()) != 0;
  }
  bool TryRecoverBlockedMovement() override {
    return TryRecoverLiveBlockedMovement(
               Frame(), reinterpret_cast<VS::Battle::Ai::BlockedRecoveryView*>(
                            &State())) != 0;
  }
  bool RunDecisionBehavior() override {
    auto& state = State();
    const auto callback =
        reinterpret_cast<const SettingsView*>(&state)->decision_callback;
    if (callback == nullptr) return false;
    const bool result = callback(Frame(), &state) != 0;
    static_cast<void>(State());
    return result;
  }

 private:
  FrameActorBinding binding_;
};

template <typename Behavior>
int RunBehavior(FrameContext& frame, VS::Battle::Ai::ActorAiState* state,
                Behavior behavior) {
  LiveDecisionActor actor(frame, StateOf(state));
  return behavior(actor);
}
}  // namespace

int UpdateLivePatrolCombatBehavior(VS::Battle::Ai::FrameContext& frame,
                                   VS::Battle::Ai::ActorAiState* state) {
  return RunBehavior(frame, state, UpdatePatrolCombatBehavior);
}

int UpdateLiveFleeOrWanderBehavior(VS::Battle::Ai::FrameContext& frame,
                                   VS::Battle::Ai::ActorAiState* state) {
  return RunBehavior(frame, state, UpdateFleeOrWanderBehavior);
}

int UpdateLiveAdaptivePursuitBehavior(VS::Battle::Ai::FrameContext& frame,
                                      VS::Battle::Ai::ActorAiState* state) {
  return RunBehavior(frame, state, UpdateAdaptivePursuitBehavior);
}

int UpdateLiveSupportFollowBehavior(VS::Battle::Ai::FrameContext& frame,
                                    VS::Battle::Ai::ActorAiState* state) {
  return RunBehavior(frame, state, UpdateSupportFollowBehavior);
}

int UpdateLiveEngagementApproachBehavior(VS::Battle::Ai::FrameContext& frame,
                                         VS::Battle::Ai::ActorAiState* state) {
  return RunBehavior(frame, state, UpdateEngagementApproachBehavior);
}

void UpdateLiveActorLocomotionMode(VS::Battle::Ai::FrameContext& frame,
                                   VS::Battle::Ai::DecisionDispatchView* view) {
  LiveDecisionActor actor(frame, StateOf(view));
  UpdateActorLocomotionMode(actor);
}

void DispatchLiveMovementBehavior(VS::Battle::Ai::FrameContext& frame,
                                  VS::Battle::Ai::DecisionDispatchView* view) {
  LiveDecisionActor actor(frame, StateOf(view));
  DispatchMovementBehavior(actor);
}

LiveDecisionBehavior SelectLiveDecisionBehavior(std::uint32_t spawn_settings) {
  const std::optional<unsigned> slot = DecisionBehaviorSlot(spawn_settings);
  if (!slot) {
    VS::Core::Warnf(
        "ai",
        "decision behaviour index %u is past the %u-entry table; the "
        "actor wanders instead (#272)",
        DecisionBehaviorIndex(spawn_settings), kDecisionBehaviorCount);
    return nullptr;
  }
  return VS::Battle::Ai::decisionCallbacks[*slot];
}
}  // namespace VS::Battle::Ai
