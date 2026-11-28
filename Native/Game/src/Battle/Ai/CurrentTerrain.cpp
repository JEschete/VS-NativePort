// Hand-maintained (tools/port/owned.csv).
#include "Battle/Ai/CurrentTerrain.hpp"

#include <cstddef>
#include <span>

#include "Actors/ActorAllocation.hpp"
#include "Actors/ActorRecord.hpp"
#include "Actors/Animation.hpp"
#include "Actors/ModelInstance.hpp"
#include "Actors/ShpModel.hpp"
#include "Actors/TextureAnimationRecords.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/AiState.hpp"
#include "Battle/Ai/FlightMovementLive.hpp"
#include "Battle/Ai/FlightTerrain.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/Movement.hpp"
#include "Battle/Ai/Navigation.hpp"
#include "Battle/Ai/Perception.hpp"
#include "Field/TerrainHeight.hpp"
#include "Items/ItemRecords.hpp"
#include "Legacy/Psx.hpp"
#include "Render/Palette.hpp"

namespace VS::Battle::Ai {
Field::TerrainGrid CurrentTerrain(
    VS::Battle::Ai::FrameContext& frame) noexcept {
  if (frame.heightMap == nullptr) return {};
  return Field::TerrainGrid{
      std::span<const Field::TerrainRow, Field::kTerrainGridSide>(
          frame.heightMap, Field::kTerrainGridSide)};
}

FlightNeighborhood ActorFlightNeighborhood(
    VS::Battle::Ai::FrameContext& frame, VS::Battle::Ai::ActorAiState& state) {
  FlightNeighborhood neighborhood;
  neighborhood.terrain = CurrentTerrain(frame);
  neighborhood.origin = {state.tile.tile.tile_x, state.tile.tile.tile_z};
  const auto* deltas =
      reinterpret_cast<const VS::Battle::Ai::DirectionDelta*>(frame.directions);
  for (std::size_t direction = 0; direction < neighborhood.steps.size();
       ++direction) {
    neighborhood.steps[direction] = {deltas[direction].dx,
                                     deltas[direction].dz};
  }
  // The returned callback borrows this operation's frame and actor state.
  auto* actor = &state;
  neighborhood.can_fly = [&frame, actor](int direction) {
    return CanLiveActorFlyInDirection(frame, actor, direction) != 0;
  };
  // std::function keeps its small target inline; NRVO or the move rebinds it.
  // NOLINTNEXTLINE(clang-analyzer-core.StackAddressEscape)
  return neighborhood;
}
}  // namespace VS::Battle::Ai
