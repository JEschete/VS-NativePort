#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <vector>

#include "Actors/ActorInstances.hpp"
#include "Actors/MotionRequests.hpp"
#include "Actors/SkeletonLive.hpp"
#include "Battle/Action.hpp"
#include "Battle/Ai/AiState.hpp"
#include "Battle/Ai/AreaRoute.hpp"
#include "Battle/Ai/DecisionPrimitives.hpp"
#include "Battle/Ai/Engagement.hpp"
#include "Battle/Ai/FrameUpdate.hpp"
#include "Battle/Ai/MovementBehavior.hpp"
#include "Battle/Ai/NavigationPrimitives.hpp"
#include "Battle/Ai/NavigationPrimitivesLive.hpp"
#include "Battle/Ai/PlanningPrimitives.hpp"
#include "Battle/Ai/Waypoints.hpp"
#include "Core/Math/Distance.hpp"
#include "Field/PlatformPlacement.hpp"
#include "Field/TerrainHeight.hpp"

namespace VS::Battle {
struct Actor;
struct ActorStats;
}  // namespace VS::Battle

namespace VS::Battle::Ai {
struct ActorAiState;
struct ArenaOrbitState;
struct FrameContext;
struct ModelStatePrefix;
struct RoomAiState;
struct PerceptionUpdateView;
struct AiCreationView;
class SceneStateStore;
class RoomAiRuntime;
class ActorStateStore;
}  // namespace VS::Battle::Ai

// Query work is passed through the native calls and relocated callbacks.
// The live room retains continuation values, never a published query context.
namespace VS::Battle::Ai {
struct FrameRoomInputs {
  RoomTileBounds bounds{};
  std::int32_t flight_ceiling = 0;
  std::uint8_t contact_mask = 0;
  std::uint16_t readiness_level = 0;
  std::uint8_t default_action_delay = 0;
  std::array<Actors::SpawnedActor, kRoomAiStateSpecialActorsCount>
      special_actors{};
  EngagementRoster engagement{};
};

[[nodiscard]] std::optional<FrameRoomInputs> CaptureFrameRoomInputs(
    const RoomAiState* source);

struct FrameModelInputs {
  Actors::MotionVector position{};
  Actors::PackedTile current_tile{};
  Actors::PackedTile previous_tile{};
  std::uint8_t movement_mode = 0;
  std::uint8_t locomotion_state = 0;
  std::uint8_t support_layer = 0;
  std::int16_t grounded_x = 0;
  std::int16_t grounded_z = 0;
  std::int16_t facing = 0;
  std::uint16_t look_yaw = 0;
  std::uint16_t occupancy_radius = 0;
  std::uint16_t occupancy_height = 0;
  std::uint16_t collision_height = 0;
};

using FrameModelSlot = std::optional<FrameModelInputs>;
using FrameModels = std::array<FrameModelSlot, Actors::kActorTableSlots>;

[[nodiscard]] FrameModelSlot CaptureFrameModelInputs(
    const Actors::ActorRecord* source);
[[nodiscard]] FrameModels CaptureLiveFrameModelInputs();

struct FrameGimmickInputs {
  std::uint8_t tile_x = 0;
  std::uint8_t tile_z = 0;
  // GimmickObjectInfo::object_id.
  std::uint8_t kind = 0;
};

using FrameGimmickSlot = std::optional<FrameGimmickInputs>;
using FrameGimmicks = std::array<FrameGimmickSlot, kCandidateTargetSlots>;

// nullopt when a present gimmick record is unreadable.
[[nodiscard]] std::optional<FrameGimmicks> CaptureLiveFrameGimmickInputs();
// Battle position requires only a ModelInstance, independently of slot models.
[[nodiscard]] std::optional<Core::Math::Position3>
CaptureLivePlayerBattlePosition();

struct FrameActorInputs {
  std::uint8_t actor_id = 0;
  Actors::MotionVector next_position{};
  std::uint16_t radius = 0;
  std::uint16_t collision_radius = 0;
  std::uint32_t max_range = 0;
  std::int16_t body_height = 0;
  std::int16_t point_height = 0;
  std::array<std::uint32_t, kFrameActorSlots> distances_squared{};
};

using FrameActorSlot = std::optional<FrameActorInputs>;
using FrameActors = std::array<FrameActorSlot, kFrameActorSlots>;

[[nodiscard]] FrameActorSlot CaptureFrameActorInputs(
    const ActorAiState* source);

struct FrameAiModelInputs {
  FrameModelInputs placement{};
  bool flies = false;
  bool running = false;
  bool forces_perception = false;
};

struct FrameAiFacingInputs {
  bool flies = false;
  std::int16_t facing = 0;
  std::uint16_t look_yaw = 0;
};

using FrameAiModelSlot = std::optional<FrameAiModelInputs>;
using FrameAiModelCapture = std::expected<FrameAiModelSlot, std::string>;

struct FrameActorGeometryInputs {
  FrameAiModelCapture model;
  std::optional<Actors::MotionVector> position;
  std::optional<std::uint32_t> tile;
};

using FrameGeometries = std::array<FrameActorGeometryInputs, kFrameActorSlots>;

// An engaged expected_body, including nullptr, validates an owned AI model.
// A caller-managed AI model must name a complete ActorRecord.
// Named position/tile links remain independent and must be valid during
// capture.
[[nodiscard]] FrameActorGeometryInputs CaptureFrameActorGeometryInputs(
    const ActorAiState* source,
    std::optional<const Actors::ActorRecord*> expected_body = std::nullopt);

struct FrameRosterInputs {
  ActorRoster order;
  // Maps roster slots to actor-table IDs.
  std::array<std::int16_t, kFrameActorSlots> actor_ids{};
  std::array<std::uint8_t, kFrameActorSlots> command_states{};
  std::array<std::uint8_t, kFrameActorSlots> command_flags{};
  // Target inputs are indexed by actor-table ID, not roster order.
  std::array<std::optional<std::uint8_t>, kFrameActorSlots> enemy_classes{};
  struct TargetAi {
    // Classification of each peer as recorded by this target's AI state.
    std::array<std::uint8_t, kFrameActorSlots> classifications{};
    std::uint8_t is_dead = 0;
    std::uint8_t resource_status_restricted = 0;
    std::uint8_t low_mp = 0;
    std::uint8_t low_hp = 0;
    std::uint8_t max_spell_cost = 0;
    std::int16_t point_height = 0;
  };
  std::array<std::optional<TargetAi>, kFrameActorSlots> target_ai{};
  std::array<std::optional<ActorCondition>, kFrameActorSlots>
      target_conditions{};
  struct ActionUsability {
    std::vector<std::array<std::uint16_t, kLimbActionColumns>> slot_actions =
        std::vector<std::array<std::uint16_t, kLimbActionColumns>>(
            kLimbActionRows);
    std::vector<std::vector<std::uint16_t>> dynamic_slot_actions =
        std::vector<std::vector<std::uint16_t>>(kLimbActionRows);
    bool has_dynamic_slots = false;
    std::vector<std::int32_t> limb_hp =
        std::vector<std::int32_t>(kLimbActionRows);
    ActorResources resources{};
  };
  std::array<std::optional<ActionUsability>, kFrameActorSlots>
      target_action_usability{};
  std::array<std::optional<std::vector<std::int32_t>>, kFrameActorSlots>
      target_limb_max_hp{};
};

struct FrameRosterSnapshot {
  FrameRosterInputs inputs;
  Actors::ActorBindings bindings{};
};

// Planning simulation uses Actor::stats, independently of actor components,
// and the pose the actor held at capture.
struct FramePlanningActor {
  Actors::ActorInstanceBinding binding{};
  std::uint8_t actor_id = 0;
  Actors::SkeletonSnapshot skeleton;
};

struct FramePlanningActors {
  std::array<FramePlanningActor, kFrameActorSlots> entries{};
  std::size_t count = 0;
};

using FramePlanningCapture = std::expected<FramePlanningActors, std::string>;

[[nodiscard]] FramePlanningCapture CaptureLiveFramePlanningActors();
[[nodiscard]] VS::Battle::Actor* ResolveLiveFramePlanningActor(
    const FramePlanningActor& actor);
[[nodiscard]] VS::Battle::Actor* ResolveLiveFramePlanningActor(
    const FrameContext& frame, unsigned actor_id);
// The captured skeleton of the actor ResolveLiveFramePlanningActor resolves.
[[nodiscard]] const Actors::SkeletonSnapshot* ResolveLiveFramePlanningSkeleton(
    const FrameContext& frame, unsigned actor_id);

// A frame stores list membership as IDs, never the room's live state pointers.
struct FrameEngagedActorLink {
  enum class Kind : std::uint8_t { kNull, kActor, kUnmapped };
  Kind kind = Kind::kNull;
  std::uint8_t actor_id = 0;
};

struct FrameEngagedListInputs {
  FrameEngagedActorLink head{};
  FrameEngagedActorLink tail{};
  std::array<FrameEngagedActorLink, kFrameActorSlots> next{};
};

using FrameRosterCapture = std::expected<FrameRosterSnapshot, std::string>;
// Bound AI must belong to the supplied store and retain its captured
// generation. Unbound frame entries are explicit caller-managed query records.
[[nodiscard]] FrameRosterCapture CaptureLiveFrameRoster(
    const FrameContext& frame, const ActorStateStore& states);
// Keeps explicit unbound records, but clears entries whose native owner
// retired.
void CaptureLiveFrameActorBindings(FrameContext& frame,
                                   const ActorStateStore& states);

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

// One AI operation's captured inputs. Each capture starts absent (nullopt or a
// not-captured error), so consumers refuse it instead of reading it as empty.
struct FrameContext : FrameWork {
  VS::Battle::Ai::ActorAiState* actors[kFrameActorSlots]{};
  std::array<std::optional<Actors::ActorAiBinding>, kFrameActorSlots>
      actor_bindings{};
  std::optional<FrameRoomInputs> room;
  std::int32_t frame_tick_budget = 0;
  std::int32_t second_perception_target = 0;
  std::int32_t candidate_engaged_this_update = 0;
  std::optional<Field::TerrainCells> heightMap;
  std::optional<Field::TerrainCells> tileFlags;
  std::optional<std::vector<std::uint8_t>> terrainRegions;
  std::optional<std::array<RouteGateEnd, kRouteGateEndCount>> route_gate_ends;
  std::optional<std::array<AreaRouteEndpoints, kRouteWordCount>> area_routes;
  std::optional<RoomPatrolRoutes> patrol_routes;
  std::optional<std::array<std::uint16_t, kRoomWaypointCount>> waypoints;
  std::array<std::uint8_t, kAreaRouteStepDirections> route_step_directions{};
  std::optional<FrameEngagedListInputs> engaged_list;
  std::optional<FrameGimmicks> gimmicks;
  std::expected<Field::MovingPlatformQueryInputs, std::string> moving_platforms{
      std::unexpect, "moving platforms were not captured"};
  FrameModels models{};
  std::optional<Core::Math::Position3> player_battle_position;
  FramePlanningCapture planning_actors{std::unexpect,
                                       "planning actors were not captured"};
  // The queue inputs planning previews read; an engaged nullopt is a battle
  // without an action state, which previews refuse as the live state does.
  std::expected<std::optional<Battle::ActionQueueInputs>, std::string>
      action_queue{std::unexpect, "action queue was not captured"};
  // The orbiting boss's arena state; an engaged nullptr is a room without one.
  std::optional<ArenaOrbitState*> arena_orbit;
  // The scene owner must outlive the frame.
  const SceneStateStore* arena_source = nullptr;
  std::uint64_t arena_generation = 0;
  FrameActors actor_inputs{};
  FrameGeometries actor_geometry{};
  FrameRosterCapture roster{std::unexpect, "roster was not captured"};
  std::uint32_t roomBounds = 0;
  std::uint8_t directions[kNavigationDirections]{};
  // The room owner must outlive the frame.
  const RoomAiRuntime* room_source = nullptr;
  std::uint64_t room_generation = 0;

  [[nodiscard]] bool RoomBindingIsCurrent() const;
  [[nodiscard]] RoomAiState* RoomForMutation() const;
  // The captured arena while its room is current and still owns it.
  [[nodiscard]] ArenaOrbitState* ArenaForMutation() const;
  [[nodiscard]] ActorAiState* Actor(std::size_t slot) const;
  [[nodiscard]] const FrameActorInputs* ActorInputs(std::size_t slot) const;
  [[nodiscard]] const FrameAiModelInputs* AiModel(std::size_t slot) const;
  [[nodiscard]] const Actors::MotionVector* PositionLink(
      std::size_t slot) const;
  [[nodiscard]] const std::uint32_t* TileLink(std::size_t slot) const;
  [[nodiscard]] const FrameModelInputs* Model(int slot) const;
  [[nodiscard]] const FrameRosterInputs& RosterInputs() const;
  [[nodiscard]] std::uint16_t TileFlagsAt(int x, int z) const;
  [[nodiscard]] const Field::MovingPlatformQueryInputs& PlatformInputs() const;

 private:
  friend class FrameBattleActorBinding;
  [[nodiscard]] const FrameRosterSnapshot& Roster() const;
  [[nodiscard]] const FrameActorGeometryInputs& Geometry(
      std::size_t slot) const;
};

// Retains a roster source even if a producer refreshes the frame. Native
// actor/stats ownership is checked before use; caller-managed sources must
// remain alive until return.
class FrameBattleActorBinding {
 public:
  FrameBattleActorBinding(const FrameContext& frame, std::size_t slot);
  [[nodiscard]] VS::Battle::Actor* Get() const;
  [[nodiscard]] VS::Battle::Actor& RequireCurrent() const;

 private:
  Actors::ActorInstanceBinding source_;
  const RoomAiRuntime* room_source_;
  std::uint64_t room_generation_;
  std::size_t slot_;
};

// Checks the source named at entry, not a later occupant of its AI slot.
// Caller-managed sources must remain alive until the operation returns.
class FrameActorBinding {
 public:
  explicit FrameActorBinding(ActorAiState* source);
  FrameActorBinding(const FrameContext& frame, ActorAiState* source);
  [[nodiscard]] ActorAiState* Get() const;
  [[nodiscard]] ActorAiState& RequireCurrent() const;
  // Read-only capture validates the source without requiring a mutable room.
  [[nodiscard]] const ActorAiState& SourceForCapture() const;
  // Flag-only callers can supply just the twelve-byte model prefix.
  [[nodiscard]] std::optional<bool> CaptureFlightFlag() const;
  // Facing needs a ModelInstance; model capture/mutation need an ActorRecord.
  [[nodiscard]] std::optional<FrameAiFacingInputs> CaptureFacing() const;
  [[nodiscard]] FrameAiModelCapture CaptureModel() const;
  [[nodiscard]] std::optional<Actors::MotionVector> CapturePositionLink() const;
  [[nodiscard]] std::optional<std::uint32_t> CaptureTileLink() const;
  [[nodiscard]] const VS::Battle::ActorStats* DirectStatsForCapture() const;
  [[nodiscard]] const VS::Battle::Actor* BattleActorForCapture() const;
  [[nodiscard]] Actors::ActorRecord* ModelForMutation() const;
  [[nodiscard]] VS::Battle::Actor* BattleActorForMutation() const;

 private:
  FrameActorBinding(const FrameContext* frame, ActorAiState* source);
  [[nodiscard]] ActorAiState* ResolveSource() const;
  [[nodiscard]] std::optional<const Actors::ActorRecord*> ExpectedBody() const;
  [[nodiscard]] const ModelStatePrefix* ModelForCapture() const;

  const RoomAiRuntime* room_source_;
  std::uint64_t room_generation_;
  ActorAiState* source_;
  ActorAiState* owner_source_;
  std::optional<Actors::ActorAiBinding> owner_;
  std::optional<NavigationOverrideBinding> override_;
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

// The frame-owned blocked-direction byte; temporary edits never touch the
// imported room payload. Refuses coordinates outside the room or its payload.
[[nodiscard]] std::uint8_t* FindTerrainRegionCell(FrameContext& frame,
                                                  int tile_x, int tile_z);
[[nodiscard]] const std::uint8_t* FindTerrainRegionCell(
    const FrameContext& frame, int tile_x, int tile_z);

// Captures actor bindings and owned room/navigation inputs; returns packed
// bounds. An auxiliary section shorter than the region header is refused.
int CacheLiveActorAiWorkingState(FrameContext& frame,
                                 const ActorStateStore& states);
// Captures bindings without restarting the movement random stream.
int CaptureLiveActorAiQueryInputs(FrameContext& frame,
                                  const ActorStateStore& states);
void CaptureFrameRoomBinding(FrameContext& frame, const RoomAiRuntime& room);
// Captures the owner's room, maps and navigation tables; returns packed bounds.
int CaptureFrameRoomNavigationInputs(FrameContext& frame,
                                     const RoomAiRuntime& room);
void CaptureFrameArenaInputs(FrameContext& frame, const SceneStateStore& scene);
// Refreshes only the flags changed by a live reservation producer.
void RefreshFrameTileFlags(FrameContext& frame, const RoomAiRuntime& room);
// Refreshes room values after a checked live producer, not terrain or work.
void RefreshLiveFrameRoomInputs(FrameContext& frame);
// Refreshes the roster's per-actor AI flags after perception changed them,
// keeping its order, bindings and actor conditions.
void RefreshLiveFrameTargetAi(FrameContext& frame,
                              const ActorStateStore& states);
// Refreshes one captured actor after a producer, without rebinding its owner.
void RefreshLiveFrameActorInputs(FrameContext& frame, std::size_t slot);
void RestoreLiveMovementRandomState(std::uint32_t state);
// Runs the frame's AI stages; a frame with a room map but no room state or
// linked actor list aborts with a diagnostic.
void RunLiveActorAiUpdateStages();
void TickLiveActorDecisionTimers(VS::Battle::Ai::PerceptionUpdateView* view);
void InitializeLiveActorLocomotionMode(VS::Battle::Ai::AiCreationView* view);
void SetActorAiVerticalMovementSteps(ActorAiState& state,
                                     std::int64_t walk_step,
                                     std::int64_t run_step);
// An invalid actor ID aborts; an identity without owned AI is left alone.
void SetLiveActorVerticalMovementSteps(int actor_id, std::int64_t walk_step,
                                       std::int64_t run_step);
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
