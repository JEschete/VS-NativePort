#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <array>
#include <cstdint>
#include <optional>
#include <span>

#include "Battle/Ai/PlanningPrimitives.hpp"
#include "Content/ActionCatalog.hpp"

namespace VS::Battle {
struct ActorStats;
struct ActionRequestRecord;
struct CombatActionResult;
}  // namespace VS::Battle
namespace VS::Battle::Ai {
struct FrameContext;
void ReconcileLiveCompletedCombatAction(const FrameContext& frame,
                                        const CombatActionResult& result);
struct ActionCandidateRecord;
struct ActionPlanView;
struct ActorAiState;
struct CandidateEntryView;
struct CandidateReadinessView;
struct ActionTiming;
struct PlanningWorkspace;
}  // namespace VS::Battle::Ai

// Bindings from the actor AI state, its stats, the action table, the AI state
// table and a call-local PlanningWorkspace to the typed candidate list and
// planning checks (PlanningPrimitives.cpp). Planning reads its actors through a
// captured FrameContext. Invalid input is diagnosed: required legacy contracts
// abort; fallible planning operations report failure.
namespace VS::Battle::Ai {
[[nodiscard]] ActionCandidate ReadLiveActionCandidate(
    const ActionCandidateRecord* candidate);
std::optional<bool> RefreshLiveActionCandidateReadiness(
    VS::Battle::Ai::FrameContext& frame, VS::Battle::Ai::ActorAiState* state);
bool ApplyLiveSimulatedActionResults(
    VS::Battle::ActionRequestRecord* result_workspace,
    std::span<VS::Battle::Ai::ActionTiming, kBattleActorSlotCount> rows);
std::optional<TargetPoint> CaptureLiveCandidateTargetPosition(
    const VS::Battle::Ai::FrameContext& frame, unsigned target);
bool SimulateLiveActionCandidate(
    const VS::Battle::Ai::FrameContext& frame,
    VS::Battle::ActionRequestRecord* result_workspace,
    VS::Battle::Ai::ActorAiState* state,
    std::span<VS::Battle::Ai::ActionTiming, kBattleActorSlotCount> rows,
    const VS::Battle::Ai::ActionCandidateRecord* candidate,
    CandidateSimulationMode mode,
    std::optional<Actors::ActorActionSlotSelection> selection = std::nullopt);
bool UpdateLiveCandidateHitWeight(
    VS::Battle::ActionRequestRecord* result_workspace,
    VS::Battle::Ai::ActionCandidateRecord* candidate);
bool EvaluateLiveActionCandidate(
    VS::Battle::Ai::FrameContext& frame,
    VS::Battle::ActionRequestRecord* result_workspace,
    VS::Battle::Ai::ActorAiState* state,
    VS::Battle::Ai::ActionCandidateRecord* candidate, int simulation_mode,
    const VS::Content::ActionRule* action);

// The condition ratios (ActorHpRatio and the others, PlanningPrimitives.hpp) of
// a row of the planner's condition snapshot. They take the table's first row
// and an actor ID below kBattleActorSlotCount. The status score is computed by
// candidate evaluation from the frame roster's captured target AI.
[[nodiscard]] int LiveActorHpRatio(const VS::Battle::Ai::ActionTiming* rows,
                                   int id);
[[nodiscard]] int LiveActorMpRatio(const VS::Battle::Ai::ActionTiming* rows,
                                   int id);
[[nodiscard]] int LiveActorEquipmentDpRatio(
    const VS::Battle::Ai::ActionTiming* rows, int id);

// The ranking of a plan view's first `count` candidates, whose handles index
// the view's order; Apply reorders the view's entries to match it.
class LiveCandidateRanking {
 public:
  LiveCandidateRanking(VS::Battle::Ai::ActionPlanView* state, int count);

  [[nodiscard]] std::span<RankedCandidate> Ranking();
  void Apply();

 private:
  std::span<VS::Battle::Ai::CandidateEntryView*> entries_;
  std::array<RankedCandidate, kCandidateCapacity> ranking_{};
};

// Reads the target's tile from the frame's captured models.
void RememberLiveAiActionTarget(const VS::Battle::Ai::FrameContext& frame,
                                VS::Battle::Ai::ActorAiState* state);
void ForgetLiveAiActionTarget(VS::Battle::Ai::ActorAiState* state);
void SelectLiveFallbackAction(VS::Battle::Ai::ActorAiState* state);
void AdvanceLivePlanningSimulation(VS::Battle::Ai::FrameContext& frame,
                                   std::int32_t time_step,
                                   PlanningWorkspace& workspace);
void EnumerateLiveActionCandidates(
    VS::Battle::Ai::FrameContext& frame, VS::Battle::Ai::ActorAiState* state,
    std::int32_t readiness_threshold,
    VS::Battle::Ai::PlanningWorkspace& workspace);
void CopyLiveActionCandidate(
    VS::Battle::Ai::ActionCandidateRecord* destination,
    const VS::Battle::Ai::ActionCandidateRecord* source);
// Operation 2 restores the stat; any other operation spends it.
void ApplyLiveSimulatedStatDelta(std::int16_t* value,
                                 const std::int16_t* maximum, int delta,
                                 int operation);
void AppendLiveActionCandidate(
    VS::Battle::Ai::ActorAiState* state,
    const VS::Battle::Ai::ActionCandidateRecord* candidate,
    VS::Battle::Ai::PlanningWorkspace& workspace,
    std::optional<Actors::ActorActionSlotSelection> selection = std::nullopt);
void SortLiveActionCandidates(VS::Battle::Ai::ActionPlanView* state);
// Resets the workspace's simulated stats, then plans into the workspace.
void BuildLiveActorActionPlan(VS::Battle::Ai::FrameContext& frame,
                              VS::Battle::Ai::ActorAiState* state,
                              VS::Battle::Ai::PlanningWorkspace& workspace);
// A null request is a no-op, as in the original. The performer's AI state,
// target objects and target tiles come from the frame's captures.
void ReconcileLiveCompletedActionPlan(
    const VS::Battle::Ai::FrameContext& frame,
    const VS::Battle::ActionRequestRecord* request);
// The source and destination may be the same record.
void CopyLivePlanningActorStats(const VS::Battle::ActorStats* source,
                                VS::Battle::ActorStats* destination);
// Saves the planning stats of the frame's captured battle list into
// `snapshot`; refuses an active capture, a missing or invalid list, or a
// member that has retired since the capture.
bool SnapshotLivePlanningActorStats(
    const VS::Battle::Ai::FrameContext& frame,
    std::optional<VS::Battle::Ai::PlanningStatsSnapshot>& snapshot);
// Restores an active capture to the frame's captured battle list and ends it.
// Members that have retired since, including all of a retired room, are
// skipped rather than written.
void RestoreLivePlanningActorStats(
    const VS::Battle::Ai::FrameContext& frame,
    std::optional<VS::Battle::Ai::PlanningStatsSnapshot>& snapshot);
// Reads the deciding actor's relations and each peer's resource flags from the
// frame's captured roster, as candidate enumeration does.
[[nodiscard]] bool CanLiveAiActionAffectActor(
    const VS::Battle::Ai::FrameContext& frame,
    const VS::Battle::Ai::ActorAiState* state,
    const VS::Battle::Ai::ActionCandidateRecord* candidate, int actor_id);
bool RefreshLiveAiActionUsability(VS::Battle::Ai::ActorAiState* state, int row,
                                  std::size_t column);
void RefreshLiveAiResourceRestrictions(VS::Battle::Ai::ActorAiState* state);
// decomp: BATTLE.PRG func_800E5710 (src/BATTLE/BATTLE.PRG/7CD68.c:131); a
// slot action outside the action table aborts with an error.
void BuildLiveAiActionMetadata(VS::Battle::Ai::ActorAiState* state);

// The BATTLE.PRG module-image entries of the planning operations, in their
// original calling shape.
int RefreshActionCandidateReadinessEntry(
    VS::Battle::Ai::CandidateReadinessView* state);
void SelectFallbackActionEntry(VS::Battle::Ai::ActorAiState* state);
void ReconcileCompletedActionPlanEntry(
    const ActionRequestRecord* completed_action);
}  // namespace VS::Battle::Ai
