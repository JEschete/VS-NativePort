#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>
#include <span>

#include "Battle/Ai/Waypoints.hpp"

namespace VS::Battle::Ai {
struct FrameContext;
struct PatrolView;
struct WaypointSearchView;
struct WaypointTileRecord;
}  // namespace VS::Battle::Ai

// Binding from the room's waypoints, patrol routes and special terrain
// heights and the actor AI state to the typed waypoint routines
// (Waypoints.cpp). The battle module's pointer table stores both entries at
// their original addresses; each aborts with a diagnostic where the typed
// routine refuses.
namespace VS::Battle::Ai {
// The captured patrol rows; the view lasts only as long as its frame storage.
[[nodiscard]] std::span<const std::uint16_t> LivePatrolRoutes(
    const FrameContext& frame);

// func_800DD7CC. Writes the nearest active waypoint's x and z bytes to the
// destination; leaves it alone when no waypoint is active.
void FindLiveNearestActiveWaypoint(
    VS::Battle::Ai::FrameContext& frame,
    VS::Battle::Ai::WaypointSearchView* state,
    VS::Battle::Ai::WaypointTileRecord* destination);

// func_800E23AC. Moves the patrol cursor, writes the destination tile and
// dispatches the actor's locomotion.
void UpdateLiveWaypointPatrol(VS::Battle::Ai::FrameContext& frame,
                              VS::Battle::Ai::PatrolView* state);
}  // namespace VS::Battle::Ai
