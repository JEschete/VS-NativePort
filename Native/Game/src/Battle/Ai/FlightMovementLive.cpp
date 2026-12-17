// Hand-maintained (tools/port/owned.csv).
// Live binding for the flight movement (FlightMovement.cpp).
#include "Battle/Ai/FlightMovementLive.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <utility>
#include <vector>

#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/Movement.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActorCleanupLive.hpp"
#include "Battle/Ai/ActorCommandsLive.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/AiViews.hpp"
#include "Battle/Ai/CurrentTerrain.hpp"
#include "Battle/Ai/FlightMovement.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/GroundNavigationLive.hpp"
#include "Battle/Ai/LiveRequire.hpp"
#include "Battle/Ai/RadialMovementLive.hpp"
#include "Battle/Damage.hpp"
#include "Core/Diagnostics.hpp"
#include "Legacy/Psx.hpp"

namespace VS::Battle::Ai {
namespace {
using AiState = VS::Battle::Ai::ActorAiState;

static_assert(kNavigationDirections == kFlightDirectionCount);
static_assert(sizeof(FrameContext::blocker_actor) == kFlightDirectionCount);
// The approach target (0xE5) lies in the state's reserved bytes, which the
// target approach view names.
constexpr std::size_t kActorIdOffset = 0x88;
constexpr std::size_t kApproachTargetOffset = 0xE5;
static_assert(offsetof(VS::Battle::Ai::TargetApproachView, target_id) ==
              offsetof(AiState, actor_id) + kApproachTargetOffset -
                  kActorIdOffset);

FlightMover Load(const AiState& state, std::optional<bool> flies,
                 const VS::Battle::ActorStats* stats) {
  const auto& approach =
      *reinterpret_cast<const VS::Battle::Ai::TargetApproachView*>(&state);
  return {.close_approach = static_cast<std::uint8_t>(state.close_approach),
          .movement_disabled = state.ground_moves_disabled,
          .tile = state.tile.word,
          .previous_tile = static_cast<std::uint32_t>(state.previous_tile),
          .x = state.position.vx,
          .y = state.position.vy,
          .z = state.position.vz,
          .flies = flies,
          .actor_id = state.actor_id,
          .radius = state.radius,
          .max_range = stats != nullptr
                           ? std::max(stats->walk_speed, stats->run_speed)
                           : state.max_range,
          .body_height = state.body_height,
          .ground_clearance = state.ground_clearance,
          .flight_height = state.flight_height,
          .approach_target = approach.target_id,
          .movement_flags = state.movement_flags,
          .destination = state.destination.word,
          .move_x = state.move_x,
          .move_z = state.move_z,
          .move_y = state.move_y,
          .heading = state.heading,
          .stall_counter = state.stall_counter};
}

// Flight movement writes only these fields; the rest are read.
void Store(const FlightMover& mover, AiState& state) {
  state.ground_moves_disabled = mover.movement_disabled;
  state.move_x = mover.move_x;
  state.move_z = mover.move_z;
  state.move_y = mover.move_y;
  state.stall_counter = mover.stall_counter;
}

// The room's AI frame, the battle actors, the moving platforms and the
// actor's movement code. Each call taking the mover stores it into the AI
// state first and reloads it after.
class LiveFlightWorld final : public LiveFrameWorld<FlightMovementWorld> {
 public:
  LiveFlightWorld(FrameContext& frame, AiState& state)
      : LiveFrameWorld(frame),
        state_(state),
        binding_(frame, &state),
        actor_id_(binding_.SourceForCapture().actor_id) {}

  [[nodiscard]] AiState& StateForMutation() const {
    return binding_.RequireCurrent();
  }

  [[nodiscard]] FlightMover CaptureMover() const {
    return Load(binding_.SourceForCapture(), binding_.CaptureFlightFlag(),
                binding_.DirectStatsForCapture());
  }

  [[nodiscard]] NavigationDirectionCodes DirectionCodes() const override {
    return LiveDirectionCodes(Frame());
  }
  [[nodiscard]] FlightDirectionCache DirectionCache() const override {
    const auto& frame = Frame();
    FlightDirectionCache cache{.fly_tested = frame.walk_valid,
                               .fly_open = frame.walk_passable,
                               .obstruction_tested = frame.blocker_valid};
    std::copy(std::begin(frame.blocker_actor), std::end(frame.blocker_actor),
              cache.obstruction.begin());
    return cache;
  }
  void SetDirectionCache(const FlightDirectionCache& cache) override {
    auto& frame = Frame();
    frame.walk_valid = cache.fly_tested;
    frame.walk_passable = cache.fly_open;
    frame.blocker_valid = cache.obstruction_tested;
    std::copy(cache.obstruction.begin(), cache.obstruction.end(),
              std::begin(frame.blocker_actor));
  }
  [[nodiscard]] std::vector<Field::PlatformContact> PlatformPositions()
      const override {
    return Field::CollectMovingPlatformPositions(
        Frame().PlatformInputs().View());
  }
  void RewindActors() override { cursor_ = 0; }
  [[nodiscard]] std::optional<int> NextActor() override {
    const auto ids = Frame().RosterInputs().order.Ids();
    if (cursor_ >= ids.size()) return std::nullopt;
    return ids[cursor_++];
  }
  [[nodiscard]] std::optional<FlightObstacle> Obstacle(
      int actor_id) const override {
    if (actor_id < 0 || std::cmp_greater_equal(actor_id, kFrameActorSlots)) {
      return std::nullopt;
    }
    const auto* other = Frame().ActorInputs(static_cast<std::size_t>(actor_id));
    if (other == nullptr) return std::nullopt;
    FlightObstacle obstacle{.actor_id = other->actor_id,
                            .radius = other->radius,
                            .max_range = other->max_range,
                            .body_height = other->body_height,
                            .position = std::nullopt};
    if (other->actor_id == 0 || other->actor_id == actor_id_) {
      return obstacle;
    }
    if (const auto* model =
            Frame().AiModel(static_cast<std::size_t>(actor_id))) {
      const auto& position = model->placement.position;
      obstacle.position =
          FlightPoint{.x = position.x, .y = position.y, .z = position.z};
    }
    return obstacle;
  }
  [[nodiscard]] std::optional<FlightRoom> Room() const override {
    const auto& room = Frame().room;
    if (!room) return std::nullopt;
    return FlightRoom{.bounds = room->bounds, .ceiling = room->flight_ceiling};
  }
  [[nodiscard]] std::optional<std::uint16_t> TileFlags(int x,
                                                       int z) const override {
    const auto& frame = Frame();
    if (!frame.tileFlags || x < 0 || z < 0 || x >= kNavigationGridSide ||
        z >= kNavigationGridSide) {
      return std::nullopt;
    }
    return frame.TileFlagsAt(x, z);
  }
  [[nodiscard]] Field::TerrainGrid Terrain() const override {
    return CurrentTerrain(Frame());
  }
  [[nodiscard]] std::optional<FlightTargetRecord> TargetRecord(
      int actor_id) const override {
    if (actor_id < 0 ||
        static_cast<std::size_t>(actor_id) >= Frame().models.size()) {
      return std::nullopt;
    }
    const auto* record = Frame().Model(actor_id);
    if (record == nullptr) return std::nullopt;
    return FlightTargetRecord{.y = record->position.y,
                              .tile_x = record->current_tile.x,
                              .tile_z = record->current_tile.z,
                              .collision_height = record->collision_height};
  }
  [[nodiscard]] std::optional<FlightStep> SelectVerticalStep(
      FlightMover& mover) override {
    int step = 0;
    int intent = 0;
    int selected = 0;
    Run(mover, [&] {
      selected = SelectLiveActorVerticalMovementStep(&state_, &step, &intent);
    });
    if (selected == 0) return std::nullopt;
    return FlightStep{.step = step, .intent = intent};
  }
  [[nodiscard]] int ResolveDirectionalMovement(FlightMover& mover, int angle,
                                               int mode) override {
    Run(mover,
        [&] { ResolveLiveDirectionalMovement(Frame(), &state_, angle, mode); });
    return Frame().movementResult;
  }
  [[nodiscard]] int DestinationOccupancy(FlightMover& mover,
                                         std::uint32_t tile) override {
    int occupancy = 0;
    Run(mover, [&] {
      occupancy = LiveDestinationOccupancy(
          Frame(), reinterpret_cast<VS::Battle::Ai::MoveTargetView*>(&state_),
          tile);
    });
    return occupancy;
  }
  void IssueCommand(FlightMover& mover, int intent) override {
    Run(mover, [&] { IssueLiveActorCommand(Frame(), &state_, intent); });
  }
  void Recover(FlightMover& mover) override {
    Run(mover, [&] { RecoverLiveMovement(Frame(), &state_); });
  }
  void ReleaseReservations(FlightMover& mover) override {
    Run(mover, [&] { ReleaseLiveActorAiReservations(Frame(), &state_); });
  }
  void BeginTerrainMovement(FlightMover& mover) override {
    Run(mover, [&] { BeginLiveAiTerrainMovement(Frame(), &state_); });
  }
  void BeginAlternateTerrainMovement(FlightMover& mover) override {
    Run(mover, [&] { BeginLiveAiAlternateTerrainMovement(Frame(), &state_); });
  }
  void MoveTowardDestinationTile(FlightMover& mover, int angle) override {
    Run(mover,
        [&] { MoveLiveActorTowardDestinationTile(Frame(), &state_, angle); });
  }
  void BeginGroundMovement(FlightMover& mover, int angle) override {
    Run(mover, [&] { BeginLiveAiGroundMovement(Frame(), &state_, angle); });
  }

 private:
  template <typename Call>
  void Run(FlightMover& mover, Call&& call) {
    Store(mover, StateForMutation());
    call();
    const auto& state = StateForMutation();
    mover = Load(state, binding_.CaptureFlightFlag(),
                 binding_.DirectStatsForCapture());
    actor_id_ = mover.actor_id;
  }

  AiState& state_;
  FrameActorBinding binding_;
  std::uint8_t actor_id_;
  std::size_t cursor_ = 0;
};

AiState& RequireState(AiState* state) {
  Require(state != nullptr, "AI flight movement requires an AI state");
  return *state;
}

// Runs a typed routine over the state's mover and stores it back.
template <typename Routine>
auto Update(FrameContext& frame, AiState& state, Routine routine) {
  LiveFlightWorld world(frame, state);
  static_cast<void>(world.StateForMutation());
  auto mover = world.CaptureMover();
  const auto result = routine(world, mover);
  Store(mover, world.StateForMutation());
  return result;
}
}  // namespace

int IsLiveFlightDirectionObstructed(VS::Battle::Ai::FrameContext& frame,
                                    VS::Battle::Ai::ActorAiState* state,
                                    int direction, int ahead) {
  auto& live = RequireState(state);
  LiveFlightWorld world(frame, live);
  const auto answer = FlightDirectionObstruction(world, world.CaptureMover(),
                                                 direction, ahead != 0);
  Require(answer.has_value(),
          "AI flight obstruction refused its direction or actors");
  return *answer;
}

int CanLiveActorFlyInDirection(VS::Battle::Ai::FrameContext& frame,
                               VS::Battle::Ai::ActorAiState* state,
                               int direction) {
  auto& live = RequireState(state);
  LiveFlightWorld world(frame, live);
  const auto open = CanFlyInDirection(world, world.CaptureMover(), direction);
  Require(open.has_value(), "AI flight test refused its direction or room");
  return *open ? 1 : 0;
}

int UpdateLiveFlightGroundTransition(VS::Battle::Ai::FrameContext& frame,
                                     VS::Battle::Ai::ActorAiState* state,
                                     int angle, int mode) {
  const auto changed = Update(
      frame, RequireState(state),
      [&](FlightMovementWorld& world, FlightMover& mover) {
        return UpdateFlightGroundTransition(world, mover, angle, mode != 0);
      });
  Require(changed.has_value(),
          "AI flight transition refused its room, terrain or model");
  return *changed ? 1 : 0;
}

void UpdateLiveFlightMovement(VS::Battle::Ai::FrameContext& frame,
                              VS::Battle::Ai::ActorAiState* state, int angle) {
  const bool done = Update(frame, RequireState(state),
                           [&](FlightMovementWorld& world, FlightMover& mover) {
                             return UpdateFlightMovement(world, mover, angle);
                           });
  Require(done, "AI flight movement refused its room, actors or model");
}

void UpdateLiveFlightDirectionalMovement(VS::Battle::Ai::FrameContext& frame,
                                         VS::Battle::Ai::ActorAiState* state,
                                         int angle) {
  const bool done =
      Update(frame, RequireState(state),
             [&](FlightMovementWorld& world, FlightMover& mover) {
               return UpdateFlightDirectionalMovement(world, mover, angle);
             });
  Require(done, "AI flight movement refused its room, actors or model");
}
}  // namespace VS::Battle::Ai
