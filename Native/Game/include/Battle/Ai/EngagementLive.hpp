#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>

#include "Battle/Ai/Engagement.hpp"

namespace VS::Actors {
enum class SpawnedActor : std::uint64_t;
}

namespace VS::Battle::Ai {
struct ActorAiState;
struct FrameContext;
struct PerceptionUpdateView;
struct PlanEvaluationView;
struct RoomAiState;
}  // namespace VS::Battle::Ai

// Bindings from the room AI state, the AI state table and the battle actor
// list to the typed engagement roster and awareness markers (Engagement.cpp).
// Each aborts with a diagnostic when a state, actor ID or the room is invalid.
namespace VS::Battle::Ai {
void SetLiveActorAwarenessIndicator(int actor_id, int marker);
void ResetLiveActorAwarenessIndicator(
    VS::Battle::Ai::PlanEvaluationView* state);
void SetLiveTemporaryAwarenessIndicator(VS::Battle::Ai::ActorAiState* state,
                                        int marker, int frames);
[[nodiscard]] bool IsLiveEngagementReady(
    const VS::Battle::Ai::ActorAiState* state);
void UpdateLiveTemporaryAwarenessIndicator(
    VS::Battle::Ai::PerceptionUpdateView* state);
[[nodiscard]] VS::Battle::Ai::FrameContext CaptureLiveEngagementFrame();
void CaptureLiveEngagedListInputs(VS::Battle::Ai::FrameContext& frame);
// The battle action flow passes the player's target here, so an ID outside
// the AI state table is ignored with a diagnostic rather than aborting.
void DisengageLiveActorById(int actor_id);
void DisengageLiveActor(VS::Battle::Ai::ActorAiState* state);
void DisengageLiveActorInFrame(VS::Battle::Ai::FrameContext& frame,
                               VS::Battle::Ai::ActorAiState* state);
void CountLiveEngagementApproachMove(VS::Battle::Ai::FrameContext& frame);
bool TryEngageLiveActor(VS::Battle::Ai::ActorAiState* state);
bool TryEngageLiveActor(VS::Battle::Ai::FrameContext& frame,
                        VS::Battle::Ai::ActorAiState* state);
// Legacy pointer-table bridge. Frame callers use the captured-ID overload.
void UnlinkLiveEngagedActor(VS::Battle::Ai::ActorAiState* state);
void UnlinkLiveEngagedActorInFrame(VS::Battle::Ai::FrameContext& frame,
                                   VS::Battle::Ai::ActorAiState* state);
void UnlinkLiveActorInstanceFromEngagement(Actors::SpawnedActor actor);
// Leaving the buildup remembers the target's tile from the frame's captured
// models; the frameless entry captures them itself.
void UpdateLiveEngagementBuildup(VS::Battle::Ai::ActorAiState* state);
void UpdateLiveEngagementBuildupInFrame(VS::Battle::Ai::FrameContext& frame,
                                        VS::Battle::Ai::ActorAiState* state);
void AnimateLiveEngagementPhase();
void AnimateLiveEngagementPhaseInFrame(VS::Battle::Ai::FrameContext& frame);

// The room's engaged actor mask, stored as two unaligned bytes.
[[nodiscard]] std::uint16_t EngagedMask(
    const VS::Battle::Ai::RoomAiState& room);
void StoreEngagedMask(VS::Battle::Ai::RoomAiState& room, std::uint16_t mask);
}  // namespace VS::Battle::Ai
