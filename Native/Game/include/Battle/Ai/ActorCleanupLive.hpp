#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>

#include "Battle/Ai/ActorCleanup.hpp"

namespace VS::Battle {
struct Actor;
}  // namespace VS::Battle
namespace VS::Battle::Ai {
struct FrameContext;
struct ActorAiState;
struct PerceptionUpdateView;
struct ReactionView;
struct SettingsView;
}  // namespace VS::Battle::Ai

// Bindings from the AI state table, the room AI state, the tile flag grid, the
// battle actors, their actor records and the heap to the typed actor cleanup
// (ActorCleanup.cpp). Each binding aborts with a diagnostic when an actor ID,
// state, room, model or the grid is invalid. Teardown refuses an unregistered
// actor with a warning, without adopting its storage.
namespace VS::Battle::Ai {
void ReleaseLiveAiDestinationTile(int x, int z);
void FreeLiveActorNavigationOverride(int actor_id);
void ForceReleaseLiveActorAiReservations(int actor_id);
void ReleaseLiveActorAiReservations(FrameContext& frame, ActorAiState* state);
void FreeLiveActorAiState(VS::Battle::Actor* actor);
void FreeLiveActorInstanceAi(
    Actors::SpawnedActor actor,
    ActorAiTeardown teardown = ActorAiTeardown::kRoomExit);
void AllocateLiveOrbitingBossState(VS::Battle::Ai::SettingsView* state);
void SetLiveActorAiReactionWithDelay(
    VS::Battle::Ai::FrameContext& frame,
    VS::Battle::Ai::PerceptionUpdateView* state, int value, int range);
void MakeLiveTargetHostile(VS::Battle::Ai::FrameContext& frame,
                           VS::Battle::Ai::ReactionView* state, int target);
void RefreshLiveActorAiReservations(int actor_id);
// The battle module's pointer table stores this binding (0x800E6EB0).
void ReleaseLiveActorAiContactOccupancy(int actor_id);
void ClearLiveActorAiLinksAndPlan(int actor_id);
[[nodiscard]] std::int16_t PackLiveActorAiPersistenceFlags(int actor_id);
[[nodiscard]] std::int16_t PackLiveActorInstanceAiFlags(
    Actors::SpawnedActor actor);
void ClearLiveActorAiNavigationReset(int actor_id);
void InitializeLiveActorAiExtensionHook();
}  // namespace VS::Battle::Ai
