// Hand-maintained (tools/port/owned.csv).
// Live binding for the ground navigation (GroundNavigation.cpp).
#include "Battle/Ai/GroundNavigationLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <optional>
#include <utility>

#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/Movement.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActorCommandsLive.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/AiViews.hpp"
#include "Battle/Ai/AreaRouteLive.hpp"
#include "Battle/Ai/BlockedMovementLive.hpp"
#include "Battle/Ai/CurrentTerrain.hpp"
#include "Battle/Ai/DecisionPrimitivesLive.hpp"
#include "Battle/Ai/FlightMovementLive.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/LiveRequire.hpp"
#include "Battle/Ai/Movement.hpp"
#include "Battle/Ai/MovementBehaviorLive.hpp"
#include "Battle/Ai/Navigation.hpp"
#include "Battle/Ai/RadialMovementLive.hpp"
#include "Battle/Ai/RoomAiMap.hpp"
#include "Battle/Damage.hpp"
#include "Core/Diagnostics.hpp"
#include "Legacy/Psx.hpp"

namespace VS::Battle::Ai {
namespace {
constexpr std::size_t kHesitationKinds = 4;
constexpr int kRouteLinkEnds = 2;

static_assert(kFrameActorSlots == kNavigationActorSlots);
static_assert(
    std::tuple_size_v<
        decltype(VS::Battle::Ai::ActorAiState::movement_mode_counters)> ==
    kMovementModeCounterCount);
static_assert(sizeof(VS::Battle::Ai::ActorAiState{}.step_height_bytes) ==
              sizeof(std::uint16_t));
static_assert(sizeof(VS::Battle::Ai::ActorAiState{}.detour_tile_bytes) ==
              sizeof(std::uint32_t));
static_assert(sizeof(VS::Battle::Ai::ActorAiState{}.route_exit_bytes) ==
              sizeof(std::uint32_t));
static_assert(sizeof(VS::Battle::Ai::TilePosition) == sizeof(std::uint32_t));
// The movement views alias the actor AI state they are handed.
static_assert(offsetof(VS::Battle::Ai::MoveTargetView, movement_disabled) ==
              offsetof(VS::Battle::Ai::ActorAiState, ground_moves_disabled));
static_assert(offsetof(VS::Battle::Ai::MoveTargetView, tile) ==
              offsetof(VS::Battle::Ai::ActorAiState, tile));
static_assert(offsetof(VS::Battle::Ai::MoveTargetView, destination) ==
              offsetof(VS::Battle::Ai::ActorAiState, destination));
static_assert(offsetof(VS::Battle::Ai::MovementPathView, tile) ==
              offsetof(VS::Battle::Ai::ActorAiState, tile));
static_assert(offsetof(VS::Battle::Ai::MovementPathView, movement_flags) ==
              offsetof(VS::Battle::Ai::ActorAiState, movement_flags));
static_assert(offsetof(VS::Battle::Ai::MovementPathView, destination) ==
              offsetof(VS::Battle::Ai::ActorAiState, destination));
static_assert(offsetof(VS::Battle::Ai::MovementPathView, next_tile) ==
              offsetof(VS::Battle::Ai::ActorAiState, next_tile));
static_assert(offsetof(VS::Battle::Ai::MovementPathView, path) ==
              offsetof(VS::Battle::Ai::ActorAiState, navigation_flags));
static_assert(offsetof(VS::Battle::Ai::WanderView, is_stuck) ==
              offsetof(VS::Battle::Ai::ActorAiState, is_stuck));
static_assert(offsetof(VS::Battle::Ai::WanderView, tile) ==
              offsetof(VS::Battle::Ai::ActorAiState, tile));
// The approach plan's target and range lie in the state's reserved bytes.
static_assert(offsetof(VS::Battle::Ai::TargetApproachView, range) >=
                  offsetof(VS::Battle::Ai::ActorAiState, reserved_d9) &&
              offsetof(VS::Battle::Ai::TargetApproachView, range) +
                      sizeof(int) <=
                  offsetof(VS::Battle::Ai::ActorAiState, reserved_d9) +
                      sizeof(VS::Battle::Ai::ActorAiState{}.reserved_d9));
static_assert(offsetof(VS::Battle::Ai::TargetApproachView, target_id) >=
                  offsetof(VS::Battle::Ai::ActorAiState, reserved_d9) &&
              offsetof(VS::Battle::Ai::TargetApproachView, target_id) <
                  offsetof(VS::Battle::Ai::ActorAiState, reserved_d9) +
                      sizeof(VS::Battle::Ai::ActorAiState{}.reserved_d9));
// The pursuit flags the detour clears: 0xE4 lies in the reserved bytes, 0xE7
// and 0xE8 are named in both layouts.
static_assert(offsetof(VS::Battle::Ai::TargetApproachView,
                       chasing_lost_target) >=
                  offsetof(VS::Battle::Ai::ActorAiState, reserved_d9) &&
              offsetof(VS::Battle::Ai::TargetApproachView,
                       chasing_lost_target) <
                  offsetof(VS::Battle::Ai::ActorAiState, reserved_d9) +
                      sizeof(VS::Battle::Ai::ActorAiState{}.reserved_d9));
static_assert(offsetof(VS::Battle::Ai::TargetApproachView, recover_in_range) ==
              offsetof(VS::Battle::Ai::ActorAiState, opaque_e7));
static_assert(offsetof(VS::Battle::Ai::TargetApproachView, walked_close) ==
              offsetof(VS::Battle::Ai::ActorAiState, opaque_e8));
static_assert(offsetof(VS::Battle::Ai::MovementPathView, opaque_e4) ==
              offsetof(VS::Battle::Ai::TargetApproachView,
                       chasing_lost_target));
static_assert(offsetof(VS::Battle::Ai::MovementPathView, wait_timer) ==
              offsetof(VS::Battle::Ai::ActorAiState, recovery_frames));
static_assert(offsetof(VS::Battle::Ai::MovementPathView, opaque199) ==
              offsetof(VS::Battle::Ai::ActorAiState, detour_run));

VS::Battle::Ai::ActorAiState& State(void* view) {
  Require(view != nullptr, "AI ground navigation requires an AI state");
  return *static_cast<VS::Battle::Ai::ActorAiState*>(view);
}

std::uint32_t Word(const std::uint8_t* bytes) {
  std::uint32_t value = 0;
  std::memcpy(&value, bytes, sizeof(value));
  return value;
}

void LoadFlags(const VS::Battle::Ai::ActorAiState& state,
               GroundNavigator& nav) {
  nav.actor_id = state.actor_id;
  nav.gait = state.run_requested;
  nav.is_stuck = state.is_stuck;
  nav.height_filter = state.limits_climbs;
  nav.near_target_detour = state.allows_detours;
  nav.target_distance_filter = state.approach_only_edges;
  nav.ignore_floor = state.ignore_floor_mask;
  nav.movement_disabled = state.ground_moves_disabled;
  nav.toward_point = state.targets_point;
  nav.facing_locked = state.skips_backstep_hesitation;
  nav.height_filtered_movement = state.on_moving_platform;
  nav.movement_enabled = state.movement_enabled;
  nav.area_lock = state.routes_by_area;
  nav.terrain_reject_mask = state.terrain_reject_mask;
  nav.requested_movement_mode = state.requested_movement_mode;
  nav.locomotion_mode = state.locomotion_mode;
  nav.ground_area = state.ground_area;
  nav.area_exception = state.reserved154_area;
  nav.movement_target = state.movement_target;
  nav.locomotion_flags = state.locomotion_flags;
  nav.walk_step = state.walk_step;
  nav.run_step = state.run_step;
  nav.reaction_pending = state.facing_hesitation_count;
}

void LoadPlacement(const VS::Battle::Ai::ActorAiState& state,
                   GroundNavigator& nav) {
  nav.tile = state.tile.word;
  nav.previous_tile = state.previous_tile;
  nav.x = state.position.vx;
  nav.y = state.position.vy;
  nav.z = state.position.vz;
  nav.collision_radius = state.collision_radius;
  std::memcpy(&nav.step_height, state.step_height_bytes.data(),
              sizeof(nav.step_height));
  nav.tile_step_limit = state.reserved_b2;
  nav.max_range = state.max_range;
  nav.body_height = state.body_height;
  nav.fine_x = state.fine_x;
  nav.fine_z = state.fine_z;
  const auto& approach =
      *reinterpret_cast<const VS::Battle::Ai::TargetApproachView*>(&state);
  nav.approach_target_id = approach.target_id;
  nav.approach_range = approach.range;
  nav.pursuit_e4 = approach.chasing_lost_target;
  nav.pursuit_e7 = state.opaque_e7;
  nav.pursuit_e8 = state.opaque_e8;
}

void LoadMovement(const VS::Battle::Ai::ActorAiState& state,
                  GroundNavigator& nav) {
  nav.turn_timer = state.turn_step;
  nav.movement_wait = state.movement_wait;
  nav.target_x = state.target_x;
  nav.target_z = state.target_z;
  nav.movement_flags = state.movement_flags;
  nav.destination = state.destination.word;
  nav.next_tile = state.next_tile.word;
  nav.move_x = state.move_x;
  nav.move_z = state.move_z;
  nav.heading = state.heading;
  nav.navigation_flags = state.navigation_flags;
  nav.detour_tile = Word(state.detour_tile_bytes.data());
  nav.detour_repeats = state.detour_repeats;
  nav.detour_run = state.detour_run;
  nav.repeat_wait = state.recovery_frames;
  nav.route_gate = state.route_gate;
  nav.route_exit = Word(state.route_exit_bytes.data());
  nav.stall_counter = state.stall_counter;
  std::memcpy(nav.mode_counters.data(), state.movement_mode_counters.data(),
              nav.mode_counters.size());
}

GroundNavigator Load(const VS::Battle::Ai::ActorAiState& state) {
  GroundNavigator navigator;
  LoadFlags(state, navigator);
  LoadPlacement(state, navigator);
  LoadMovement(state, navigator);
  if (state.actor_id < std::size(VS::Battle::actors)) {
    const VS::Battle::Actor* const actor = VS::Battle::actors[state.actor_id];
    if (actor != nullptr && actor->stats != nullptr) {
      navigator.walk_step = actor->stats->walk_speed;
      navigator.run_step = actor->stats->run_speed;
      navigator.max_range = std::max(navigator.walk_step, navigator.run_step);
    }
  }
  return navigator;
}

void StoreFlags(const GroundNavigator& nav,
                VS::Battle::Ai::ActorAiState& state) {
  state.actor_id = nav.actor_id;
  state.run_requested = nav.gait;
  state.is_stuck = nav.is_stuck;
  state.limits_climbs = nav.height_filter;
  state.allows_detours = nav.near_target_detour;
  state.approach_only_edges = nav.target_distance_filter;
  state.ignore_floor_mask = nav.ignore_floor;
  state.ground_moves_disabled = nav.movement_disabled;
  state.targets_point = nav.toward_point;
  state.skips_backstep_hesitation = nav.facing_locked;
  state.on_moving_platform = nav.height_filtered_movement;
  state.movement_enabled = nav.movement_enabled;
  state.routes_by_area = nav.area_lock;
  state.terrain_reject_mask = nav.terrain_reject_mask;
  state.requested_movement_mode = nav.requested_movement_mode;
  state.locomotion_mode = nav.locomotion_mode;
  state.ground_area = nav.ground_area;
  state.reserved154_area = nav.area_exception;
  state.movement_target = nav.movement_target;
  state.locomotion_flags = nav.locomotion_flags;
  state.walk_step = static_cast<std::uint8_t>(nav.walk_step);
  state.run_step = static_cast<std::uint8_t>(nav.run_step);
  state.facing_hesitation_count = nav.reaction_pending;
}

void StorePlacement(const GroundNavigator& nav,
                    VS::Battle::Ai::ActorAiState& state) {
  state.tile.word = nav.tile;
  state.previous_tile = nav.previous_tile;
  state.position.vx = nav.x;
  state.position.vy = nav.y;
  state.position.vz = nav.z;
  state.collision_radius = nav.collision_radius;
  std::memcpy(state.step_height_bytes.data(), &nav.step_height,
              sizeof(nav.step_height));
  state.reserved_b2 = nav.tile_step_limit;
  state.max_range = static_cast<std::uint8_t>(nav.max_range);
  state.body_height = nav.body_height;
  state.fine_x = nav.fine_x;
  state.fine_z = nav.fine_z;
  reinterpret_cast<VS::Battle::Ai::TargetApproachView&>(state)
      .chasing_lost_target = nav.pursuit_e4;
  state.opaque_e7 = nav.pursuit_e7;
  state.opaque_e8 = nav.pursuit_e8;
}

void StoreMovement(const GroundNavigator& nav,
                   VS::Battle::Ai::ActorAiState& state) {
  state.turn_step = nav.turn_timer;
  state.movement_wait = nav.movement_wait;
  state.target_x = nav.target_x;
  state.target_z = nav.target_z;
  state.movement_flags = nav.movement_flags;
  state.destination.word = nav.destination;
  state.next_tile.word = nav.next_tile;
  state.move_x = nav.move_x;
  state.move_z = nav.move_z;
  state.heading = nav.heading;
  state.navigation_flags = nav.navigation_flags;
  std::memcpy(state.detour_tile_bytes.data(), &nav.detour_tile,
              sizeof(nav.detour_tile));
  state.detour_repeats = nav.detour_repeats;
  state.detour_run = nav.detour_run;
  state.recovery_frames = nav.repeat_wait;
  state.route_gate = nav.route_gate;
  std::memcpy(state.route_exit_bytes.data(), &nav.route_exit,
              sizeof(nav.route_exit));
  state.stall_counter = nav.stall_counter;
  std::memcpy(state.movement_mode_counters.data(), nav.mode_counters.data(),
              nav.mode_counters.size());
}

void Store(const GroundNavigator& navigator,
           VS::Battle::Ai::ActorAiState& state) {
  StoreFlags(navigator, state);
  StorePlacement(navigator, state);
  StoreMovement(navigator, state);
}

VS::Battle::Ai::MovementPathView* PathView(
    VS::Battle::Ai::ActorAiState& state) {
  return reinterpret_cast<VS::Battle::Ai::MovementPathView*>(&state);
}

int FlightTest(FrameContext& frame, VS::Battle::Ai::MovementPathView* view,
               int direction) {
  return CanLiveActorFlyInDirection(
      frame, reinterpret_cast<VS::Battle::Ai::ActorAiState*>(view), direction);
}

const FrameModelInputs* Model(const FrameContext& frame, int actor_id) {
  if (actor_id < 0 || std::cmp_greater_equal(actor_id, kFrameActorSlots)) {
    return nullptr;
  }
  return frame.Model(actor_id);
}

// The room's AI frame, its maps and caches.
class LiveGroundRoom : public LiveRoomRegions<GroundNavigationWorld> {
 public:
  using LiveRoomRegions::LiveRoomRegions;

  [[nodiscard]] std::uint32_t RoomBounds() const override {
    return Frame().roomBounds;
  }
  [[nodiscard]] std::optional<RoomTileBounds> RoomTileLimits() const override {
    return LiveRoomTileBounds(Frame());
  }
  [[nodiscard]] bool HasTileMaps() const override {
    return Frame().tileFlags.has_value() && Frame().heightMap.has_value();
  }
  [[nodiscard]] std::uint16_t TileFlags(int x, int z) const override {
    return Frame().TileFlagsAt(x, z);
  }
  [[nodiscard]] Field::TerrainGrid Terrain() const override {
    return CurrentTerrain(Frame());
  }

  [[nodiscard]] std::uint8_t WalkValid() const override {
    return Frame().walk_valid;
  }
  void SetWalkValid(std::uint8_t bits) override { Frame().walk_valid = bits; }
  [[nodiscard]] std::uint8_t WalkPassable() const override {
    return Frame().walk_passable;
  }
  void SetWalkPassable(std::uint8_t bits) override {
    Frame().walk_passable = bits;
  }
  [[nodiscard]] std::uint8_t BlockerValid() const override {
    return Frame().blocker_valid;
  }
  void SetBlockerValid(std::uint8_t bits) override {
    Frame().blocker_valid = bits;
  }
  [[nodiscard]] std::uint8_t BlockerActor(int direction) const override {
    return Frame().blocker_actor[direction];
  }
  void SetBlockerActor(int direction, std::uint8_t actor) override {
    Frame().blocker_actor[direction] = actor;
  }

  void RewindCollisionActors() override { cursor_ = 0; }
  [[nodiscard]] std::optional<int> NextCollisionActor() override {
    const auto ids = Frame().RosterInputs().order.Ids();
    if (cursor_ >= ids.size()) return std::nullopt;
    return ids[cursor_++];
  }
  [[nodiscard]] std::optional<GroundCollisionActor> CollisionActor(
      int actor_id) const override {
    const auto* model = Model(Frame(), actor_id);
    if (model == nullptr) return std::nullopt;
    const auto* ai = Frame().ActorInputs(static_cast<std::size_t>(actor_id));
    GroundCollisionActor actor{.has_ai_state = ai != nullptr,
                               .model_moving = model->movement_mode != 0 ||
                                               model->locomotion_state != 0,
                               .model_x = model->position.x,
                               .model_y = model->position.y,
                               .model_z = model->position.z,
                               .model_radius = model->occupancy_radius,
                               .model_height = model->occupancy_height};
    if (ai != nullptr) {
      actor.planned_x = ai->next_position.x;
      actor.planned_y = ai->next_position.y;
      actor.planned_z = ai->next_position.z;
      actor.collision_radius = ai->collision_radius;
      actor.reach = ai->max_range;
      actor.body_height = ai->body_height;
    }
    return actor;
  }
  [[nodiscard]] std::optional<std::int16_t> ModelFacing(
      int actor_id) const override {
    const auto* model = Model(Frame(), actor_id);
    if (model == nullptr) return std::nullopt;
    return model->facing;
  }
  [[nodiscard]] std::optional<GroundPoint> ModelPosition(
      int actor_id) const override {
    const auto* model = Model(Frame(), actor_id);
    if (model == nullptr) return std::nullopt;
    return GroundPoint{.x = model->position.x, .z = model->position.z};
  }
  [[nodiscard]] std::optional<ActorDetourWait> OtherActorDetourWait(
      int actor_id) const override {
    const auto* other = OtherState(actor_id);
    if (other == nullptr) return std::nullopt;
    return ActorDetourWait{.movement_flags = other->movement_flags,
                           .repeat_wait = other->recovery_frames};
  }
  void SetOtherActorRepeatWait(int actor_id, std::uint8_t wait) override {
    auto* other = OtherState(actor_id);
    Require(other != nullptr, "AI detour nudge requires the actor's AI state");
    other->recovery_frames = wait;
  }

  int NextRandomMasked(int range) override {
    return NextLiveActorRandomMasked(Frame(), range);
  }
  [[nodiscard]] std::uint8_t HesitationLength(int kind) const override {
    if (kind < 0 || kind >= static_cast<int>(kHesitationKinds)) return 0;
    return std::bit_cast<std::array<std::uint8_t, kHesitationKinds>>(
        VS::Content::battleAiHesitationLengths[0])[static_cast<std::size_t>(
        kind)];
  }

  [[nodiscard]] bool HasRoomAiState() const override {
    return Frame().room.has_value();
  }
  [[nodiscard]] std::uint8_t ContactMask() const override {
    // A contact producer merges with current writes, not its older snapshot.
    const auto* room = Frame().RoomForMutation();
    Require(room != nullptr, "AI contacts require the captured live room");
    return room->reserved_e_prefix[0];
  }
  void SetContactMask(std::uint8_t mask) override {
    auto* room = Frame().RoomForMutation();
    Require(room != nullptr, "AI contacts require the captured live room");
    room->reserved_e_prefix[0] = mask;
    RefreshLiveFrameRoomInputs(Frame());
  }

  [[nodiscard]] bool HasRouteGates() const override {
    return Frame().route_gate_ends.has_value();
  }
  [[nodiscard]] RouteGateEnd RouteLinkStart(int link) const override {
    return Required(Frame().route_gate_ends,
                    "AI route link requires captured gate ends")
        [static_cast<std::size_t>(link) * kRouteLinkEnds];
  }

 private:
  VS::Battle::Ai::ActorAiState* OtherState(int actor_id) const {
    if (actor_id < 0 || std::cmp_greater_equal(actor_id, kFrameActorSlots)) {
      return nullptr;
    }
    return Frame().Actor(static_cast<std::size_t>(actor_id));
  }

  std::size_t cursor_ = 0;
};

// The room plus the actor AI state the navigator mirrors; each movement
// operation stores the navigator, runs the movement code and reloads it.
class LiveGroundWorld final : public LiveGroundRoom {
 public:
  LiveGroundWorld(FrameContext& frame, VS::Battle::Ai::ActorAiState* state)
      : LiveGroundRoom(frame), state_(frame, state) {}

  [[nodiscard]] ActorAiState& StateForMutation() const {
    return state_.RequireCurrent();
  }

  // The original passed the actor state, which the lookup ignores.
  int FindRouteGateAtTile(GroundNavigator& /*navigator*/,
                          std::uint32_t tile) override {
    return Required(FindLiveRouteGateLink(Frame(), tile, false),
                    "AI route link lookup refused its room or platforms");
  }

  void Recover(GroundNavigator& navigator) override {
    Run(navigator, [this](VS::Battle::Ai::ActorAiState& state) {
      RecoverLiveMovement(Frame(), &state);
    });
  }
  void IssueCommand(GroundNavigator& navigator, int intent) override {
    Run(navigator, [this, intent](VS::Battle::Ai::ActorAiState& state) {
      IssueLiveActorCommand(Frame(), &state, intent);
    });
  }
  void UpdateNavigationAreaMovement(GroundNavigator& navigator) override {
    Run(navigator, [this](VS::Battle::Ai::ActorAiState& state) {
      UpdateLiveNavigationAreaMovement(Frame(), TerrainView(state));
    });
  }
  void MoveWithHeightFilteredDirections(GroundNavigator& navigator) override {
    Run(navigator, [this](VS::Battle::Ai::ActorAiState& state) {
      MoveLiveWithHeightFilteredDirections(Frame(), TerrainView(state));
    });
  }
  void UpdateFlightMovement(GroundNavigator& navigator, int angle) override {
    Run(navigator, [this, angle](VS::Battle::Ai::ActorAiState& state) {
      UpdateLiveFlightMovement(Frame(), &state, angle);
    });
  }
  void UpdateFlightDirectionalMovement(GroundNavigator& navigator,
                                       int angle) override {
    Run(navigator, [this, angle](VS::Battle::Ai::ActorAiState& state) {
      UpdateLiveFlightDirectionalMovement(Frame(), &state, angle);
    });
  }
  void MoveToRadialDestination(GroundNavigator& navigator, int angle) override {
    Run(navigator, [this, angle](VS::Battle::Ai::ActorAiState& state) {
      MoveLiveToRadialDestination(Frame(), &state, angle);
    });
  }
  void MoveAwayFromReference(GroundNavigator& navigator, int angle) override {
    Run(navigator, [this, angle](VS::Battle::Ai::ActorAiState& state) {
      MoveLiveAwayFromReference(Frame(), &state, angle);
    });
  }
  void RefreshMovementCooldown(GroundNavigator& navigator) override {
    Run(navigator, [](VS::Battle::Ai::ActorAiState& state) {
      VS::Battle::Ai::RefreshLiveAiMovementCooldown(TerrainView(state));
    });
  }
  std::uint32_t FindAdjacentMovementDestination(GroundNavigator& navigator,
                                                int first, int second,
                                                std::uint32_t angle) override {
    std::uint32_t tile = 0;
    Run(navigator, [&](VS::Battle::Ai::ActorAiState& state) {
      tile = FindLiveAdjacentMovementDestination(
          Frame(), reinterpret_cast<VS::Battle::Ai::MoveTargetView*>(&state),
          first, second, angle);
    });
    return tile;
  }
  int CanFlyInDirection(GroundNavigator& navigator, int direction) override {
    int passable = 0;
    Run(navigator, [&](VS::Battle::Ai::ActorAiState& state) {
      passable = FlightTest(Frame(), PathView(state), direction);
    });
    return passable;
  }

 private:
  static VS::Battle::Ai::TerrainMoveView* TerrainView(
      VS::Battle::Ai::ActorAiState& state) {
    return reinterpret_cast<VS::Battle::Ai::TerrainMoveView*>(&state);
  }

  template <typename Operation>
  void Run(GroundNavigator& navigator, Operation operation) {
    auto& state = StateForMutation();
    Store(navigator, state);
    operation(state);
    navigator = Load(StateForMutation());
  }

  FrameActorBinding state_;
};

// A C path test over the actor AI state, run as a direction probe.
class LivePathProbe final : public LiveFrameWorld<GroundDirectionProbe> {
 public:
  LivePathProbe(FrameContext& frame, VS::Battle::Ai::ActorAiState& state,
                PathTest test)
      : LiveFrameWorld(frame), state_(frame, &state), test_(test) {
    Require(test != nullptr, "AI path probe requires a native callback");
  }
  [[nodiscard]] ActorAiState& StateForMutation() const {
    return state_.RequireCurrent();
  }
  [[nodiscard]] std::optional<int> Probe(GroundNavigator& navigator,
                                         int direction) override {
    auto& state = StateForMutation();
    Store(navigator, state);
    const int result = test_(Frame(), PathView(state), direction);
    navigator = Load(StateForMutation());
    return result;
  }

 private:
  FrameActorBinding state_;
  PathTest test_;
};

// Runs a mutating core routine over the state's navigator and stores it back.
template <typename Routine>
auto Update(FrameContext& frame, VS::Battle::Ai::ActorAiState& state,
            Routine routine) {
  LiveGroundWorld world(frame, &state);
  auto navigator = Load(world.StateForMutation());
  auto result = routine(world, navigator);
  Store(navigator, world.StateForMutation());
  return result;
}
}  // namespace

int LiveDestinationOccupancy(VS::Battle::Ai::FrameContext& frame,
                             VS::Battle::Ai::MoveTargetView* view,
                             unsigned int tile) {
  auto& state = State(view);
  LiveGroundWorld world(frame, &state);
  return Required(DestinationOccupancy(world, Load(state), tile),
                  "AI destination occupancy refused its room or actors");
}

int CanTraverseLiveTileEdge(VS::Battle::Ai::FrameContext& frame,
                            VS::Battle::Ai::MoveTargetView* view,
                            unsigned int from, unsigned int to, int direction) {
  auto& state = State(view);
  LiveGroundWorld world(frame, &state);
  return Required(CanTraverseTileEdge(world, Load(state), from, to, direction),
                  "AI tile edge query refused its direction or room");
}

int LiveDirectionalBlockingActor(VS::Battle::Ai::FrameContext& frame,
                                 VS::Battle::Ai::MovementPathView* view,
                                 int direction) {
  auto& state = State(view);
  LiveGroundWorld world(frame, &state);
  return Required(DirectionalBlockingActor(world, Load(state), direction),
                  "AI blocker query refused its direction or room");
}

int CanLiveActorWalkInDirection(VS::Battle::Ai::FrameContext& frame,
                                VS::Battle::Ai::WanderView* view,
                                int direction) {
  auto& state = State(view);
  LiveGroundWorld world(frame, &state);
  return Required(CanWalkInDirection(world, Load(state), direction),
                  "AI walk probe refused its direction or room")
             ? 1
             : 0;
}

unsigned int FindLiveGapLandingTile(VS::Battle::Ai::FrameContext& frame,
                                    VS::Battle::Ai::MoveTargetView* view,
                                    unsigned int tile, int direction,
                                    unsigned int from) {
  auto& state = State(view);
  LiveGroundWorld world(frame, &state);
  return Required(FindGapLandingTile(world, Load(state), tile, direction, from),
                  "AI gap landing query refused its direction or room");
}

void SetLiveDetourBoundary(VS::Battle::Ai::ActorAiState* view) {
  auto& state = State(view);
  auto navigator = Load(state);
  SetDetourBoundary(navigator);
  Store(navigator, state);
}

unsigned int RefreshLiveDetourProgress(VS::Battle::Ai::FrameContext& frame,
                                       VS::Battle::Ai::ActorAiState* view,
                                       unsigned int flags) {
  return Update(frame, State(view), [flags](auto& world, auto& navigator) {
    return RefreshDetourProgress(world, navigator, flags);
  });
}

int LiveCardinalPassabilityMask(VS::Battle::Ai::FrameContext& frame,
                                VS::Battle::Ai::MovementPathView* view,
                                PathTest test) {
  auto& state = State(view);
  LivePathProbe probe(frame, state, test);
  auto navigator = Load(probe.StateForMutation());
  const auto mask = CardinalPassabilityMask(navigator, probe);
  Store(navigator, probe.StateForMutation());
  return Required(mask, "AI cardinal passability probe refused");
}

unsigned int InitializeLiveObstacleDetour(VS::Battle::Ai::FrameContext& frame,
                                          VS::Battle::Ai::ActorAiState* view,
                                          unsigned int flags, PathTest test) {
  auto& state = State(view);
  LivePathProbe probe(frame, state, test);
  return Required(Update(frame, state,
                         [&](auto& world, auto& navigator) {
                           return InitializeObstacleDetour(world, navigator,
                                                           flags, probe);
                         }),
                  "AI obstacle detour refused its probe or hesitation");
}

int FollowLiveObstacleDetour(VS::Battle::Ai::FrameContext& frame,
                             VS::Battle::Ai::MovementPathView* view,
                             PathTest test, int blocked_flag_bit) {
  auto& state = State(view);
  LivePathProbe probe(frame, state, test);
  return Required(Update(frame, state,
                         [&](auto& world, auto& navigator) {
                           return FollowObstacleDetour(world, navigator, probe,
                                                       blocked_flag_bit);
                         }),
                  "AI obstacle detour refused its probe, room or blocker");
}

int UpdateLiveHesitationTurn(VS::Battle::Ai::FrameContext& frame, void* view,
                             int chance, int kind, int slot) {
  return Required(Update(frame, State(view),
                         [&](auto& world, auto& navigator) {
                           return UpdateHesitationTurn(world, navigator, chance,
                                                       kind, slot);
                         }),
                  "AI hesitation turn refused its slot, kind or length table");
}

int SelectLiveActorVerticalMovementStep(VS::Battle::Ai::ActorAiState* view,
                                        int* value, int* code) {
  Require(value != nullptr && code != nullptr,
          "AI vertical movement requires output storage");
  const auto step =
      Required(SelectActorVerticalMovementStep(Load(State(view))),
               "AI running vertical movement has no configured gait");
  if (!step.selected) return 0;
  *value = step.value;
  *code = step.code;
  return 1;
}

int IsTileBehindLiveActorTarget(VS::Battle::Ai::FrameContext& frame,
                                VS::Battle::Ai::ActorAiState* view,
                                unsigned int tile) {
  auto& state = State(view);
  const LiveGroundWorld world(frame, &state);
  return Required(IsTileBehindActorTarget(world, Load(state), tile),
                  "AI facing query requires actor and target models")
             ? 1
             : 0;
}

unsigned int FindLiveAiDescentTile(VS::Battle::Ai::FrameContext& frame,
                                   VS::Battle::Ai::ActorAiState* view,
                                   unsigned int tile, int direction,
                                   int steps) {
  auto& state = State(view);
  LiveGroundWorld world(frame, &state);
  return Required(FindAiDescentTile(world, Load(state), tile, direction, steps),
                  "AI descent scan refused its direction or room");
}

void ClearLiveAiContactOccupancy(int bit) {
  FrameContext frame;
  CaptureFrameRoomBinding(frame, BattleRoomAiRuntime());
  ClearLiveAiContactOccupancy(frame, bit);
}

void ClearLiveAiContactOccupancy(FrameContext& frame, int bit) {
  LiveGroundWorld world(frame, nullptr);
  ClearAiContactOccupancy(world, bit);
}

void SetLiveAiContactOccupancy(int bit) {
  FrameContext frame;
  CaptureFrameRoomBinding(frame, BattleRoomAiRuntime());
  SetLiveAiContactOccupancy(frame, bit);
}

void SetLiveAiContactOccupancy(FrameContext& frame, int bit) {
  LiveGroundWorld world(frame, nullptr);
  SetAiContactOccupancy(world, bit);
}

void BeginLiveAiTerrainMovement(VS::Battle::Ai::FrameContext& frame,
                                void* view) {
  Update(frame, State(view), [](auto& world, auto& navigator) {
    BeginAiTerrainMovement(world, navigator);
    return true;
  });
}

void BeginLiveAiAlternateTerrainMovement(VS::Battle::Ai::FrameContext& frame,
                                         VS::Battle::Ai::ActorAiState* view) {
  Update(frame, State(view), [](auto& world, auto& navigator) {
    BeginAiAlternateTerrainMovement(world, navigator);
    return true;
  });
}

void MoveLiveActorTowardDestinationTile(VS::Battle::Ai::FrameContext& frame,
                                        void* view, int /*angle*/) {
  Require(Update(frame, State(view),
                 [](auto& world, auto& navigator) {
                   return MoveActorTowardDestinationTile(world, navigator);
                 }),
          "AI destination move refused its route link or room");
}

void BeginLiveAiGroundMovement(VS::Battle::Ai::FrameContext& frame, void* view,
                               int angle) {
  Require(Update(frame, State(view),
                 [angle](auto& world, auto& navigator) {
                   return BeginAiGroundMovement(world, navigator, angle);
                 }),
          "AI ground movement refused its route link, room or probe");
}

void BeginLiveAiMovementTowardPoint(VS::Battle::Ai::FrameContext& frame,
                                    VS::Battle::Ai::ActorAiState* view,
                                    int kind) {
  Require(Update(frame, State(view),
                 [kind](auto& world, auto& navigator) {
                   return BeginAiMovementTowardPoint(world, navigator, kind);
                 }),
          "AI point movement refused its locomotion mode");
}

void DispatchLiveAiLocomotionMode(VS::Battle::Ai::FrameContext& frame,
                                  void* view, int kind, int angle) {
  Require(Update(frame, State(view),
                 [kind, angle](auto& world, auto& navigator) {
                   return DispatchAiLocomotionMode(world, navigator, kind,
                                                   angle);
                 }),
          "AI locomotion dispatch has an invalid mode or request");
}

void ResolveLiveDirectionalMovement(VS::Battle::Ai::FrameContext& frame,
                                    VS::Battle::Ai::ActorAiState* view,
                                    int angle, int mode) {
  Require(Update(frame, State(view),
                 [angle, mode](auto& world, auto& navigator) {
                   return ResolveDirectionalMovement(world, navigator, angle,
                                                     mode);
                 }),
          "AI directional movement refused its mode, probe or descent");
}
}  // namespace VS::Battle::Ai
