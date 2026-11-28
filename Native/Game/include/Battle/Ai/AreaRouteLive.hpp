#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>
#include <optional>

#include "Battle/Ai/AreaRoute.hpp"

namespace VS::Battle::Ai {
struct FrameContext;
struct AreaRouteView;
struct RouteGateTile;
struct TerrainMoveView;
}  // namespace VS::Battle::Ai

// Binding from the room's AI frame, route table, route links, moving
// platforms and the actor AI state to the typed area routing
// (AreaRoute.cpp). The battle module's pointer table stores the five entries
// at their original addresses; each aborts with a diagnostic where the typed
// routine refuses.
namespace VS::Battle::Ai {
// The ground end nearest the platform's link (FindNearestRouteGateEntry);
// nothing without the room's route links or for a platform outside 0..3.
[[nodiscard]] std::optional<RouteGateEnd> FindLiveNearestRouteGateEnd(
    VS::Battle::Ai::FrameContext& frame, int platform, std::int32_t world_x,
    std::int32_t world_z);

// The route link at the tile (FindRouteGateAtTile), or -1; nothing without
// the room's route links or with more than four platform reports.
[[nodiscard]] std::optional<int> FindLiveRouteGateLink(
    VS::Battle::Ai::FrameContext& frame, std::uint32_t tile,
    bool match_entry_end);

// func_800DF9A8. Writes the exit's three bytes, or the whole four-byte entry
// word when no link starts at the entry tile, as the original did.
void ResolveLiveRouteGateExit(VS::Battle::Ai::FrameContext& frame,
                              VS::Battle::Ai::RouteGateTile* entry_tile,
                              VS::Battle::Ai::RouteGateTile* exit_tile);

// func_800DFA54. Writes the entry's x and z bytes.
void FindLiveNearestRouteGateEntry(VS::Battle::Ai::FrameContext& frame,
                                   int platform, int world_x, int world_z,
                                   VS::Battle::Ai::RouteGateTile* entry_tile);

// func_800DFAF8. The original ignored its first argument.
int FindLiveRouteGateAtTile(VS::Battle::Ai::FrameContext& frame,
                            std::intptr_t state, unsigned int tile,
                            int match_entry_end);

// func_800DFBCC. Returns the command intent for the actor AI state.
int ResolveLiveNavigationAreaRoute(VS::Battle::Ai::FrameContext& frame,
                                   VS::Battle::Ai::AreaRouteView* state,
                                   int index, int area);

// func_800E19FC. Runs the movement primitive UpdateNavigationAreaMovement
// chooses for the actor AI state.
void UpdateLiveNavigationAreaMovement(VS::Battle::Ai::FrameContext& frame,
                                      VS::Battle::Ai::TerrainMoveView* state);

// func_800E1850. FilterDirectionsByGroundHeight over the room's direction
// codes and terrain.
unsigned char FilterLiveDirectionsByGroundHeight(
    VS::Battle::Ai::FrameContext& frame, unsigned char mask, unsigned int tile,
    int maximum_height);

// func_800E1908. Runs MoveWithHeightFilteredDirections for the actor AI
// state, then writes the walk command to the actor it named before the move.
void MoveLiveWithHeightFilteredDirections(
    VS::Battle::Ai::FrameContext& frame,
    VS::Battle::Ai::TerrainMoveView* state);
}  // namespace VS::Battle::Ai
