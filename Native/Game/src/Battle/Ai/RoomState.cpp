// Hand-maintained (tools/port/owned.csv).
#include "Battle/Ai/RoomState.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <utility>

#include "Actors/ActorAllocation.hpp"
#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/Animation.hpp"
#include "Actors/ModelInstance.hpp"
#include "Actors/ShpModel.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActorCleanupLive.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/ActorStateStore.hpp"
#include "Battle/Ai/AiState.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/Movement.hpp"
#include "Battle/Ai/Navigation.hpp"
#include "Battle/Ai/NavigationPrimitivesLive.hpp"
#include "Battle/Ai/OrbitingBoss.hpp"
#include "Battle/Ai/Perception.hpp"
#include "Battle/Ai/ReactionDelay.hpp"
#include "Battle/Ai/RoomAiMap.hpp"
#include "Battle/Ai/RoomAiMapLive.hpp"
#include "Battle/Ai/SceneStateStore.hpp"
#include "Battle/Damage.hpp"
#include "Content/RoomNavigation.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Math/Distance.hpp"
#include "Field/CollisionMapLive.hpp"
#include "Field/CollisionSampling.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/InteractionTargetLive.hpp"
#include "Field/LoadedRoom.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Field/RoomLoadingLiveState.hpp"
#include "Items/ItemRecords.hpp"
#include "Legacy/Psx.hpp"
#include "Render/Palette.hpp"

namespace {
using VS::Battle::Ai::RoomAiGrid;
using VS::Battle::Ai::RoomAiSource;
using VS::Core::Math::TileCoordinate;

// Published room AI storage. The PS1 allocation (0x1038 bytes with tables at
// 0x38/0x838) is provenance only; the native size comes from this type.
struct RoomAiStorage {
  VS::Battle::Ai::RoomAiState state;
  VS::Field::TerrainCells flags{};
  VS::Field::TerrainCells heights{};
};

void ClearRoomAiBindings();

void ClearRoomAiTables() {
  VS::Battle::Ai::tileFlagMap = nullptr;
  VS::Battle::Ai::specialTerrainHeights = nullptr;
  VS::Battle::Ai::LiveRoomAiTables().reset();
}

std::optional<std::uint32_t> CollisionCell(TileCoordinate tile) {
  const VS::Content::RoomTileCell* cell =
      VS::Field::LiveCollisionCellAt(static_cast<std::uint32_t>(tile.x),
                                     static_cast<std::uint32_t>(tile.z), 0);
  if (cell == nullptr) return std::nullopt;
  return VS::Content::RoomTileCellWord(*cell);
}

// The AI mark of the trap the first trigger on the tile places, while floor
// traps are live.
VS::Content::RoomTrapAiMark TrapAiMark(TileCoordinate tile) {
  const auto target = VS::Field::FindLiveRoomTriggerAtTile({tile.x, tile.z, 0});
  const VS::Field::FloorTrigger* trigger =
      target ? VS::Field::ResolveLiveTrapTarget(*target) : nullptr;
  if (trigger == nullptr ||
      trigger->record.kind != VS::Content::RoomFloorTriggerKind::kTrap) {
    return VS::Content::RoomTrapAiMark::kNone;
  }
  return trigger->record.ai_mark;
}

// The battle runtime: the current room instance is the source; the AI frame
// bindings publish the map and the runtime owns the navigation tables.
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
    const VS::Field::RoomInstance* const room =
        VS::Field::CurrentRoomInstance();
    if (room != nullptr && room->heights && room->heights->Header()) {
      const VS::Field::CollisionMapHeader& extent = *room->heights->Header();
      source.collision_extent =
          VS::Battle::Ai::RoomCollisionExtent{extent.width, extent.height};
    }
    source.collision_cell = CollisionCell;
    source.floor_height = [](int world_x, int world_z) {
      return static_cast<int>(VS::Field::LiveFloorHeightAt(world_x, world_z));
    };
    source.trap_ai_mark = TrapAiMark;
    if (const std::optional<std::int16_t> ceiling =
            VS::Field::LiveRoomEnvironmentParameter()) {
      source.environment_parameter = *ceiling;
    }
    if (room != nullptr) source.ai = room->room.navigation.ai;
    // std::function keeps its small target inline; NRVO or the move rebinds it.
    // NOLINTNEXTLINE(clang-analyzer-core.StackAddressEscape)
    return source;
  }

  void PublishRoomAiMap(const RoomAiGrid& grid) override {
    auto storage = std::make_unique<RoomAiStorage>();
    auto tables = grid.navigation;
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
    VS::Battle::Ai::ResetLiveSceneStateStore();
    storage_ = std::move(storage);
    VS::Battle::Ai::tileFlagMap = storage_->flags.data();
    VS::Battle::Ai::specialTerrainHeights = storage_->heights.data();
    tables_ = std::move(tables);
  }

  [[nodiscard]] VS::Battle::Ai::RoomAiState* PublishedState() const override {
    return storage_ ? &storage_->state : nullptr;
  }

  [[nodiscard]] VS::Field::TerrainCells* TileFlags() const override {
    return storage_ ? &storage_->flags : nullptr;
  }

  [[nodiscard]] VS::Field::TerrainCells* TerrainHeights() const override {
    return storage_ ? &storage_->heights : nullptr;
  }

  [[nodiscard]] const VS::Battle::Ai::RoomAiTables* NavigationTables()
      const override {
    return tables_ ? &*tables_ : nullptr;
  }

  [[nodiscard]] std::uint64_t RoomGeneration() const override {
    return continuation_.room_generation;
  }

  [[nodiscard]] std::optional<VS::Battle::Ai::RoomAiSettings>
  PublishedSettings() const override {
    const VS::Battle::Ai::RoomAiState* state = PublishedState();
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
    auto& states = VS::Battle::Ai::LiveActorStateStore();
    VS::Battle::Ai::CacheLiveActorAiWorkingState(frame, states);
    VS::Battle::Ai::BuildLiveAiTerrainHeightsWithWorkspace();
    VS::Battle::Ai::UpdateLiveRouteGateAvailability();
    VS::Battle::Ai::CaptureLiveActorAiQueryInputs(frame, states);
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
    ClearRoomAiBindings();
    VS::Battle::Ai::ResetLiveSceneStateStore();
    storage_.reset();
  }

  [[nodiscard]] std::optional<VS::Battle::Ai::RoomAiTables>& Tables() noexcept {
    return tables_;
  }

  [[nodiscard]] VS::Battle::Ai::ActorStateStore& ActorStates() noexcept {
    return actor_states_;
  }

  [[nodiscard]] VS::Battle::Ai::SceneStateStore& SceneStates() noexcept {
    return scene_states_;
  }

 private:
  VS::Battle::Ai::ActorStateStore actor_states_;
  VS::Battle::Ai::SceneStateStore scene_states_;
  std::unique_ptr<RoomAiStorage> storage_;
  VS::Battle::Ai::FrameContinuation continuation_{.room_generation = 1};
  std::optional<VS::Battle::Ai::RoomAiTables> tables_;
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
  explicit BattleReactionDelays(const VS::Battle::Ai::ActorStateStore& states)
      : states_(states) {}

  bool SetMinimumActionDelay(int actor_id, std::uint8_t frames) override {
    static_assert(VS::Actors::kSpawnActorSlots ==
                  VS::Battle::Ai::kAiActorSlotCount);
    if (actor_id < 0 || actor_id >= VS::Battle::Ai::kAiActorSlotCount) {
      return false;
    }
    auto* state = states_.Find(
        VS::Actors::LiveActorIdentityAt(static_cast<std::size_t>(actor_id)));
    if (state == nullptr) return false;
    state->min_action_delay = frames;
    return true;
  }

 private:
  const VS::Battle::Ai::ActorStateStore& states_;
};
}  // namespace

VS::Battle::Ai::RoomAiRuntime& VS::Battle::Ai::BattleRoomAiRuntime() {
  return Runtime();
}

VS::Battle::Ai::ActorStateStore& VS::Battle::Ai::LiveActorStateStore() {
  return Runtime().ActorStates();
}

VS::Battle::Ai::SceneStateStore& VS::Battle::Ai::LiveSceneStateStore() {
  return Runtime().SceneStates();
}

std::optional<VS::Battle::Ai::RoomAiTables>&
VS::Battle::Ai::LiveRoomAiTables() noexcept {
  return Runtime().Tables();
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
  static BattleReactionDelays delays(Runtime().ActorStates());
  return delays;
}

void VS::Battle::Ai::InvalidateSessionBindings(void) {
  // The arena was already reset: never dereference or free its former bindings.
  Runtime().ReleaseRoomAiMap();
  InvalidateLiveNavigationOverrideBindings();
  ResetLiveActorStateStore();
  VS::Battle::Ai::actorAiStates.fill(nullptr);
  VS::Battle::Ai::attributeActorMask = 0;
  VS::Battle::Ai::secondPerceptionTarget = 0;
  VS::Battle::Ai::candidateEngagedThisUpdate = 0;
  VS::Core::Debugf("ai.lifecycle",
                   "invalidated AI bindings after game-arena reset");
}
