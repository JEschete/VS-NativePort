// Hand-maintained (tools/port/owned.csv).
// Live binding for the actor cleanup (ActorCleanup.cpp).
#include "Battle/Ai/ActorCleanupLive.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>

#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/ActorStateStore.hpp"
#include "Battle/Ai/AiViews.hpp"
#include "Battle/Ai/DecisionPrimitivesLive.hpp"
#include "Battle/Ai/EngagementLive.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/GroundNavigationLive.hpp"
#include "Battle/Ai/LiveRequire.hpp"
#include "Battle/Ai/Navigation.hpp"
#include "Battle/Ai/NavigationPrimitivesLive.hpp"
#include "Battle/Ai/OrbitingBoss.hpp"
#include "Battle/Ai/Perception.hpp"
#include "Battle/Ai/RoomAiMap.hpp"
#include "Battle/Ai/SceneStateStore.hpp"
#include "Battle/Damage.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/RandomLive.hpp"

namespace VS::Battle::Ai {
namespace {
static_assert(std::size(VS::Battle::Ai::actorAiStates) == kCleanupActorSlots);
static_assert(std::size(VS::Battle::actors) >= kCleanupActorSlots);
static_assert(std::size(VS::Actors::actorRecords) >= kCleanupActorSlots);
static_assert(std::extent_v<decltype(FrameContext::actors)> ==
              kCleanupActorSlots);
static_assert(
    std::extent_v<
        std::remove_pointer_t<decltype(VS::Battle::Ai::tileFlagMap)>> ==
    kTileFlagGridSide);
static_assert(
    std::tuple_size_v<decltype(VS::Battle::Ai::RoomAiState::special_actors)> ==
    kRoomSpecialActorSlots);
static_assert(
    std::tuple_size_v<decltype(VS::Battle::Ai::ActorAiState::relations)> ==
    kCleanupActorSlots);
static_assert(sizeof(VS::Battle::Ai::RelationWord) == sizeof(std::uint32_t));
static_assert(sizeof(VS::Battle::Ai::TilePosition) == sizeof(std::uint32_t));
// Room bytes 0-3 hold the reservable tile range; byte 0x0E the room flags.
constexpr std::size_t kRoomMinTileZOffset = 0x03;
constexpr std::size_t kRoomFlagsOffset = 0x0E;
constexpr std::size_t kRoomEngagedCountOffset = 0x12;
static_assert(offsetof(VS::Battle::Ai::RoomAiState, max_tile_x) == 0);
static_assert(offsetof(VS::Battle::Ai::RoomAiState, max_tile_z) == 1);
static_assert(offsetof(VS::Battle::Ai::RoomAiState, min_tile_x) == 2);
static_assert(offsetof(VS::Battle::Ai::RoomAiState, min_tile_z) ==
              kRoomMinTileZOffset);
static_assert(offsetof(VS::Battle::Ai::RoomAiState, reserved_e_prefix) ==
              kRoomFlagsOffset);
static_assert(offsetof(VS::Battle::Ai::RoomAiState, engaged_count) ==
              kRoomEngagedCountOffset);
// The views callers hold alias the actor AI state.
static_assert(offsetof(VS::Battle::Ai::PerceptionUpdateView, alerted) ==
              offsetof(VS::Battle::Ai::ActorAiState, opaque18));
static_assert(offsetof(VS::Battle::Ai::ReactionView, relations) ==
              offsetof(VS::Battle::Ai::ActorAiState, relations));
// The original allocates a 0x20-byte orbit state.
constexpr std::size_t kOrbitStateBytes = 0x20;
static_assert(sizeof(VS::Battle::Ai::ArenaOrbitState) == kOrbitStateBytes);

constexpr auto kGridSide = static_cast<std::size_t>(kTileFlagGridSide);
constexpr std::size_t kTileFlagCells = kGridSide * kGridSide;
constexpr unsigned kLayerBits = 4;
constexpr unsigned kLocomotionShift = 3;

std::span<std::uint16_t> LiveTileFlags() {
  if (VS::Battle::Ai::tileFlagMap == nullptr) return {};
  return {&VS::Battle::Ai::tileFlagMap[0][0], kTileFlagCells};
}

VS::Battle::Actor* ActorOf(BattleActorHandle actor) {
  auto* live = Actors::ResolveLiveActorInstance(actor);
  Require(live != nullptr,
          "AI teardown command flags require a current actor identity");
  return live;
}

ReservationState LoadReservations(const VS::Battle::Ai::ActorAiState& state) {
  return {.navigation_reset = state.on_moving_platform,
          .next_tile = state.next_tile.word,
          .holds_route_gate = state.route_gate != 0};
}

CleanupRoom LoadRoom(const VS::Battle::Ai::RoomAiState& room) {
  CleanupRoom loaded{.max_x = room.max_tile_x,
                     .max_z = room.max_tile_z,
                     .min_x = room.min_tile_x,
                     .min_z = room.min_tile_z,
                     .flags = room.reserved_e_prefix[0],
                     .engaged_mask = EngagedMask(room),
                     .engaged_count = room.engaged_count,
                     .special_actors = room.special_actors};
  return loaded;
}

CleanupRoom LoadRoom(const FrameRoomInputs& room) {
  return {.max_x = room.bounds.max_x,
          .max_z = room.bounds.max_z,
          .min_x = room.bounds.min_x,
          .min_z = room.bounds.min_z,
          .flags = room.contact_mask,
          .engaged_mask = room.engagement.engaged_mask,
          .engaged_count = room.engagement.engaged_count,
          .special_actors = room.special_actors};
}

bool MatchesCapturedRoom(const CleanupRoom& live,
                         const FrameRoomInputs& captured) {
  return live.max_x == captured.bounds.max_x &&
         live.max_z == captured.bounds.max_z &&
         live.min_x == captured.bounds.min_x &&
         live.min_z == captured.bounds.min_z &&
         live.flags == captured.contact_mask &&
         live.engaged_mask == captured.engagement.engaged_mask &&
         live.engaged_count == captured.engagement.engaged_count &&
         live.special_actors == captured.special_actors;
}

void StoreRoomFields(const CleanupRoom& room,
                     VS::Battle::Ai::RoomAiState& target) {
  target.reserved_e_prefix[0] = room.flags;
  StoreEngagedMask(target, room.engaged_mask);
  target.engaged_count = room.engaged_count;
  // Cleanup only ever empties a special actor slot.
  for (std::size_t slot = 0; slot < kRoomSpecialActorSlots; ++slot) {
    if (room.special_actors.at(slot) == kNoBattleActor) {
      target.special_actors[slot] = kNoBattleActor;
    }
  }
}

class LiveCleanupHost final : public ActorCleanupHost {
 public:
  explicit LiveCleanupHost(const RoomAiRuntime& room) : room_(room) {}
  LiveCleanupHost(const RoomAiRuntime& room, Actors::SpawnedActor owner,
                  int slot)
      : room_(room),
        owner_(owner),
        owner_slot_(slot),
        owner_state_(Actors::LiveActorAiState(owner)) {}
  LiveCleanupHost(const RoomAiRuntime& room, FrameContext& frame)
      : room_(room), frame_(&frame) {}
  LiveCleanupHost(const RoomAiRuntime& room, FrameContext& frame,
                  Actors::SpawnedActor owner, int slot)
      : room_(room),
        owner_(owner),
        owner_slot_(slot),
        owner_state_(Actors::LiveActorAiState(owner)),
        frame_(&frame) {}

  [[nodiscard]] bool HasTileFlagMap() const override {
    return VS::Battle::Ai::tileFlagMap != nullptr;
  }
  [[nodiscard]] std::span<std::uint16_t> TileFlags() override {
    return LiveTileFlags();
  }
  [[nodiscard]] bool HasAiState(int actor_id) const override {
    return StateAt(actor_id) != nullptr;
  }
  [[nodiscard]] std::optional<ReservationState> Reservations(
      int actor_id) const override {
    const VS::Battle::Ai::ActorAiState* state = StateAt(actor_id);
    if (state == nullptr) return std::nullopt;
    return LoadReservations(*state);
  }
  void StoreReservations(int actor_id, const ReservationState& state) override {
    StateAt(actor_id)->on_moving_platform = state.navigation_reset;
  }
  [[nodiscard]] std::optional<CleanupRoom> Room() const override {
    if (frame_ != nullptr) {
      if (!frame_->room.has_value()) return std::nullopt;
      Require(frame_->RoomForMutation() != nullptr,
              "AI teardown lost its captured room");
      return LoadRoom(*frame_->room);
    }
    const auto* room = room_.PublishedState();
    if (room == nullptr) return std::nullopt;
    return LoadRoom(*room);
  }
  void StoreRoom(const CleanupRoom& room) override {
    if (frame_ != nullptr) {
      Require(frame_->room.has_value(),
              "AI teardown requires captured room inputs");
      auto* target = frame_->RoomForMutation();
      Require(target != nullptr,
              "AI teardown cannot publish to a retired room");
      const auto live = LoadRoom(*target);
      auto& captured = *frame_->room;
      Require(MatchesCapturedRoom(live, captured),
              "AI teardown conflicts with changed captured room inputs");
      StoreRoomFields(room, *target);
      captured.contact_mask = room.flags;
      captured.engagement.engaged_mask = room.engaged_mask;
      captured.engagement.engaged_count = room.engaged_count;
      captured.special_actors = room.special_actors;
      return;
    }
    auto* target = room_.PublishedState();
    Require(target != nullptr, "AI teardown requires its owned room");
    StoreRoomFields(room, *target);
  }
  [[nodiscard]] std::optional<int> LinkedActor(int actor_id) const override {
    const VS::Battle::Ai::ActorAiState* state = StateAt(actor_id);
    if (state == nullptr) return std::nullopt;
    return state->linked_actor;
  }
  void SetLinkedActor(int actor_id, int linked) override {
    StateAt(actor_id)->linked_actor = static_cast<signed char>(linked);
  }
  [[nodiscard]] std::optional<std::uint8_t> CommandOpcode(
      int actor_id) const override {
    const VS::Battle::Actor* actor = VS::Battle::actors[actor_id];
    if (actor == nullptr) return std::nullopt;
    return actor->command_opcode;
  }
  [[nodiscard]] std::optional<ModelMotion> RecordMotion(
      int actor_id) const override {
    const VS::Actors::ActorRecord* record =
        VS::Actors::actorRecords[static_cast<std::size_t>(actor_id)];
    if (record == nullptr) return std::nullopt;
    // Model byte 0x0A packs the movement mode (bits 0-2) and locomotion
    // state (bits 3-4); byte 0x0B starts with the reaction state.
    const VS::Actors::ModelInstance& model = record->instance;
    return ModelMotion{
        .movement = static_cast<std::uint8_t>(
            model.movement_mode | (model.locomotion_state << kLocomotionShift)),
        .reaction = model.reaction_state};
  }
  [[nodiscard]] std::optional<std::uint8_t> StateModelSupport(
      int actor_id) const override {
    const VS::Battle::Ai::ActorAiState* state = StateAt(actor_id);
    if (state == nullptr || state->model == nullptr) return std::nullopt;
    const VS::Actors::ModelInstance& model =
        reinterpret_cast<const VS::Actors::ActorRecord*>(state->model)
            ->instance;
    return static_cast<std::uint8_t>(model.support_layer |
                                     (model.placement_layer << kLayerBits));
  }
  [[nodiscard]] std::optional<PersistenceFields> Persistence(
      int actor_id) const override {
    const VS::Battle::Ai::ActorAiState* state = StateAt(actor_id);
    if (state == nullptr) return std::nullopt;
    return PersistenceFields{
        .uses_room_action_delay = state->temporary_ashley_alliance,
        .relation_to_ashley = std::bit_cast<std::uint32_t>(state->relations[0]),
        .behavior_mode = state->behavior_mode};
  }
  [[nodiscard]] std::uint32_t AttributeActorMask() const override {
    return static_cast<std::uint32_t>(VS::Battle::Ai::attributeActorMask);
  }
  void StoreAttributeActorMask(std::uint32_t mask) override {
    VS::Battle::Ai::attributeActorMask = static_cast<int>(mask);
  }
  [[nodiscard]] int BattleActorSlots() const override {
    return static_cast<int>(std::size(VS::Battle::actors));
  }
  [[nodiscard]] bool HasNavigationOverride(int actor_id) const override {
    return StateAt(actor_id)->native_pointer_18c != nullptr;
  }
  void StoreCommandFlags(BattleActorHandle actor, std::uint8_t flags) override {
    ActorOf(actor)->command_flags = flags;
  }
  void FreeNavigationOverride(int actor_id) override {
    VS::Battle::Ai::ActorAiState& state = *StateAt(actor_id);
    auto* route = static_cast<ActorAiState*>(state.native_pointer_18c);
    RetireLiveNavigationOverrideBinding(route);
    state.native_pointer_18c = nullptr;
  }
  void ClearContactOccupancy(int contact) override {
    ClearLiveAiContactOccupancy(contact);
  }
  void Disengage(int actor_id) override {
    if (frame_ != nullptr) {
      DisengageLiveActorInFrame(*frame_, StateAt(actor_id));
    } else {
      DisengageLiveActor(StateAt(actor_id));
    }
  }
  void ResetAwarenessIndicator(int actor_id) override {
    ResetLiveActorAwarenessIndicator(
        reinterpret_cast<VS::Battle::Ai::PlanEvaluationView*>(
            StateAt(actor_id)));
  }
  void UnlinkEngagedActor(int actor_id) override {
    if (frame_ != nullptr) {
      UnlinkLiveEngagedActorInFrame(*frame_, StateAt(actor_id));
      return;
    }
    if (owner_ != Actors::SpawnedActor::kNone && actor_id == owner_slot_) {
      UnlinkLiveActorInstanceFromEngagement(owner_);
    } else {
      UnlinkLiveEngagedActor(StateAt(actor_id));
    }
  }
  void RetireAiState(int actor_id) override {
    const auto slot = static_cast<std::size_t>(actor_id);
    auto* state = StateAt(actor_id);
    if (state == nullptr) return;
    auto& store = LiveActorStateStore();
    Require(owner_ != Actors::SpawnedActor::kNone && actor_id == owner_slot_ &&
                store.Find(owner_) == state,
            "AI teardown lost its owned state");
    Require(Actors::UnbindLiveActorAiState(owner_, state),
            "AI teardown lost its expected state binding");
    owner_state_ = nullptr;
    if (VS::Battle::Ai::actorAiStates[slot] == state) {
      VS::Battle::Ai::actorAiStates[slot] = nullptr;
    }
    Require(store.Retire(owner_, state).has_value(),
            "AI teardown lost its storage owner");
  }
  void FreeOrbitingBossState() override {
    LiveSceneStateStore().ReleaseArena();
  }
  bool AllocateOrbitingBossState(std::int16_t cooldown) override {
    (void)LiveSceneStateStore().PublishArena(cooldown);
    return true;
  }

 private:
  ActorAiState* StateAt(int actor_id) const {
    if (frame_ != nullptr) {
      return frame_->Actor(static_cast<std::size_t>(actor_id));
    }
    if (owner_ != Actors::SpawnedActor::kNone) {
      return actor_id == owner_slot_
                 ? owner_state_
                 : Actors::LiveActorAiState(Actors::LiveActorIdentityAt(
                       static_cast<std::size_t>(actor_id)));
    }
    return VS::Battle::Ai::actorAiStates[static_cast<std::size_t>(actor_id)];
  }

  const RoomAiRuntime& room_;
  Actors::SpawnedActor owner_ = Actors::SpawnedActor::kNone;
  int owner_slot_ = -1;
  ActorAiState* owner_state_ = nullptr;
  FrameContext* frame_ = nullptr;
};

class LiveReactionDelay final : public LiveFrameWorld<ReactionDelayHost> {
 public:
  LiveReactionDelay(FrameContext& frame,
                    const VS::Battle::Ai::ActorAiState& state)
      : LiveFrameWorld(frame), state_(state) {}

  int NextRandomMasked(int range) override {
    return NextLiveActorRandomMasked(Frame(), range);
  }
  // The original writes through the AI state's actor pointer (0x54), which
  // always names the battle actor in the state's slot.
  void SetCommandFlags(std::uint8_t flags) override {
    Require(state_.actor_id < kCleanupActorSlots,
            "AI reaction request actor ID is outside the AI slots");
    VS::Battle::Actor* actor = VS::Battle::actors[state_.actor_id];
    Require(actor != nullptr, "AI reaction request requires an actor");
    actor->command_flags = flags;
  }

 private:
  const VS::Battle::Ai::ActorAiState& state_;
};

HostilityState LoadHostility(const VS::Battle::Ai::ActorAiState& source) {
  HostilityState state{.alerted = source.opaque18};
  for (std::size_t id = 0; id < state.relations.size(); ++id) {
    state.relations.at(id) = std::bit_cast<std::uint32_t>(source.relations[id]);
  }
  return state;
}

void StoreHostility(const HostilityState& state,
                    VS::Battle::Ai::ActorAiState& target) {
  target.opaque18 = state.alerted;
  for (std::size_t id = 0; id < state.relations.size(); ++id) {
    target.relations[id] =
        std::bit_cast<VS::Battle::Ai::RelationWord>(state.relations.at(id));
  }
}

class LiveHostility final : public LiveFrameWorld<HostilityHost> {
 public:
  LiveHostility(FrameContext& frame, VS::Battle::Ai::ActorAiState& state)
      : LiveFrameWorld(frame), state_(state) {}

  void DrawBiosRandom() override { (void)VS::Core::NextBiosRand(); }
  void ShowAwarenessIndicator(HostilityState& state, int indicator,
                              int frames) override {
    StoreHostility(state, state_);
    SetLiveTemporaryAwarenessIndicator(&state_, indicator, frames);
    state = LoadHostility(state_);
  }
  void RequestReaction(HostilityState& state, int value, int range) override {
    StoreHostility(state, state_);
    SetLiveActorAiReactionWithDelay(
        Frame(),
        reinterpret_cast<VS::Battle::Ai::PerceptionUpdateView*>(&state_), value,
        range);
    state = LoadHostility(state_);
  }

 private:
  VS::Battle::Ai::ActorAiState& state_;
};
}  // namespace

void ReleaseLiveAiDestinationTile(int x, int z) {
  Require(ReleaseAiDestinationTile(LiveTileFlags(), x, z),
          "AI reservation release tile is outside the tile grid");
}

void FreeLiveActorNavigationOverride(int actor_id) {
  auto frame = CaptureLiveEngagementFrame();
  LiveCleanupHost host(BattleRoomAiRuntime(), frame);
  Require(FreeActorNavigationOverride(host, actor_id),
          "AI navigation override actor ID is outside the AI slots");
}

void ForceReleaseLiveActorAiReservations(int actor_id) {
  auto frame = CaptureLiveEngagementFrame();
  LiveCleanupHost host(BattleRoomAiRuntime(), frame);
  Require(ForceReleaseActorAiReservations(host, actor_id),
          "AI reservation release requires an AI slot, the room state and a "
          "room range inside the tile grid");
}

void ReleaseLiveActorAiReservations(FrameContext& frame, ActorAiState* state) {
  Require(state != nullptr && frame.room.has_value() &&
              frame.RoomBindingIsCurrent(),
          "AI reservation release requires actor and captured room state");
  auto* target = frame.RoomForMutation();
  Require(target != nullptr,
          "AI reservation release cannot publish to a retired room");
  auto& captured_room = *frame.room;
  const CleanupRoom live_room = LoadRoom(*target);
  Require(MatchesCapturedRoom(live_room, captured_room),
          "AI reservation release conflicts with changed captured room inputs");
  CleanupRoom room = LoadRoom(captured_room);

  ReservationState reservations = LoadReservations(*state);
  std::optional<Field::TerrainCells> tile_flags = frame.tileFlags;
  const auto live_flags = LiveTileFlags();
  std::span<std::uint16_t> working_flags;
  if (tile_flags.has_value()) {
    Require(!live_flags.empty(),
            "AI reservation release lost its captured tile flag map");
    const auto& captured_tiles = *frame.tileFlags;
    const std::span<const std::uint16_t> captured_flags(&captured_tiles[0][0],
                                                        kTileFlagCells);
    Require(
        std::equal(live_flags.begin(), live_flags.end(),
                   captured_flags.begin()),
        "AI reservation release conflicts with changed captured tile flags");
    auto& working = *tile_flags;
    working_flags = {&working[0][0], kTileFlagCells};
  } else {
    Require(live_flags.empty(),
            "AI reservation release requires captured tile flag inputs");
  }
  Require(ReleaseActorAiReservations(reservations, room, working_flags),
          "AI reservation release requires a room range inside the tile "
          "grid");

  StoreRoomFields(room, *target);
  captured_room.contact_mask = room.flags;
  captured_room.engagement.engaged_mask = room.engaged_mask;
  captured_room.engagement.engaged_count = room.engaged_count;
  if (!live_flags.empty()) {
    std::copy(working_flags.begin(), working_flags.end(), live_flags.begin());
  }
  state->on_moving_platform = reservations.navigation_reset;
  frame.tileFlags = std::move(tile_flags);
}

void FreeLiveActorAiState(VS::Battle::Actor* actor) {
  Require(actor != nullptr, "AI teardown requires an actor");
  FreeLiveActorInstanceAi(Actors::LiveActorIdentity(actor));
}

void FreeLiveActorInstanceAi(Actors::SpawnedActor identity,
                             ActorAiTeardown mode) {
  const auto slot = Actors::LiveActorSlot(identity);
  const auto* actor = Actors::ResolveLiveActorInstance(identity);
  if (!slot || actor == nullptr) {
    Core::Warnf("ai", "AI teardown refused an unregistered actor");
    return;
  }
  TeardownActor teardown{.handle = identity,
                         .id = static_cast<int>(*slot),
                         .command_flags = actor->command_flags,
                         .sub_type = actor->sub_type,
                         .kind = static_cast<std::uint8_t>(actor->kind)};
  auto frame = CaptureLiveEngagementFrame();
  LiveCleanupHost host(BattleRoomAiRuntime(), frame, identity,
                       static_cast<int>(*slot));
  Require(FreeActorAiState(host, teardown, mode),
          "AI teardown requires an actor in the AI slots, the room state and "
          "consistent engagement");
}

void AllocateLiveOrbitingBossState(VS::Battle::Ai::SettingsView* /*state*/) {
  LiveCleanupHost host(BattleRoomAiRuntime());
  Require(AllocateOrbitingBossState(host), "AI orbit-state allocation failed");
}

void SetLiveActorAiReactionWithDelay(
    VS::Battle::Ai::FrameContext& frame,
    VS::Battle::Ai::PerceptionUpdateView* state, int value, int range) {
  Require(state != nullptr, "AI reaction request requires state");
  auto& live = *reinterpret_cast<VS::Battle::Ai::ActorAiState*>(state);
  ReactionDelayState delay{
      .has_navigation_override = live.native_pointer_18c != nullptr,
      .decision_delay = live.decision_delay};
  LiveReactionDelay host(frame, live);
  if (SetActorAiReactionWithDelay(delay, host, value, range)) {
    live.decision_delay = delay.decision_delay;
  }
}

void MakeLiveTargetHostile(VS::Battle::Ai::FrameContext& frame,
                           VS::Battle::Ai::ReactionView* state, int target) {
  Require(state != nullptr, "AI hostility request requires state");
  auto& live = *reinterpret_cast<VS::Battle::Ai::ActorAiState*>(state);
  HostilityState hostility = LoadHostility(live);
  LiveHostility host(frame, live);
  Require(MakeTargetHostile(hostility, host, target),
          "AI hostility target is outside the AI slots");
  StoreHostility(hostility, live);
}

void RefreshLiveActorAiReservations(int actor_id) {
  auto frame = CaptureLiveEngagementFrame();
  LiveCleanupHost host(BattleRoomAiRuntime(), frame);
  Require(RefreshActorAiReservations(host, actor_id),
          "AI reservation refresh requires an AI slot, the actor's record "
          "and the room state");
}

void ReleaseLiveActorAiContactOccupancy(int actor_id) {
  auto frame = CaptureLiveEngagementFrame();
  LiveCleanupHost host(BattleRoomAiRuntime(), frame);
  Require(ReleaseActorAiContactOccupancy(host, actor_id),
          "AI contact release requires an AI slot with both a battle actor "
          "and an AI state with a model");
}

void ClearLiveActorAiLinksAndPlan(int actor_id) {
  auto frame = CaptureLiveEngagementFrame();
  LiveCleanupHost host(BattleRoomAiRuntime(), frame);
  Require(ClearActorAiLinksAndPlan(host, actor_id),
          "AI link clearing actor ID is outside the AI slots");
}

std::int16_t PackLiveActorAiPersistenceFlags(int actor_id) {
  auto frame = CaptureLiveEngagementFrame();
  const LiveCleanupHost host(BattleRoomAiRuntime(), frame);
  const std::optional<std::int16_t> flags =
      PackActorAiPersistenceFlags(host, actor_id);
  Require(flags.has_value(), "AI persistence actor ID is outside the AI slots");
  return *flags;
}

std::int16_t PackLiveActorInstanceAiFlags(Actors::SpawnedActor actor) {
  const auto slot = Actors::LiveActorSlot(actor);
  Require(slot.has_value(), "AI persistence requires a registered actor");
  if (!slot) return -1;
  auto frame = CaptureLiveEngagementFrame();
  const LiveCleanupHost host(BattleRoomAiRuntime(), frame, actor,
                             static_cast<int>(*slot));
  const auto flags = PackActorAiPersistenceFlags(host, static_cast<int>(*slot));
  Require(flags.has_value(), "AI persistence actor is outside the AI slots");
  return *flags;
}

void ClearLiveActorAiNavigationReset(int actor_id) {
  auto frame = CaptureLiveEngagementFrame();
  LiveCleanupHost host(BattleRoomAiRuntime(), frame);
  Require(ClearActorAiNavigationReset(host, actor_id),
          "AI navigation reset actor ID is outside the AI slots");
}

void InitializeLiveActorAiExtensionHook() { InitializeActorAiExtensionHook(); }
}  // namespace VS::Battle::Ai
