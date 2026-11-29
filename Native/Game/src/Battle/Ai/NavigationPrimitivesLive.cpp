// Hand-maintained (tools/port/owned.csv).
// Live binding for the navigation primitives (NavigationPrimitives.cpp).
#include "Battle/Ai/NavigationPrimitivesLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <memory>
#include <optional>
#include <span>

#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/Movement.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActorCleanupLive.hpp"
#include "Battle/Ai/ActorCommandsLive.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/AiViews.hpp"
#include "Battle/Ai/AreaRouteLive.hpp"
#include "Battle/Ai/BlockedMovementLive.hpp"
#include "Battle/Ai/CurrentTerrain.hpp"
#include "Battle/Ai/EngagementLive.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/GroundNavigationLive.hpp"
#include "Battle/Ai/LiveRequire.hpp"
#include "Battle/Ai/Movement.hpp"
#include "Battle/Ai/Navigation.hpp"
#include "Battle/Ai/Perception.hpp"
#include "Battle/Ai/SpecialTerrainLive.hpp"
#include "Battle/Damage.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/FrameTiming.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/PlatformPlacementLive.hpp"
#include "Field/Room.hpp"
#include "Legacy/Psx.hpp"

namespace VS::Battle::Ai {
namespace {
constexpr std::size_t kRouteAuxiliaryBytes = 0x498;
constexpr unsigned kSuspendedActorCommands = 0xC0;
constexpr unsigned kTileMask = 0xFF;
constexpr int kTileZShift = 16;

struct OverrideAllocation {
  ActorAiState* source = nullptr;
  ActorAiState* parent = nullptr;
  std::optional<Actors::ActorAiBinding> owner;
  std::uint64_t generation = 0;
};

std::array<OverrideAllocation, kNavigationActorSlots> overrideAllocations;
std::uint64_t overrideGeneration = 0;

void RegisterOverrideAllocation(std::size_t slot, ActorAiState& parent,
                                ActorAiState* source) {
  auto& allocation = overrideAllocations.at(slot);
  Require(allocation.source == nullptr,
          "AI navigation override already has a tracked allocation");
  if (++overrideGeneration == 0) ++overrideGeneration;
  const auto owner = Actors::CaptureLiveActorAiBindingForState(&parent);
  allocation = {.source = source,
                .parent = &parent,
                .owner = owner,
                .generation = overrideGeneration};
}

static_assert(std::size(VS::Battle::Ai::actorAiStates) ==
              kNavigationActorSlots);
static_assert(kFrameActorSlots == kNavigationActorSlots);
static_assert(std::size(FrameContext{}.directions) == kNavigationDirections);
// The route table is 256 words followed, at 0x454, by eight link end pairs.
static_assert(sizeof(VS::Battle::Ai::RouteGateEndRecord) == 2);
static_assert(kRouteWordCount * sizeof(std::uint32_t) <=
              kRoomRouteGateEndsOffset);
static_assert(kRoomRouteGateEndsOffset +
                  (kRouteGateEndCount *
                   sizeof(VS::Battle::Ai::RouteGateEndRecord)) <=
              kRouteAuxiliaryBytes);
static_assert(sizeof(VS::Battle::Ai::ActorAiState{}.step_height_bytes) ==
              sizeof(std::uint16_t));

class LiveNavigationGrid final : public NavigationGrid {
 public:
  [[nodiscard]] bool HasTileFlags() const override {
    return VS::Battle::Ai::tileFlagMap != nullptr;
  }
  [[nodiscard]] std::uint16_t TileFlags(int x, int z) const override {
    return VS::Battle::Ai::tileFlagMap[z][x];
  }
  void SetTileFlags(int x, int z, std::uint16_t flags) override {
    VS::Battle::Ai::tileFlagMap[z][x] = flags;
  }
  [[nodiscard]] bool HasOccupancyHeights() const override {
    return VS::Battle::Ai::specialTerrainHeights != nullptr;
  }
  [[nodiscard]] std::uint16_t OccupancyHeight(int x, int z) const override {
    return VS::Battle::Ai::specialTerrainHeights[z][x];
  }
  void SetOccupancyHeight(int x, int z, std::uint16_t value) override {
    VS::Battle::Ai::specialTerrainHeights[z][x] = value;
  }
};

class LiveSpecialTerrainBuilder final : public SpecialTerrainBuilder {
 public:
  [[nodiscard]] bool HasNativeMaps() const override {
    return VS::Battle::Ai::tileFlagMap != nullptr &&
           VS::Battle::Ai::specialTerrainHeights != nullptr;
  }
  void BuildSpecialTerrainHeights() override {
    BuildLiveAiSpecialTerrainHeights();
  }
};

TileOccupantPlacement PlacementOf(const VS::Field::GimmickInstance* gimmick) {
  Require(gimmick != nullptr, "Gimmick occupancy requires an instance");
  return {.x = static_cast<std::uint8_t>(gimmick->tile_x),
          .layer = static_cast<std::uint8_t>(gimmick->tile_layer),
          .z = static_cast<std::uint8_t>(gimmick->tile_z)};
}

std::uint32_t LiveVisiblePlatformMask() {
  constexpr std::size_t kOriginalPlatformCapacity = 13;
  if (VS::Field::roomData.moving_platforms == nullptr) return 0;
  const auto bytes = VS::Field::roomData.header.moving_platforms_length;
  Require(bytes % sizeof(VS::Field::MpdMovingPlatform) == 0 &&
              bytes / sizeof(VS::Field::MpdMovingPlatform) <=
                  kOriginalPlatformCapacity,
          "Route availability: moving-platform count exceeds the original "
          "bounded buffer");
  const auto points = VS::Field::CollectLiveMovingPlatformPositions();
  Require(points.size() <= kOriginalPlatformCapacity,
          "Route availability: moving-platform producer returned an invalid "
          "count");
  std::array<std::int16_t, kOriginalPlatformCapacity> indices{};
  for (std::size_t index = 0; index < points.size(); ++index) {
    indices[index] = points[index].platform_index;
  }
  return VisiblePlatformMask(std::span(indices).first(points.size()));
}

std::array<RouteGateEnd, kRouteGateEndCount> LiveRouteGateEnds() {
  return DecodeRouteGateEnds(
      std::span<const RouteGateEndRecord, kRouteGateEndCount>(
          VS::Battle::Ai::routeGates, kRouteGateEndCount));
}

VS::Battle::Ai::ActorAiState& ActorState(int actor_id) {
  auto* state =
      VS::Battle::Ai::actorAiStates[static_cast<std::size_t>(actor_id)];
  Require(state != nullptr, "AI navigation requires the actor's AI state");
  return *state;
}

VS::Battle::Ai::ActorAiState& OverrideRoute(int actor_id) {
  auto* route = static_cast<VS::Battle::Ai::ActorAiState*>(
      ActorState(actor_id).native_pointer_18c);
  Require(route != nullptr, "AI navigation requires the actor's override");
  return *route;
}

class LiveNavigationOverrideCopy final : public NavigationOverrideCopy {
 public:
  explicit LiveNavigationOverrideCopy(VS::Battle::Ai::ActorAiState* destination)
      : destination_(destination) {}

  [[nodiscard]] bool HasSource(int actor_id) const override {
    return VS::Battle::Ai::actorAiStates[static_cast<std::size_t>(actor_id)] !=
           nullptr;
  }
  [[nodiscard]] bool HasDestination() const override {
    return destination_ != nullptr;
  }
  void CopySource(int actor_id) override {
    *destination_ = ActorState(actor_id);
  }
  void ApplySettings(const NavigationOverrideSettings& settings) override {
    destination_->actor_id = settings.actor_id;
    std::memcpy(destination_->step_height_bytes.data(), &settings.step_height,
                sizeof(settings.step_height));
    destination_->reserved_b2 = settings.tile_step_limit;
    destination_->navigation_flags = settings.navigation_flags;
    destination_->recovery_frames = settings.repeat_wait;
    destination_->routes_by_area = settings.area_settings;
    destination_->movement_enabled = settings.movement_enabled;
  }

 private:
  VS::Battle::Ai::ActorAiState* destination_;
};

class LiveNavigationOverrideHost final : public NavigationOverrideHost {
 public:
  [[nodiscard]] bool HasTileFlags() const override {
    return VS::Battle::Ai::tileFlagMap != nullptr;
  }
  [[nodiscard]] bool HasActorState(int actor_id) const override {
    return VS::Battle::Ai::actorAiStates[static_cast<std::size_t>(actor_id)] !=
           nullptr;
  }
  [[nodiscard]] bool HasOverride(int actor_id) const override {
    return ActorState(actor_id).native_pointer_18c != nullptr;
  }
  [[nodiscard]] std::optional<std::uint32_t> OverrideTrackedTile(
      int actor_id) const override {
    const auto& route = OverrideRoute(actor_id);
    if (route.native_pointer64 == nullptr) return std::nullopt;
    std::uint32_t tile;
    std::memcpy(&tile, route.native_pointer64, sizeof(tile));
    return tile;
  }
  [[nodiscard]] std::uint32_t OverrideDestination(int actor_id) const override {
    return OverrideRoute(actor_id).destination.word;
  }
  [[nodiscard]] bool MatchesActorAndRoom(int actor_id) const override {
    const auto& state = ActorState(actor_id);
    return state.actor_id == actor_id && state.actor != nullptr &&
           static_cast<void*>(state.actor) ==
               static_cast<void*>(
                   VS::Battle::actors[static_cast<std::size_t>(actor_id)]) &&
           VS::Battle::Ai::roomAiState != nullptr;
  }
  void ReleaseEngagement(int actor_id) override {
    auto* state = &ActorState(actor_id);
    DisengageLiveActor(state);
    ResetLiveActorAwarenessIndicator(
        reinterpret_cast<VS::Battle::Ai::PlanEvaluationView*>(state));
    UnlinkLiveEngagedActor(state);
  }
  bool AllocateOverride(int actor_id) override {
    auto* storage = static_cast<VS::Battle::Ai::ActorAiState*>(
        VS::Core::Memory::AllocateLiveFromHighEnd(
            sizeof(VS::Battle::Ai::ActorAiState)));
    if (storage == nullptr) return false;
    auto& parent = ActorState(actor_id);
    parent.native_pointer_18c = std::construct_at(storage);
    RegisterOverrideAllocation(static_cast<std::size_t>(actor_id), parent,
                               storage);
    return true;
  }
  bool CopyOverrideState(int actor_id,
                         NavigationOverrideTarget where) override {
    LiveNavigationOverrideCopy copy(Destination(actor_id, where));
    return CopyActorNavigationOverrideState(copy, actor_id);
  }
  void SetScriptedTarget(int actor_id, NavigationOverrideTarget where,
                         std::uint32_t target) override {
    auto* destination = Destination(actor_id, where);
    destination->scripted_target_xz = target;
  }

 private:
  static VS::Battle::Ai::ActorAiState* Destination(
      int actor_id, NavigationOverrideTarget where) {
    auto* state = &ActorState(actor_id);
    auto* destination = state;
    if (where == NavigationOverrideTarget::kNewRoute) {
      destination =
          static_cast<VS::Battle::Ai::ActorAiState*>(state->native_pointer_18c);
    }
    return destination;
  }
};

ScriptedRoute LoadRoute(const VS::Battle::Ai::ActorAiState& state) {
  return {.actor_id = state.actor_id,
          .locomotion_mode = state.locomotion_mode,
          .route_gate = state.route_gate,
          .movement_wait = state.movement_wait,
          .navigation_flags = state.navigation_flags,
          .ignore_floor = state.ignore_floor_mask,
          .gait = state.run_requested,
          .movement_target = state.movement_target,
          .is_stuck = state.is_stuck,
          .height_filter = state.limits_climbs,
          .repeat_wait = state.recovery_frames,
          .tile = state.tile.word,
          .x = state.position.vx,
          .y = state.position.vy,
          .z = state.position.vz,
          .position_pad = state.position.pad,
          .fine_x = state.fine_x,
          .fine_layer = state.fine_layer,
          .fine_z = state.fine_z,
          .fine_status = state.fine_status,
          .ground_area = state.ground_area,
          .area_exception = state.reserved154_area,
          .scripted_target = state.scripted_target_xz,
          .move_x = state.move_x,
          .move_z = state.move_z,
          .destination = state.destination.word};
}

void StoreRouteRecord(const ScriptedRoute& route,
                      VS::Battle::Ai::ActorAiState& state) {
  state.actor_id = route.actor_id;
  state.locomotion_mode = route.locomotion_mode;
  state.route_gate = route.route_gate;
  state.movement_wait = route.movement_wait;
  state.navigation_flags = route.navigation_flags;
  state.ignore_floor_mask = route.ignore_floor;
  state.run_requested = route.gait;
  state.movement_target = route.movement_target;
  state.is_stuck = route.is_stuck;
  state.limits_climbs = route.height_filter;
  state.recovery_frames = route.repeat_wait;
  state.tile.word = route.tile;
  state.position.vx = route.x;
  state.position.vy = route.y;
  state.position.vz = route.z;
  state.position.pad = route.position_pad;
  state.fine_x = route.fine_x;
  state.fine_layer = route.fine_layer;
  state.fine_z = route.fine_z;
  state.fine_status = route.fine_status;
  state.ground_area = route.ground_area;
  state.reserved154_area = route.area_exception;
  state.scripted_target_xz = route.scripted_target;
  state.move_x = route.move_x;
  state.move_z = route.move_z;
  state.destination.word = route.destination;
}

class LiveScriptedRouteHost final : public LiveFrameWorld<ScriptedRouteHost> {
 public:
  using LiveFrameWorld::LiveFrameWorld;

  void BeginUpdate() override {
    CacheLiveActorAiWorkingState(Frame());
    cursor_ = 0;
  }
  [[nodiscard]] std::optional<ScriptedRouteActor> NextActor() override {
    const auto& roster = Frame().RosterInputs();
    const auto ids = roster.order.Ids();
    if (cursor_ >= ids.size()) return std::nullopt;
    const auto id = ids[cursor_++];
    return ScriptedRouteActor{.id = id,
                              .suspended = (roster.command_states[id] &
                                            kSuspendedActorCommands) != 0};
  }
  void StampBudgetTick() override {
    Frame().lastBudgetTick = VS::Core::ElapsedFrameCounterTicks();
  }
  [[nodiscard]] std::optional<ScriptedRoute> Route(int actor_id) override {
    const auto* base = Frame().Actor(static_cast<std::size_t>(actor_id));
    auto* route = base != nullptr
                      ? static_cast<ActorAiState*>(base->native_pointer_18c)
                      : nullptr;
    route_.reset();
    if (route == nullptr) return std::nullopt;
    route_.emplace(Frame(), route);
    return LoadRoute(RouteState());
  }
  [[nodiscard]] std::optional<RouteModelPlacement> Placement(
      int actor_id) const override {
    const auto* model = Frame().Model(actor_id);
    if (model == nullptr || !Frame().tileFlags) {
      return std::nullopt;
    }
    const auto& instance = *model;
    return RouteModelPlacement{.tile_x = instance.current_tile.x,
                               .tile_layer = instance.current_tile.layer,
                               .tile_z = instance.current_tile.z,
                               .tile_status = instance.current_tile.spare,
                               .x = instance.position.x,
                               .y = instance.position.y,
                               .z = instance.position.z,
                               .position_pad = instance.position.w};
  }
  [[nodiscard]] std::uint16_t TileFlags(int x, int z) const override {
    return Frame().TileFlagsAt(x, z);
  }
  void StoreRoute(const ScriptedRoute& route) override {
    StoreRouteRecord(route, RouteState());
  }
  void ClearDirectionCache() override { Frame().ClearDirectionTests(); }
  void MoveTowardDestinationTile(ScriptedRoute& route) override {
    auto& state = RouteState();
    StoreRouteRecord(route, state);
    MoveLiveActorTowardDestinationTile(Frame(), &state, 0);
    route = LoadRoute(RouteState());
  }
  void UpdateNavigationAreaMovement(ScriptedRoute& route) override {
    auto& state = RouteState();
    StoreRouteRecord(route, state);
    UpdateLiveNavigationAreaMovement(
        Frame(), reinterpret_cast<VS::Battle::Ai::TerrainMoveView*>(&state));
    route = LoadRoute(RouteState());
  }
  void DispatchTileMovement(ScriptedRoute& route) override {
    auto& state = RouteState();
    StoreRouteRecord(route, state);
    DispatchLiveAiLocomotionMode(Frame(), &state, 0, 0);
    route = LoadRoute(RouteState());
  }
  void FinishRoute(ScriptedRoute& route) override {
    auto& state = RouteState();
    StoreRouteRecord(route, state);
    IssueLiveActorCommand(Frame(), &state, 0);
    VS::Battle::Ai::FreeLiveActorNavigationOverride(RouteState().actor_id);
    route_.reset();
  }
  void SaveMovementRandomState() override {
    SaveLiveMovementRandomState(Frame());
  }

 private:
  ActorAiState& RouteState() const {
    if (route_) return route_->RequireCurrent();
    Core::Errorf("ai", "Scripted navigation requires an active route");
    std::abort();
  }

  std::size_t cursor_ = 0;
  std::optional<FrameActorBinding> route_;
};
}  // namespace

std::optional<NavigationOverrideBinding> CaptureLiveNavigationOverrideBinding(
    const ActorAiState* source) {
  if (source == nullptr) return std::nullopt;
  for (std::size_t slot = 0; slot < overrideAllocations.size(); ++slot) {
    const auto& allocation = overrideAllocations[slot];
    if (allocation.source == source) {
      return NavigationOverrideBinding{slot, allocation.generation,
                                       allocation.parent};
    }
  }
  return std::nullopt;
}

ActorAiState* ResolveLiveNavigationOverrideBinding(
    const NavigationOverrideBinding& binding) {
  if (binding.slot >= overrideAllocations.size()) {
    Core::Warnf("ai", "AI navigation override binding has an invalid slot");
    return nullptr;
  }
  const auto& allocation = overrideAllocations[binding.slot];
  if (allocation.source == nullptr ||
      allocation.generation != binding.generation ||
      allocation.parent != binding.parent ||
      (allocation.owner && Actors::ResolveLiveActorAiBinding(
                               *allocation.owner) != allocation.parent)) {
    Core::Debugf("ai", "AI navigation override allocation has retired");
    return nullptr;
  }
  if (allocation.parent->native_pointer_18c != allocation.source) {
    Core::Warnf("ai", "AI navigation override lost its parent binding");
    return nullptr;
  }
  return allocation.source;
}

void RetireLiveNavigationOverrideBinding(const ActorAiState* source) {
  if (source == nullptr) return;
  for (auto& allocation : overrideAllocations) {
    if (allocation.source == source) {
      allocation = {};
      return;
    }
  }
}

void InvalidateLiveNavigationOverrideBindings() {
  overrideAllocations.fill({});
}

void ReserveLiveAiDestinationTile(int x, int z) {
  LiveNavigationGrid grid;
  Require(ReserveAiDestinationTile(grid, x, z),
          "AI tile reservation is outside the grid");
}

void MarkLiveAiTileDynamicObstacle(int x, int z) {
  LiveNavigationGrid grid;
  Require(MarkAiTileDynamicObstacle(grid, x, z),
          "AI dynamic obstacle is outside the grid");
}

void AddLiveAiTileOccupant(const VS::Field::GimmickInstance* gimmick) {
  LiveNavigationGrid grid;
  Require(AddAiTileOccupant(grid, PlacementOf(gimmick)),
          "Gimmick occupancy placement is invalid");
}

void RemoveLiveAiTileOccupant(const VS::Field::GimmickInstance* gimmick) {
  LiveNavigationGrid grid;
  Require(RemoveAiTileOccupant(grid, PlacementOf(gimmick)),
          "Gimmick occupancy placement is invalid");
}

int IsLiveAdjacentTileStepBlocked(VS::Battle::Ai::FrameContext& frame,
                                  unsigned int tile, int direction) {
  NavigationDirectionCodes directions{};
  std::copy(std::begin(frame.directions), std::end(frame.directions),
            directions.begin());
  const auto blocked = IsAdjacentTileStepBlocked(
      CurrentTerrain(frame), directions, static_cast<int>(tile & kTileMask),
      static_cast<int>((tile >> kTileZShift) & kTileMask), direction);
  Require(blocked.has_value(), "AI neighbor step query is invalid");
  return *blocked ? 1 : 0;
}

void BuildLiveAiTerrainHeightsWithWorkspace() {
  LiveSpecialTerrainBuilder builder;
  Require(BuildAiTerrainHeightsWithWorkspace(builder),
          "Special terrain build requires active native maps");
}

void UpdateLiveRouteGateAvailability() {
  const auto active = LiveVisiblePlatformMask();
  if (VS::Battle::Ai::roomAuxiliaryData == nullptr) return;
  auto* auxiliary =
      static_cast<std::uint8_t*>(VS::Battle::Ai::roomAuxiliaryData);
  Require(
      auxiliary == VS::Field::roomData.ai_navigation &&
          VS::Field::roomData.header.ai_navigation_length >=
              kRouteAuxiliaryBytes &&
          reinterpret_cast<const std::uint8_t*>(VS::Battle::Ai::routeGates) ==
              auxiliary + kRoomRouteGateEndsOffset,
      "Route availability: route table does not belong to the active "
      "room auxiliary section");
  std::array<std::uint32_t, kRouteWordCount> routes{};
  for (std::size_t index = 0; index < kRouteWordCount; ++index) {
    std::uint32_t word;
    std::memcpy(&word, auxiliary + (index * sizeof(std::uint32_t)),
                sizeof word);
    routes[index] = word;
  }
  Require(UpdateRouteGateAvailability(routes, LiveRouteGateEnds(), active),
          "Route availability: first route word depends on an original "
          "stack-register value");
  for (std::size_t index = 0; index < kRouteWordCount; ++index) {
    auto* location = auxiliary + (index * sizeof(std::uint32_t));
    const std::uint32_t word = routes[index];
    std::memcpy(location, &word, sizeof word);
  }
}

int HasLiveActorNavigationState(int actor_id) {
  const LiveNavigationOverrideHost host;
  const auto present = HasActorNavigationState(host, actor_id);
  Require(present.has_value(), "AI navigation actor ID is out of bounds");
  return *present ? 1 : 0;
}

int LiveActorNavigationOverrideStatus(int actor_id) {
  const LiveNavigationOverrideHost host;
  const auto status = ActorNavigationOverrideStatus(host, actor_id);
  Require(status.has_value(), "AI navigation override status is invalid");
  return *status;
}

void CopyLiveActorNavigationOverrideState(
    int actor_id, VS::Battle::Ai::ActorAiState* destination) {
  LiveNavigationOverrideCopy copy(destination);
  Require(CopyActorNavigationOverrideState(copy, actor_id),
          "AI navigation copy requires a valid actor and both states");
}

void SetLiveActorNavigationOverride(int actor_id, int x, int z) {
  LiveNavigationOverrideHost host;
  Require(SetActorNavigationOverride(host, actor_id, x, z),
          "Scripted navigation request is invalid");
}

void UpdateLiveActorNavigationOverrides() {
  LiveFrameOperation frame;
  LiveScriptedRouteHost host(frame);
  Require(UpdateActorNavigationOverrides(host),
          "Scripted navigation update is invalid");
}
}  // namespace VS::Battle::Ai
