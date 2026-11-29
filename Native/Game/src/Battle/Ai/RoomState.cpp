// Hand-maintained (tools/port/owned.csv).
#include "Battle/Ai/RoomState.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <optional>
#include <span>

#include "Actors/ActorAllocation.hpp"
#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/Animation.hpp"
#include "Actors/ModelInstance.hpp"
#include "Actors/ShpModel.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActionPlanning.hpp"
#include "Battle/Ai/ActorCleanupLive.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/AiState.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/Movement.hpp"
#include "Battle/Ai/Navigation.hpp"
#include "Battle/Ai/NavigationPrimitivesLive.hpp"
#include "Battle/Ai/OrbitingBoss.hpp"
#include "Battle/Ai/Perception.hpp"
#include "Battle/Ai/PlanningPrimitivesLive.hpp"
#include "Battle/Ai/ReactionDelay.hpp"
#include "Battle/Ai/RoomAiMap.hpp"
#include "Battle/Damage.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Math/Distance.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Field/CollisionMapLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/InteractionTargetLive.hpp"
#include "Field/Mpd.hpp"
#include "Field/Room.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Field/RoomLoadingLiveState.hpp"
#include "Items/ItemRecords.hpp"
#include "Legacy/Psx.hpp"
#include "Render/Palette.hpp"

namespace {
using VS::Battle::Ai::RoomAiGrid;
using VS::Battle::Ai::RoomAiSource;
using VS::Core::Math::TileCoordinate;

constexpr std::size_t kPatrolRouteLength = 8;

// Published room AI storage. The PS1 allocation (0x1038 bytes with tables at
// 0x38/0x838) is provenance only; the native size comes from this type.
struct RoomAiStorage {
  VS::Battle::Ai::RoomAiState state;
  std::uint16_t flags[VS::Battle::Ai::kRoomGridSide]
                     [VS::Battle::Ai::kRoomGridSide];
  std::uint16_t heights[VS::Battle::Ai::kRoomGridSide]
                       [VS::Battle::Ai::kRoomGridSide];
};

void ClearRoomAiBindings();

void ClearRoomAiTables() {
  VS::Battle::Ai::roomAiState = nullptr;
  VS::Battle::Ai::tileFlagMap = nullptr;
  VS::Battle::Ai::specialTerrainHeights = nullptr;
  VS::Battle::Ai::roomAuxiliaryData = nullptr;
  VS::Battle::Ai::patrolRoutes = nullptr;
  VS::Battle::Ai::roomWaypoints = nullptr;
  VS::Battle::Ai::routeGates = nullptr;
}

std::optional<std::uint32_t> CollisionCell(TileCoordinate tile) {
  const VS::Field::MpdTileCell* cell =
      VS::Field::LiveCollisionCellAt(static_cast<std::uint32_t>(tile.x),
                                     static_cast<std::uint32_t>(tile.z), 0);
  if (cell == nullptr) return std::nullopt;
  std::uint32_t bits = 0;
  memcpy(&bits, cell, sizeof bits);
  return bits;
}

std::optional<VS::Battle::Ai::RoomFloorTrigger> FloorTrigger(
    TileCoordinate tile) {
  const auto target = VS::Field::FindLiveRoomTriggerAtTile({tile.x, tile.z, 0});
  const auto* trigger =
      target ? VS::Field::ResolveLiveTrapTarget(*target) : nullptr;
  if (trigger == nullptr) return std::nullopt;
  return VS::Battle::Ai::RoomFloorTrigger{
      static_cast<std::uint16_t>(trigger->kind),
      static_cast<std::uint16_t>(trigger->lock_state.switch_value)};
}

// The battle runtime: VS::Field::roomData is the source and the AI frame
// bindings publish the map to the generated AI code that still reads them.
class BattleRuntime final : public VS::Battle::Ai::RoomAiRuntime {
 public:
  [[nodiscard]] VS::Battle::Ai::FrameContinuation FrameContinuation() const {
    return continuation_;
  }

  [[nodiscard]] bool CommitFrameContinuation(
      const VS::Battle::Ai::FrameContinuation& continuation) {
    if (continuation.room_generation != continuation_.room_generation) {
      VS::Core::Warnf("ai", "Discarding AI work from a retired room");
      return false;
    }
    continuation_.work = continuation.work;
    return true;
  }

  void ClearFrameContinuation() {
    continuation_.work = {};
    ++continuation_.room_generation;
  }

  void RestoreMovementRandomState(std::uint32_t state) {
    continuation_.work.randomState = state;
  }

  [[nodiscard]] RoomAiSource CurrentRoom() const override {
    RoomAiSource source;
    if (const VS::Field::MpdCollisionHeader* extent =
            VS::Field::roomData.collision_map) {
      source.collision_extent =
          VS::Battle::Ai::RoomCollisionExtent{extent->width, extent->height};
    }
    source.collision_cell = CollisionCell;
    source.floor_height = [](int world_x, int world_z) {
      return static_cast<int>(VS::Field::LiveFloorHeightAt(world_x, world_z));
    };
    source.floor_trigger = FloorTrigger;
    if (VS::Field::roomData.environment != nullptr) {
      source.environment_parameter = VS::Field::LiveRoomEnvironmentParameter();
    }
    if (VS::Field::roomData.ai_navigation != nullptr) {
      source.auxiliary = std::span<const std::byte>(
          static_cast<const std::byte*>(VS::Field::roomData.ai_navigation),
          VS::Field::roomData.header.ai_navigation_length);
    }
    // std::function keeps its small target inline; NRVO or the move rebinds it.
    // NOLINTNEXTLINE(clang-analyzer-core.StackAddressEscape)
    return source;
  }

  void PublishRoomAiMap(const RoomAiGrid& grid) override {
    auto* storage = static_cast<RoomAiStorage*>(
        VS::Core::Memory::AllocateLiveFromLowEnd(sizeof(RoomAiStorage)));
    if (storage == nullptr) {
      VS::Core::Errorf("ai", "Room AI allocation failed: bytes=%zu",
                       sizeof(RoomAiStorage));
      abort();
    }
    memset(storage, 0, sizeof *storage);
    const VS::Battle::Ai::RoomAiSettings& settings = grid.settings;
    VS::Battle::Ai::RoomAiState& state = storage->state;
    state.max_tile_x = settings.max_tile_x;
    state.max_tile_z = settings.max_tile_z;
    state.min_tile_x = settings.min_tile_x;
    state.min_tile_z = settings.min_tile_z;
    state.collision_extent[0] = static_cast<char>(settings.collision_extent[0]);
    state.collision_extent[1] = static_cast<char>(settings.collision_extent[1]);
    state.default_action_delay = settings.default_action_delay;
    state.allows_non_spell_actions = settings.allows_non_spell_actions ? 1 : 0;
    state.engagement_limit = settings.engagement_limit;
    state.flight_ceiling = settings.flight_ceiling;
    for (std::size_t z = 0; z < grid.flags.size(); ++z) {
      for (std::size_t x = 0; x < grid.flags[z].size(); ++x) {
        storage->flags[z][x] = grid.flags[z][x];
        storage->heights[z][x] = grid.heights[z][x];
      }
    }
    ClearFrameContinuation();
    VS::Battle::Ai::roomAiState = &storage->state;
    VS::Battle::Ai::tileFlagMap = storage->flags;
    VS::Battle::Ai::specialTerrainHeights = storage->heights;
    auto* auxiliary =
        static_cast<unsigned char*>(VS::Field::roomData.ai_navigation);
    VS::Battle::Ai::roomAuxiliaryData = auxiliary;
    VS::Battle::Ai::patrolRoutes =
        auxiliary != nullptr
            ? reinterpret_cast<uint16_t (*)[kPatrolRouteLength]>(
                  auxiliary + VS::Battle::Ai::kRoomPatrolRoutesOffset)
            : nullptr;
    VS::Battle::Ai::roomWaypoints =
        auxiliary != nullptr
            ? reinterpret_cast<uint16_t*>(auxiliary +
                                          VS::Battle::Ai::kRoomWaypointsOffset)
            : nullptr;
    VS::Battle::Ai::routeGates =
        auxiliary != nullptr
            ? reinterpret_cast<VS::Battle::Ai::RouteGateEndRecord*>(
                  auxiliary + VS::Battle::Ai::kRoomRouteGateEndsOffset)
            : nullptr;
  }

  [[nodiscard]] std::optional<VS::Battle::Ai::RoomAiSettings>
  PublishedSettings() const override {
    const VS::Battle::Ai::RoomAiState* state = VS::Battle::Ai::roomAiState;
    if (state == nullptr) return std::nullopt;
    VS::Battle::Ai::RoomAiSettings settings;
    settings.max_tile_x = state->max_tile_x;
    settings.max_tile_z = state->max_tile_z;
    settings.min_tile_x = state->min_tile_x;
    settings.min_tile_z = state->min_tile_z;
    settings.collision_extent = {
        static_cast<std::uint8_t>(state->collision_extent[0]),
        static_cast<std::uint8_t>(state->collision_extent[1])};
    settings.default_action_delay = state->default_action_delay;
    settings.allows_non_spell_actions = state->allows_non_spell_actions != 0;
    settings.engagement_limit = state->engagement_limit;
    settings.flight_ceiling = state->flight_ceiling;
    return settings;
  }

  void RefreshDerivedRoomState() override {
    VS::Battle::Ai::LiveFrameOperation frame;
    VS::Battle::Ai::CacheLiveActorAiWorkingState(frame);
    VS::Battle::Ai::BuildLiveAiTerrainHeightsWithWorkspace();
    VS::Battle::Ai::UpdateLiveRouteGateAvailability();
    VS::Battle::Ai::CaptureLiveActorAiQueryInputs(frame);
  }

  void FreeActorAiStates() override {
    for (std::size_t slot = 0; slot < VS::Actors::kSpawnActorSlots; ++slot) {
      const auto actor = VS::Actors::LiveActorIdentityAt(slot);
      if (actor != VS::Actors::SpawnedActor::kNone) {
        VS::Battle::Ai::FreeLiveActorInstanceAi(actor);
      }
    }
  }

  void ReleaseRoomAiMap() override {
    auto* state = VS::Battle::Ai::roomAiState;
    ClearRoomAiBindings();
    if (state != nullptr) {
      VS::Core::Memory::FreeLiveFromLowEnd(state);
    }
  }

 private:
  VS::Battle::Ai::FrameContinuation continuation_{.room_generation = 1};
};

BattleRuntime& Runtime() {
  static BattleRuntime runtime;
  return runtime;
}

void ClearRoomAiBindings() {
  Runtime().ClearFrameContinuation();
  ClearRoomAiTables();
}

class BattleReactionDelays final : public VS::Battle::Ai::ActorReactionDelays {
 public:
  bool SetMinimumActionDelay(int actor_id, std::uint8_t frames) override {
    static_assert(std::size(VS::Battle::Ai::actorAiStates) ==
                  VS::Battle::Ai::kAiActorSlotCount);
    if (actor_id < 0 || actor_id >= VS::Battle::Ai::kAiActorSlotCount) {
      return false;
    }
    VS::Battle::Ai::ActorAiState* state =
        VS::Battle::Ai::actorAiStates[actor_id];
    if (state == nullptr) return false;
    state->min_action_delay = frames;
    return true;
  }
};
}  // namespace

VS::Battle::Ai::RoomAiRuntime& VS::Battle::Ai::BattleRoomAiRuntime() {
  return Runtime();
}

VS::Battle::Ai::FrameContinuation
VS::Battle::Ai::CaptureLiveFrameContinuation() {
  return Runtime().FrameContinuation();
}

bool VS::Battle::Ai::CommitLiveFrameContinuation(
    const FrameContinuation& continuation) {
  return Runtime().CommitFrameContinuation(continuation);
}

void VS::Battle::Ai::RestoreLiveMovementRandomState(std::uint32_t state) {
  VS::Battle::Ai::savedMovementRandomState = static_cast<int>(state);
  Runtime().RestoreMovementRandomState(state);
}

VS::Battle::Ai::ActorReactionDelays&
VS::Battle::Ai::BattleActorReactionDelays() {
  static BattleReactionDelays delays;
  return delays;
}

void VS::Battle::Ai::InvalidateSessionBindings(void) {
  // The arena was already reset: never dereference or free its former bindings.
  ClearRoomAiBindings();
  InvalidateLiveNavigationOverrideBindings();
  VS::Actors::InvalidateLiveActorAiBindings();
  VS::Battle::Ai::actorAiStates.fill(nullptr);
  VS::Battle::Ai::attributeActorMask = 0;
  VS::Battle::Ai::secondPerceptionTarget = 0;
  VS::Battle::Ai::arenaOrbit = nullptr;
  VS::Battle::Ai::InvalidateLivePlanningStatsSnapshot();
  VS::Battle::Ai::planningWorkspace = nullptr;
  VS::Battle::Ai::planningPassCandidates = nullptr;
  VS::Battle::Ai::candidateExclusions = nullptr;
  VS::Battle::Ai::fallbackCandidates = nullptr;
  VS::Battle::Ai::fallbackCandidateCount = 0;
  VS::Battle::Ai::fallbackSlotMask = 0;
  VS::Battle::Ai::candidateEngagedThisUpdate = 0;
  VS::Core::Debugf("ai.lifecycle",
                   "invalidated AI bindings after game-arena reset");
}
