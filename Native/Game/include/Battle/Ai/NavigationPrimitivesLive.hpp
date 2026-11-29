#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstddef>
#include <cstdint>
#include <optional>

#include "Battle/Ai/NavigationPrimitives.hpp"

namespace VS::Battle::Ai {
struct FrameContext;
struct ActorAiState;
}  // namespace VS::Battle::Ai
namespace VS::Field {
struct GimmickInstance;
}

// Bindings from the room's AI tile maps, route table, AI state table and
// battle actor list to the typed navigation primitives
// (NavigationPrimitives.cpp). Each aborts with a diagnostic when the typed
// routine refuses its input; the original read or wrote past its tables.
namespace VS::Battle::Ai {
struct NavigationOverrideBinding {
  std::size_t slot = 0;
  std::uint64_t generation = 0;
  ActorAiState* parent = nullptr;
};

[[nodiscard]] std::optional<NavigationOverrideBinding>
CaptureLiveNavigationOverrideBinding(const ActorAiState* source);
[[nodiscard]] ActorAiState* ResolveLiveNavigationOverrideBinding(
    const NavigationOverrideBinding& binding);
// Forgets tracked ownership only; caller-managed routes have no registration.
void RetireLiveNavigationOverrideBinding(const ActorAiState* source);
// The arena is gone; never read the old allocations.
void InvalidateLiveNavigationOverrideBindings();

void ReserveLiveAiDestinationTile(int x, int z);
void MarkLiveAiTileDynamicObstacle(int x, int z);
void AddLiveAiTileOccupant(const VS::Field::GimmickInstance* gimmick);
void RemoveLiveAiTileOccupant(const VS::Field::GimmickInstance* gimmick);
// Packed tile: x in bits 0-7, z in bits 16-23.
int IsLiveAdjacentTileStepBlocked(VS::Battle::Ai::FrameContext& frame,
                                  unsigned int tile, int direction);
void BuildLiveAiTerrainHeightsWithWorkspace();
void UpdateLiveRouteGateAvailability();
int HasLiveActorNavigationState(int actor_id);
int LiveActorNavigationOverrideStatus(int actor_id);
void CopyLiveActorNavigationOverrideState(
    int actor_id, VS::Battle::Ai::ActorAiState* destination);
void SetLiveActorNavigationOverride(int actor_id, int x, int z);
void UpdateLiveActorNavigationOverrides();
}  // namespace VS::Battle::Ai
