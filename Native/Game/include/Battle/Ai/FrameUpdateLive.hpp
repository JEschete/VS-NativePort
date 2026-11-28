#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "Actors/ActorInstances.hpp"
#include "Battle/Ai/FrameUpdate.hpp"
#include "Battle/Ai/NavigationPrimitives.hpp"

namespace VS::Battle::Ai {
struct ActorAiState;
struct RoomAiState;
struct PerceptionUpdateView;
struct AiCreationView;
}  // namespace VS::Battle::Ai

// Query work is passed through the native calls and relocated callbacks.
// The live room retains continuation values, never a published query context.
namespace VS::Battle::Ai {
struct FrameWork {
  int movementResult = 0;
  // One bit per direction: walking probed, walking open and blocker probed.
  std::uint8_t walk_valid = 0;
  std::uint8_t walk_passable = 0;
  std::uint8_t blocker_valid = 0;
  std::uint8_t reserved_cache = 0;
  // The actor blocking each direction whose blocker_valid bit is set.
  std::array<std::uint8_t, kNavigationDirections> blocker_actor{};
  std::uint32_t randomState = 0;
  int lastBudgetTick = 0;

  // Forgets the frame's direction probes; the blocking actors are kept.
  void ClearDirectionTests() {
    walk_valid = 0;
    walk_passable = 0;
    blocker_valid = 0;
    reserved_cache = 0;
  }
};

struct FrameContinuation {
  FrameWork work{};
  std::uint64_t room_generation = 0;
};

[[nodiscard]] FrameContinuation CaptureLiveFrameContinuation();
// A query from a retired room cannot publish work into its successor.
[[nodiscard]] bool CommitLiveFrameContinuation(
    const FrameContinuation& continuation);

struct FrameContext : FrameWork {
  VS::Battle::Ai::ActorAiState* actors[kFrameActorSlots]{};
  std::array<std::optional<Actors::ActorAiBinding>, kFrameActorSlots>
      actor_bindings{};
  VS::Battle::Ai::RoomAiState* room = nullptr;
  std::uint16_t (*heightMap)[kNavigationGridSide] = nullptr;
  std::uint16_t (*tileFlags)[kNavigationGridSide] = nullptr;
  std::uint8_t* terrainRegions = nullptr;
  std::size_t terrain_region_count = 0;
  std::optional<std::array<RouteGateEnd, kRouteGateEndCount>> route_gate_ends;
  std::uint32_t roomBounds = 0;
  std::uint8_t directions[kNavigationDirections]{};
  void* roomData = nullptr;
  std::uint64_t room_generation = 0;

  [[nodiscard]] bool RoomBindingIsCurrent() const;
  [[nodiscard]] ActorAiState* Actor(std::size_t slot) const;
};

class LiveFrameOperation final : public FrameContext {
 public:
  LiveFrameOperation();
  ~LiveFrameOperation();
  LiveFrameOperation(const LiveFrameOperation&) = delete;
  LiveFrameOperation& operator=(const LiveFrameOperation&) = delete;
  LiveFrameOperation(LiveFrameOperation&&) = delete;
  LiveFrameOperation& operator=(LiveFrameOperation&&) = delete;
};

// The tile's blocked-direction byte in the room's terrain regions; nullptr,
// with a diagnostic, outside the room or its regions.
[[nodiscard]] std::uint8_t* FindTerrainRegionCell(FrameContext& frame,
                                                  int tile_x, int tile_z);

// Caches the actor and room tables into the frame context; returns the packed
// room bounds. A room whose auxiliary section cannot hold the terrain region
// header aborts with a diagnostic.
int CacheLiveActorAiWorkingState(FrameContext& frame);
// Captures bindings without restarting the movement random stream.
int CaptureLiveActorAiQueryInputs(FrameContext& frame);
void RestoreLiveMovementRandomState(std::uint32_t state);
// Runs the frame's AI stages; a frame with a room map but no room state or
// linked actor list aborts with a diagnostic.
void RunLiveActorAiUpdateStages();
void TickLiveActorDecisionTimers(VS::Battle::Ai::PerceptionUpdateView* view);
void InitializeLiveActorLocomotionMode(VS::Battle::Ai::AiCreationView* view);
// An actor ID outside the AI table aborts; an empty slot is left alone.
void SetLiveActorVerticalMovementSteps(int actor_id, int walk_step,
                                       int run_step);
// The room's direction codes cached in the frame context.
[[nodiscard]] NavigationDirectionCodes LiveDirectionCodes(
    const FrameContext& frame);
// Whether the room has route data, whose terrain regions hold each tile's
// blocked directions.
[[nodiscard]] bool LiveHasRoomData(const FrameContext& frame);
// The tile's blocked-direction bits; nothing without the room's regions or
// outside them.
[[nodiscard]] std::optional<std::uint8_t> LiveTerrainRegionCell(
    FrameContext& frame, int x, int z);
// The room AI state's walkable tile bounds; nothing without a room AI state.
[[nodiscard]] std::optional<RoomTileBounds> LiveRoomTileBounds(
    const FrameContext& frame);

template <typename World>
class LiveFrameWorld : public World {
 public:
  explicit LiveFrameWorld(FrameContext& frame) : frame_(frame) {}

 protected:
  [[nodiscard]] FrameContext& Frame() const { return frame_; }

 private:
  FrameContext& frame_;
};

// The room-region queries a typed world answers from the frame context.
template <typename World>
class LiveRoomRegions : public LiveFrameWorld<World> {
 public:
  using LiveFrameWorld<World>::LiveFrameWorld;

  [[nodiscard]] NavigationDirectionCodes DirectionCodes() const override {
    return LiveDirectionCodes(this->Frame());
  }
  [[nodiscard]] bool HasRoomData() const override {
    return LiveHasRoomData(this->Frame());
  }
  [[nodiscard]] std::optional<std::uint8_t> TerrainRegionCell(
      int x, int z) const override {
    return LiveTerrainRegionCell(this->Frame(), x, z);
  }
};
}  // namespace VS::Battle::Ai
