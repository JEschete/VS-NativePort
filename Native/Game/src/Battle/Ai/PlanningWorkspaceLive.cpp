#include "Battle/Ai/PlanningWorkspaceLive.hpp"

#include <cstddef>
#include <optional>
#include <stdexcept>
#include <vector>

#include "Battle/Actor.hpp"
#include "Battle/Ai/ActionPlanning.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/ActorStateStore.hpp"
#include "Battle/Ai/AiViews.hpp"
#include "Battle/Ai/EngagementLive.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/LiveRequire.hpp"
#include "Battle/Ai/Movement.hpp"
#include "Battle/Ai/MovementBehaviorLive.hpp"
#include "Battle/Ai/Perception.hpp"
#include "Battle/Ai/PlanningPrimitivesLive.hpp"
#include "Battle/Ai/PlanningWorkspace.hpp"
#include "Battle/CombatActionLive.hpp"
#include "Battle/Damage.hpp"

using VS::Battle::ActionRequestRecord;

namespace VS::Battle::Ai {
namespace {

// The completed-plan reconcile and relationship update read the request's
// header as func_800DEEA4_t; its target list starts where that header ends.
static_assert(sizeof(VS::Battle::HitResult) ==
              sizeof(VS::Battle::Ai::EngagementActor));
static_assert(offsetof(ActionRequestRecord, targets) ==
              sizeof(VS::Battle::Ai::ReactionRecord));

// actor->command.fields.unk8 bit 5 (74088.c:1590, lbu 0x8).
constexpr unsigned kSuppressAwarenessIndicator = 0x20;

VS::Battle::ActorStats& StatsOf(const VS::Battle::Actor& actor) {
  if (actor.stats == nullptr) {
    throw std::logic_error("battle actor has no stats");
  }
  return *actor.stats;
}

class LiveActionPlanningRoom final : public LiveFrameWorld<ActionPlanningRoom> {
 public:
  LiveActionPlanningRoom(FrameContext& frame, ActionRequestRecord* request,
                         PlanningWorkspace& workspace)
      : LiveFrameWorld(frame),
        request_(request),
        record_(reinterpret_cast<VS::Battle::Ai::ReactionRecord*>(request)),
        workspace_(workspace) {}
  LiveActionPlanningRoom(FrameContext& frame, const CombatActionResult& result,
                         PlanningWorkspace& workspace)
      : LiveFrameWorld(frame),
        request_(nullptr),
        record_(nullptr),
        combat_(&result),
        workspace_(workspace) {}

  void ResetReadiness() override {
    auto* room = Frame().RoomForMutation();
    Require(room != nullptr, "AI plan reset requires its captured room");
    room->readiness_level = 0;
    RefreshLiveFrameRoomInputs(Frame());
  }

  void ReconcileCompletedPlan() override {
    if (combat_ != nullptr) {
      ReconcileLiveCompletedCombatAction(Frame(), *combat_);
    } else {
      ReconcileLiveCompletedActionPlan(Frame(), request_);
    }
  }

  void ApplyRelationshipChanges() override {
    if (combat_ != nullptr) {
      ApplyLiveCombatRelationshipChanges(Frame(), *combat_);
    } else {
      ApplyLiveActionRelationshipChanges(Frame(), record_);
    }
  }

  // The battle list captured when the operation began; every walk resolves
  // the same members, and a member that retired since then is refused.
  [[nodiscard]] std::vector<PlanningActor> Actors() const override {
    const auto& planning = Frame().planning_actors;
    if (!planning) throw std::logic_error(planning.error());
    if (planning->count > planning->entries.size()) {
      throw std::logic_error("planning actor capture exceeds its slots");
    }
    std::vector<PlanningActor> actors;
    actors.reserve(planning->count);
    for (std::size_t index = 0; index < planning->count; ++index) {
      const int slot = planning->entries[index].actor_id;
      actors.push_back(
          {slot, AiStateOf(slot).actor_id, StatsOf(ActorOf(slot)).current_hp});
    }
    return actors;
  }

  void PrepareActorPlan(const PlanningActor& actor) override {
    auto& plan = AiStateOf(actor.slot);
    plan.opaque_e8 = 0;
    plan.opaque_e7 = 0;
    plan.recovery_frames = 0;
    // The original loads both speeds with lbu.
    const auto& stats = StatsOf(ActorOf(actor.slot));
    SetActorAiVerticalMovementSteps(
        plan, static_cast<unsigned char>(stats.walk_speed),
        static_cast<unsigned char>(stats.run_speed));
    RefreshLiveFrameActorInputs(Frame(), actor.actor_id);
    SelectLiveFallbackAction(&plan);
  }

  void ClearReengagementGrace(const PlanningActor& actor) override {
    AiStateOf(actor.slot).reengagement_grace_frames = 0;
  }

  void SetDefeated(const PlanningActor& actor, bool defeated) override {
    AiStateOf(actor.slot).is_dead = defeated ? 1 : 0;
  }

  [[nodiscard]] bool BuildActorPlan(const PlanningActor& actor) override {
    auto& plan = AiStateOf(actor.slot);
    BuildLiveActorActionPlan(Frame(), &plan, workspace_);
    return plan.temporary_ashley_alliance != 0;
  }

  [[nodiscard]] bool SuppressesAwarenessIndicator(
      const PlanningActor& actor) const override {
    return (ActorOf(actor.slot).command_state & kSuppressAwarenessIndicator) !=
           0;
  }

  void ResetAwarenessIndicator(const PlanningActor& actor) override {
    VS::Battle::Ai::ResetLiveActorAwarenessIndicator(
        reinterpret_cast<VS::Battle::Ai::PlanEvaluationView*>(
            &AiStateOf(actor.slot)));
  }

  void SetAwarenessIndicator(const PlanningActor& actor, int frames) override {
    VS::Battle::Ai::SetLiveActorAwarenessIndicator(actor.actor_id, frames);
  }

 private:
  [[nodiscard]] ActorAiState& AiStateOf(int slot) const {
    auto* state =
        slot >= 0 ? Frame().Actor(static_cast<std::size_t>(slot)) : nullptr;
    if (state == nullptr) {
      throw std::logic_error("battle actor has no AI state");
    }
    return *state;
  }

  [[nodiscard]] VS::Battle::Actor& ActorOf(int slot) const {
    auto* actor = slot >= 0 ? ResolveLiveFramePlanningActor(
                                  Frame(), static_cast<unsigned>(slot))
                            : nullptr;
    if (actor == nullptr) {
      throw std::logic_error("planned actor left the battle actor list");
    }
    return *actor;
  }

  const ActionRequestRecord* request_;
  VS::Battle::Ai::ReactionRecord* record_;
  const CombatActionResult* combat_ = nullptr;
  PlanningWorkspace& workspace_;
};

}  // namespace

PlanningRequest PlanningRequestOf(const ActionRequestRecord& request) {
  return {request.primary_target.target.target_actor,
          request.primary_target.targets_position};
}

int RebuildLiveActorActionPlans(ActionRequestRecord* request) {
  LiveFrameOperation frame;
  CaptureLiveActorAiQueryInputs(frame, LiveActorStateStore());
  PlanningWorkspace workspace;
  LiveActionPlanningRoom room(frame, request, workspace);
  std::optional<PlanningRequest> planning;
  if (request != nullptr) {
    planning = PlanningRequestOf(*request);
  }
  RebuildActorActionPlans(room, planning);
  return 0;
}

int RebuildLiveCombatActionPlans(const CombatActionResult& result) {
  LiveFrameOperation frame;
  CaptureLiveActorAiQueryInputs(frame, LiveActorStateStore());
  PlanningWorkspace workspace;
  LiveActionPlanningRoom room(frame, result, workspace);
  const auto source = LiveCombatTarget(result.source);
  RebuildActorActionPlans(
      room, PlanningRequest{source.target_actor, source.targets_position});
  return 0;
}

}  // namespace VS::Battle::Ai
