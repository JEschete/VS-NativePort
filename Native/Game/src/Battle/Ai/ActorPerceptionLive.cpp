// Hand-maintained (tools/port/owned.csv).
// Live binding for AI perception (ActorPerception.cpp).
#include "Battle/Ai/ActorPerceptionLive.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <optional>
#include <utility>
#include <vector>

#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/ModelInstance.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActorCleanupLive.hpp"
#include "Battle/Ai/ActorPerception.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/ActorStateStore.hpp"
#include "Battle/Ai/AiViews.hpp"
#include "Battle/Ai/EngagementLive.hpp"
#include "Battle/Ai/FrameUpdateLive.hpp"
#include "Battle/Ai/LiveRequire.hpp"
#include "Battle/Ai/MovementBehaviorLive.hpp"
#include "Battle/Ai/Perception.hpp"
#include "Battle/Ai/PlanningPrimitivesLive.hpp"
#include "Battle/Ai/RadialMovementLive.hpp"
#include "Battle/Damage.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/FrameTiming.hpp"
#include "Core/Math/Distance.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/TerrainHeight.hpp"

namespace VS::Battle::Ai {
namespace {
using AiState = VS::Battle::Ai::ActorAiState;
using ObserverView = VS::Battle::Ai::PerceptionView;
using UpdateView = VS::Battle::Ai::PerceptionUpdateView;

constexpr int kBattleActorSlots = static_cast<int>(std::size(Battle::actors));
constexpr std::uint8_t kCommandFlagBits = 3;
constexpr int kByteShift = 8;
constexpr int kHalfShift = 16;
constexpr int kTopByteShift = 24;
constexpr std::uint32_t kHalfMask = 0xFFFF;

static_assert(Actors::kSpawnActorSlots == kPerceptionSlots);
static_assert(std::size(VS::Field::gimmickInstances) == kPerceptionSlots);
static_assert(kFrameActorSlots == kPerceptionSlots);
static_assert(std::size(VS::Actors::actorRecords) == kPerceptionRecordSlots);

// Both views are the actor's AI state.
static_assert(offsetof(ObserverView, tile) == offsetof(AiState, tile));
static_assert(offsetof(ObserverView, position) == offsetof(AiState, position));
static_assert(offsetof(ObserverView, model) == offsetof(AiState, model));
static_assert(offsetof(ObserverView, point_height) ==
              offsetof(AiState, point_height));
static_assert(offsetof(ObserverView, actor_id) == offsetof(AiState, actor_id));
static_assert(offsetof(ObserverView, radius) == offsetof(AiState, radius));
static_assert(offsetof(ObserverView, body_height) ==
              offsetof(AiState, body_height));
static_assert(offsetof(ObserverView, relations) ==
              offsetof(AiState, relations));
static_assert(offsetof(ObserverView, distances_squared) ==
              offsetof(AiState, distances_squared));
static_assert(offsetof(UpdateView, opaque8) == offsetof(AiState, opaque8));
static_assert(offsetof(UpdateView, opaque_e) == offsetof(AiState, should_flee));
static_assert(offsetof(UpdateView, alerted) == offsetof(AiState, opaque18));
static_assert(offsetof(UpdateView, holds_stall_tile) ==
              offsetof(AiState, holds_stall_tile));
static_assert(offsetof(UpdateView, tile) == offsetof(AiState, tile));
static_assert(offsetof(UpdateView, previous_tile) ==
              offsetof(AiState, previous_tile));
static_assert(offsetof(UpdateView, remembered_target_tile) ==
              offsetof(AiState, remembered_target_tile));
static_assert(offsetof(UpdateView, target_memory_frames) ==
              offsetof(AiState, target_memory_frames));
static_assert(offsetof(UpdateView, position_xy) == offsetof(AiState, position));
static_assert(offsetof(UpdateView, actor) == offsetof(AiState, actor));
static_assert(offsetof(UpdateView, model) == offsetof(AiState, model));
static_assert(offsetof(UpdateView, position_source) ==
              offsetof(AiState, native_pointer60));
static_assert(offsetof(UpdateView, tile_source) ==
              offsetof(AiState, native_pointer64));
static_assert(offsetof(UpdateView, status_flags) ==
              offsetof(AiState, action_delay));
static_assert(offsetof(UpdateView, detour_step) ==
              offsetof(AiState, detour_step));
static_assert(offsetof(UpdateView, opaque_fb) ==
              offsetof(AiState, detour_target));
static_assert(offsetof(UpdateView, awareness_frames_remaining) ==
              offsetof(AiState, awareness_frames_remaining));
static_assert(offsetof(UpdateView, action_status) ==
              offsetof(AiState, action_status));
static_assert(offsetof(UpdateView, awareness_marker) ==
              offsetof(AiState, awareness_marker));
static_assert(offsetof(UpdateView, recovery_frames) ==
              offsetof(AiState, recovery_frames));
static_assert(offsetof(UpdateView, relations) == offsetof(AiState, relations));

std::uint32_t PackTile(std::uint8_t x, std::uint8_t layer, std::uint8_t z,
                       std::uint8_t spare) {
  return static_cast<std::uint32_t>(x) |
         (static_cast<std::uint32_t>(layer) << kByteShift) |
         (static_cast<std::uint32_t>(z) << kHalfShift) |
         (static_cast<std::uint32_t>(spare) << kTopByteShift);
}

std::uint32_t CurrentTileWord(const VS::Actors::ModelInstance& instance) {
  return PackTile(instance.current_tile_x, instance.current_tile_layer,
                  instance.current_tile_z, instance.current_tile_spare);
}

std::uint32_t PreviousTileWord(const VS::Actors::ModelInstance& instance) {
  return PackTile(instance.previous_tile_x, instance.previous_tile_layer,
                  instance.previous_tile_z, instance.previous_tile_spare);
}

template <typename Visit>
void WalkBattleActors(Actors::ActorInstanceBinding source, Visit visit) {
  int walked = 0;
  while (source.actor != nullptr) {
    Require(++walked <= kBattleActorSlots,
            "AI perception found a battle actor list longer than its table");
    visit(*source.actor, source.identity);
    source.identity = source.actor->next;
    source.actor = Actors::ResolveLiveActorAllocation(source.identity);
    Require(source.identity == Actors::SpawnedActor::kNone ||
                source.actor != nullptr,
            "AI perception roster has a retired successor");
  }
}

PerceptionShape ShapeOf(const AiState& state) {
  return PerceptionShape{.body_height = state.body_height,
                         .point_height = state.point_height,
                         .radius = state.radius};
}

PerceivingObserver LoadObserver(const ObserverView& view) {
  PerceivingObserver observer;
  observer.decays_hostility = view.decays_hostility != 0;
  observer.ignores_body_line = view.ignores_body_line != 0;
  observer.tile = view.tile.word;
  observer.position = Core::Math::PositionOf(view.position);
  observer.point_height = view.point_height;
  observer.actor_id = view.actor_id;
  observer.near_distance_squared = view.near_distance_squared;
  observer.view_cosine = view.view_cosine;
  observer.far_distance_squared = view.far_distance_squared;
  observer.body_height = view.body_height;
  observer.phase = view.phase;
  for (int slot = 0; slot < kPerceptionSlots; ++slot) {
    observer.relations.at(slot) =
        DecodePerceivedRelation(view.relations[slot].word);
    observer.distances_squared.at(slot) = view.distances_squared[slot];
  }
  return observer;
}

// The settings, tile, position and sizes are only read.
void StoreObserver(const PerceivingObserver& observer, ObserverView& view) {
  view.phase = observer.phase;
  for (int slot = 0; slot < kPerceptionSlots; ++slot) {
    view.relations[slot].word =
        EncodePerceivedRelation(observer.relations.at(slot));
    view.distances_squared[slot] = observer.distances_squared.at(slot);
  }
}

struct CapturedPerceptionModel {
  PerceivedModel model;
  ObserverPose pose;
};

CapturedPerceptionModel ModelInputs(const VS::Actors::ModelInstance& model) {
  const auto position = Core::Math::PositionOf(model.position);
  return {{.position = position,
           .tile = CurrentTileWord(model),
           .last_tile = PreviousTileWord(model),
           .locomoting = model.locomotion_state != 0},
          {.position = position,
           .facing = model.facing,
           .look_yaw = std::bit_cast<std::int16_t>(model.look_yaw)}};
}

CapturedPerceptionModel GimmickModelInputs(
    const VS::Field::GimmickInstance& gimmick) {
  const Core::Math::Position3 position{.x = gimmick.position_x,
                                       .y = gimmick.position_y,
                                       .z = gimmick.position_z};
  return {{.position = position,
           .tile = PackTile(static_cast<std::uint8_t>(gimmick.tile_x),
                            static_cast<std::uint8_t>(gimmick.tile_layer),
                            static_cast<std::uint8_t>(gimmick.tile_z),
                            static_cast<std::uint8_t>(gimmick.tile_extra)),
           .last_tile = static_cast<std::uint32_t>(gimmick.saved_tile),
           .locomoting = gimmick.reserved_a_bits3 != 0},
          {.position = position,
           .facing = std::bit_cast<std::int16_t>(gimmick.rotation_y),
           .look_yaw = std::bit_cast<std::int16_t>(
               static_cast<std::uint16_t>(gimmick.reserved14))}};
}

struct CapturedPerceptionSlot {
  VS::Battle::Actor* actor = nullptr;
  std::optional<CapturedPerceptionModel> model;
  const AiState* ai = nullptr;
  const AiState* frame_ai = nullptr;
  bool gimmick = false;
  bool owned = false;
};

CapturedPerceptionSlot CaptureSlot(std::size_t slot,
                                   const Actors::ActorInstanceBinding& source,
                                   const FrameContext& frame,
                                   const ActorStateStore& states) {
  CapturedPerceptionSlot result;
  result.actor = source.actor;
  const auto identity = source.identity;
  result.owned = identity != VS::Actors::SpawnedActor::kNone;
  if (!result.owned) {
    result.gimmick = VS::Field::gimmickInstances[slot] != nullptr;
    result.ai = frame.Actor(slot);
    result.frame_ai = result.ai;
    if (result.actor != nullptr && result.actor->model != nullptr) {
      result.model = ModelInputs(*result.actor->model);
    }
    return result;
  }
  if (result.actor == nullptr) return result;
  const auto components = Required(
      VS::Actors::LiveActorComponents(identity),
      "AI perception requires a published actor's expected components");
  const auto definition =
      Required(VS::Actors::LiveActorDefinition(identity),
               "AI perception requires a published actor's definition");
  const auto resources = definition.Resources();
  result.gimmick = false;
  if (resources.gimmick) {
    result.gimmick = components.gimmick != nullptr;
    if (components.gimmick != nullptr) {
      result.model = GimmickModelInputs(*components.gimmick);
    }
  } else if (resources.model && components.body != nullptr) {
    result.model = ModelInputs(components.body->instance);
  }
  result.ai = states.Find(identity);
  result.frame_ai = result.ai;
  return result;
}

bool TryUpdateLiveTargetPerception(VS::Battle::Ai::FrameContext& frame,
                                   ObserverView& view, int target) {
  TargetPerceptionContext world(
      CaptureLiveTargetPerceptionInputs(frame, view, LiveActorStateStore()));
  PerceivingObserver observer = LoadObserver(view);
  const bool updated = UpdateTargetPerception(world, observer, target);
  StoreObserver(observer, view);
  RefreshLiveFrameActorInputs(frame, observer.actor_id);
  return updated;
}

Core::Math::Position3 UnpackPosition(std::uint32_t xy, std::uint32_t z) {
  return Core::Math::Position3{.x = static_cast<std::int16_t>(xy & kHalfMask),
                               .y = static_cast<std::int16_t>(xy >> kHalfShift),
                               .z = static_cast<std::int16_t>(z & kHalfMask)};
}

PerceivingActor Load(const VS::Battle::Actor& battle, const UpdateView& view,
                     std::size_t slot) {
  PerceivingActor actor;
  actor.battle = PerceivingBattleActor{
      .id = static_cast<std::uint8_t>(slot),
      .command_state = battle.command_state,
      .command_opcode = battle.command_opcode,
      .command_flags =
          static_cast<std::uint8_t>(battle.command_flags & kCommandFlagBits),
      .action_recovery_timer = battle.stats->action_recovery_timer};
  actor.stayed_on_tile = view.opaque8;
  actor.alert = view.opaque_e;
  actor.perception_skipped = view.opaque14;
  actor.alerted = view.alerted;
  actor.holds_stall_tile = view.holds_stall_tile;
  actor.partial_perception = view.opaque_1d;
  actor.alert_rule = view.alert_rule;
  actor.tile = view.tile;
  actor.previous_tile = view.previous_tile.word;
  actor.remembered_target_tile = view.remembered_target_tile;
  actor.target_memory_frames = view.target_memory_frames;
  actor.detour_step_frames = view.detour_step_frames;
  actor.stall_frames = view.stall_frames;
  const auto xy = static_cast<std::uint32_t>(view.position_xy);
  const auto z = static_cast<std::uint32_t>(view.position_z_pad);
  actor.position = UnpackPosition(xy, z);
  actor.position_pad = static_cast<std::int16_t>(z >> kHalfShift);
  for (std::size_t word = 0; word < actor.history.x_words.size(); ++word) {
    actor.history.x_words.at(word) =
        static_cast<std::uint32_t>(view.history_x.words[word]);
    actor.history.z_words.at(word) =
        static_cast<std::uint32_t>(view.history_z.words[word]);
  }
  actor.history.mask = view.history_mask;
  actor.history_index = view.history_index;
  actor.action_delay = view.status_flags;
  actor.detour_step = view.detour_step;
  actor.detour_target = view.opaque_fb;
  actor.flee_timer = view.flee_timer;
  actor.fine_tile = view.opaque120;
  actor.observed_command = view.observed_command;
  actor.awareness_frames_remaining = view.awareness_frames_remaining;
  actor.action_status = view.action_status;
  actor.awareness_marker = view.awareness_marker;
  actor.movement_wait = view.movement_wait;
  actor.has_navigation_override = view.scripted_route != nullptr;
  actor.navigation_counter = static_cast<std::uint8_t>(view.detour_steps_left);
  actor.recovery_frames = view.recovery_frames;
  for (int slot = 0; slot < kPerceptionSlots; ++slot) {
    actor.relations.at(slot) = DecodePerceivedRelation(view.relations[slot]);
  }
  return actor;
}

std::uint32_t PackHalves(std::int16_t low, std::int16_t high) {
  return static_cast<std::uint32_t>(static_cast<std::uint16_t>(low)) |
         (static_cast<std::uint32_t>(static_cast<std::uint16_t>(high))
          << kHalfShift);
}

// The battle actor's command state, opcode and recovery timer, the alert
// rule, remembered tile, flee timer, awareness, status, navigation override
// and relations are only read.
void Store(const PerceivingActor& actor, VS::Battle::Actor& battle,
           UpdateView& view) {
  battle.command_flags = static_cast<std::uint8_t>(
      (battle.command_flags & ~kCommandFlagBits) |
      (actor.battle.command_flags & kCommandFlagBits));
  view.opaque8 = actor.stayed_on_tile;
  view.opaque_e = actor.alert;
  view.opaque14 = actor.perception_skipped;
  view.alerted = actor.alerted;
  view.holds_stall_tile = actor.holds_stall_tile;
  view.opaque_1d = actor.partial_perception;
  view.tile = actor.tile;
  view.previous_tile.word = actor.previous_tile;
  view.target_memory_frames = actor.target_memory_frames;
  view.detour_step_frames = actor.detour_step_frames;
  view.stall_frames = actor.stall_frames;
  view.position_xy =
      static_cast<int>(PackHalves(actor.position.x, actor.position.y));
  view.position_z_pad =
      static_cast<int>(PackHalves(actor.position.z, actor.position_pad));
  for (std::size_t word = 0; word < actor.history.x_words.size(); ++word) {
    view.history_x.words[word] =
        static_cast<int>(actor.history.x_words.at(word));
    view.history_z.words[word] =
        static_cast<int>(actor.history.z_words.at(word));
  }
  view.history_mask = actor.history.mask;
  view.history_index = actor.history_index;
  view.status_flags = actor.action_delay;
  view.detour_step = actor.detour_step;
  view.opaque_fb = actor.detour_target;
  view.opaque120 = actor.fine_tile;
  view.observed_command = actor.observed_command;
  view.movement_wait = actor.movement_wait;
  view.detour_steps_left = actor.navigation_counter;
  view.recovery_frames = actor.recovery_frames;
}

// One listed actor's model, links and HP, the frame budget, the battle
// actor list, the actor records and the AI routines. Each call taking the
// actor stores it into the AI state and the battle actor first and reloads
// it after.
class LiveActorPerceptionWorld final
    : public LiveFrameWorld<ActorPerceptionWorld> {
 public:
  LiveActorPerceptionWorld(FrameContext& frame, std::size_t slot,
                           const FrameBattleActorBinding& battle,
                           UpdateView& view)
      : LiveFrameWorld(frame),
        slot_(slot),
        view_(view),
        binding_(frame, reinterpret_cast<AiState*>(&view)),
        battle_binding_(battle) {}

  [[nodiscard]] UpdateView& ViewForMutation() const {
    return *reinterpret_cast<UpdateView*>(&binding_.RequireCurrent());
  }

  [[nodiscard]] PerceivingActor CaptureActor() {
    const auto& view = ViewForMutation();
    const auto& battle = battle_binding_.RequireCurrent();
    Require(battle.stats != nullptr,
            "AI perception requires a listed actor's stats");
    geometry_ = {};
    model_captured_ = false;
    tile_captured_ = false;
    position_captured_ = false;
    return Load(battle, view, slot_);
  }

  void StoreActor(const PerceivingActor& actor) const {
    auto& view = ViewForMutation();
    Store(actor, battle_binding_.RequireCurrent(), view);
  }

  [[nodiscard]] std::optional<PerceiverModel> Model() const override {
    if (!model_captured_) {
      geometry_.model = binding_.CaptureModel();
      model_captured_ = true;
    }
    if (!geometry_.model) {
      Core::Errorf("ai", "AI primary model input refused: %s",
                   geometry_.model.error().c_str());
      std::abort();
    }
    const auto& model = *geometry_.model;
    if (!model) return std::nullopt;
    const auto& instance = model->placement;
    return PerceiverModel{
        .moving = instance.movement_mode != 0 || instance.locomotion_state != 0,
        .running = model->running,
        .forces_perception = model->forces_perception,
        .tile = std::bit_cast<std::uint32_t>(instance.current_tile)};
  }
  [[nodiscard]] std::optional<std::uint32_t> LinkedTile() const override {
    if (!tile_captured_) {
      geometry_.tile = binding_.CaptureTileLink();
      tile_captured_ = true;
    }
    return geometry_.tile;
  }
  [[nodiscard]] std::optional<LinkedPoint> LinkedPosition() const override {
    if (!position_captured_) {
      geometry_.position = binding_.CapturePositionLink();
      position_captured_ = true;
    }
    const auto& position = geometry_.position;
    if (!position) return std::nullopt;
    return LinkedPoint{
        .position = {.x = position->x, .y = position->y, .z = position->z},
        .pad = position->w};
  }
  [[nodiscard]] std::optional<PerceivedHp> Hp() const override {
    const auto* actor = binding_.BattleActorForCapture();
    if (actor == nullptr || actor->stats == nullptr) return std::nullopt;
    return PerceivedHp{
        .current = static_cast<std::uint16_t>(actor->stats->current_hp),
        .max = static_cast<std::uint16_t>(actor->stats->max_hp)};
  }
  [[nodiscard]] std::vector<int> ListedActorIds() const override {
    const auto ids = Frame().RosterInputs().order.Ids();
    return {ids.begin(), ids.end()};
  }
  [[nodiscard]] std::optional<std::uint32_t> RecordTile(int id) const override {
    const auto* record = Frame().Model(id);
    if (record == nullptr) return std::nullopt;
    return std::bit_cast<std::uint32_t>(record->current_tile);
  }
  [[nodiscard]] std::int32_t FrameTickBudget() const override {
    return Frame().frame_tick_budget;
  }
  [[nodiscard]] std::int32_t SecondPerceptionTarget() const override {
    return Frame().second_perception_target;
  }
  [[nodiscard]] std::int32_t ElapsedFrameTicks() override {
    return Core::ElapsedFrameCounterTicks();
  }
  void SetLastBudgetTick(std::int32_t tick) override {
    Frame().lastBudgetTick = tick;
  }

  void Disengage(PerceivingActor& actor) override {
    Run(actor, [&] { DisengageLiveActorInFrame(Frame(), State()); });
  }
  void ResetAwarenessIndicator(PerceivingActor& actor) override {
    Run(actor, [&] {
      ResetLiveActorAwarenessIndicator(
          reinterpret_cast<VS::Battle::Ai::PlanEvaluationView*>(&view_));
    });
  }
  void UnlinkEngagedActor(PerceivingActor& actor) override {
    Run(actor, [&] { UnlinkLiveEngagedActorInFrame(Frame(), State()); });
  }
  void UpdateTemporaryAwareness(PerceivingActor& actor) override {
    Run(actor, [&] { UpdateLiveTemporaryAwarenessIndicator(&view_); });
  }
  void TickDecisionTimers(PerceivingActor& actor) override {
    Run(actor, [&] { TickLiveActorDecisionTimers(&view_); });
  }
  void UpdateEngagementBuildup(PerceivingActor& actor) override {
    Run(actor, [&] { UpdateLiveEngagementBuildupInFrame(Frame(), State()); });
  }
  [[nodiscard]] bool UpdateTargetPerception(PerceivingActor& actor,
                                            int target) override {
    bool updated = false;
    Run(actor, [&] {
      updated = TryUpdateLiveTargetPerception(
          Frame(), *reinterpret_cast<ObserverView*>(&view_), target);
    });
    return updated;
  }
  void RefreshTargetTileWhenTracking(PerceivingActor& actor) override {
    Run(actor, [&] { RefreshLiveAiTargetTileWhenTracking(Frame(), &view_); });
  }
  void RecoverMovement(PerceivingActor& actor) override {
    Run(actor, [&] { RecoverLiveMovement(Frame(), State()); });
  }
  void ForgetActionTarget(PerceivingActor& actor) override {
    Run(actor, [&] { ForgetLiveAiActionTarget(State()); });
  }
  void SetReactionWithDelay(PerceivingActor& actor, int reaction,
                            int delay) override {
    Run(actor, [&] {
      SetLiveActorAiReactionWithDelay(Frame(), &view_, reaction, delay);
    });
  }
  void RefreshResourceRestrictions(PerceivingActor& actor) override {
    Run(actor, [&] { RefreshLiveAiResourceRestrictions(State()); });
  }
  [[nodiscard]] bool RefreshCandidateReadiness(
      PerceivingActor& actor) override {
    int ready = 0;
    Run(actor, [&] {
      RefreshLiveFrameTargetAi(Frame(), LiveActorStateStore());
      ready = Required(RefreshLiveActionCandidateReadiness(Frame(), State()),
                       "AI perception requires valid candidate readiness")
                  ? 1
                  : 0;
    });
    return ready != 0;
  }

 private:
  [[nodiscard]] AiState* State() const { return &binding_.RequireCurrent(); }

  template <typename Call>
  void Run(PerceivingActor& actor, Call&& call) {
    StoreActor(actor);
    call();
    actor = CaptureActor();
  }

  std::size_t slot_;
  UpdateView& view_;
  FrameActorBinding binding_;
  FrameBattleActorBinding battle_binding_;
  // Command-gated paths need not initialize model or link inputs.
  mutable FrameActorGeometryInputs geometry_;
  mutable bool model_captured_ = false;
  mutable bool tile_captured_ = false;
  mutable bool position_captured_ = false;
};

void UpdateListedActor(FrameContext& frame, std::size_t slot,
                       const FrameBattleActorBinding& battle) {
  Require(slot < kFrameActorSlots,
          "AI perception requires a listed actor inside the AI state table");
  auto* view = reinterpret_cast<UpdateView*>(frame.Actor(slot));
  Require(view != nullptr, "AI perception requires a listed actor's AI state");
  LiveActorPerceptionWorld world(frame, slot, battle, *view);
  PerceivingActor actor = world.CaptureActor();
  const bool updated = UpdatePerceivingActor(world, actor);
  world.StoreActor(actor);
  Require(updated,
          "AI perception requires a model, linked tile and position, HP, "
          "listed and remembered actors inside their tables and a history "
          "index inside its samples");
}
}  // namespace

TargetPerceptionInputs CaptureLiveTargetPerceptionInputs(
    VS::Battle::Ai::FrameContext& frame, const PerceptionView& observer,
    const ActorStateStore& states) {
  TargetPerceptionInputs inputs;
  inputs.tile_flags = frame.tileFlags;
  inputs.terrain = frame.heightMap;
  const auto sources = Actors::CaptureLiveActorInstanceBindings();
  std::array<CapturedPerceptionSlot, kPerceptionSlots> slots{};
  for (std::size_t slot = 0; slot < slots.size(); ++slot) {
    auto& captured = slots[slot];
    captured = CaptureSlot(slot, sources[slot], frame, states);
    if (captured.model) inputs.models[slot] = captured.model->model;
    if (captured.ai != nullptr) inputs.ai_shapes[slot] = ShapeOf(*captured.ai);
    if (captured.frame_ai != nullptr) {
      inputs.frame_shapes[slot] = ShapeOf(*captured.frame_ai);
    }
    inputs.gimmicks[slot] = captured.gimmick;
  }
  if (observer.actor_id < slots.size() && slots[observer.actor_id].owned) {
    const auto& model = slots[observer.actor_id].model;
    if (model) inputs.observer = model->pose;
  } else if (observer.model != nullptr) {
    inputs.observer =
        ModelInputs(
            *reinterpret_cast<const VS::Actors::ModelInstance*>(observer.model))
            .pose;
  }
  WalkBattleActors(sources[0], [&](const VS::Battle::Actor& actor,
                                   Actors::SpawnedActor identity) {
    const int id =
        identity == VS::Actors::SpawnedActor::kNone
            ? actor.id
            : static_cast<int>(Required(
                  VS::Actors::LiveActorSlot(identity),
                  "AI perception requires a listed actor's identity slot"));
    ListedPerceptionActor listed{.id = id, .position = std::nullopt};
    if (id >= 0 && id < kPerceptionSlots &&
        (identity != Actors::SpawnedActor::kNone ||
         slots[id].actor == &actor)) {
      if (const auto& model = inputs.models[id]) {
        listed.position = model->position;
      }
    } else if (actor.model != nullptr) {
      listed.position = Core::Math::PositionOf(actor.model->position);
    }
    inputs.listed.push_back(listed);
  });
  return inputs;
}

// decomp: func_800D87E8 (src/BATTLE/BATTLE.PRG/6FC00.c:162).
void UpdateLiveTargetPerception(VS::Battle::Ai::FrameContext& frame,
                                VS::Battle::Ai::PerceptionView* state,
                                int target) {
  Require(state != nullptr, "AI target perception requires an AI state");
  Require(TryUpdateLiveTargetPerception(frame, *state, target),
          "AI target perception requires a target inside the AI state table, "
          "both models, the frame's tile flags and listed actors inside the "
          "table with models");
}

// decomp: func_800D8EF4 (src/BATTLE/BATTLE.PRG/6FC00.c:324).
void UpdateLiveActorPerception(VS::Battle::Ai::FrameContext& frame) {
  VS::Battle::Ai::RoomAiState* room = frame.RoomForMutation();
  Require(room != nullptr, "AI perception requires the room AI state");
  PerceptionRoom typed{
      .readiness_level = room->readiness_level,
      .approach_moves = room->approach_moves,
      .candidate_engaged = frame.candidate_engaged_this_update};
  BeginActorPerception(typed);
  frame.candidate_engaged_this_update = typed.candidate_engaged;
  VS::Battle::Ai::candidateEngagedThisUpdate = typed.candidate_engaged;
  room->approach_moves = typed.approach_moves;
  room->readiness_level = typed.readiness_level;
  RefreshLiveFrameRoomInputs(frame);
  const auto roster = frame.RosterInputs().order;
  std::array<std::optional<FrameBattleActorBinding>, kFrameActorSlots> actors;
  for (const auto slot : roster.Ids()) {
    Require(slot < actors.size(), "AI perception roster slot is out of bounds");
    actors[slot].emplace(frame, slot);
  }
  for (const auto slot : roster.Ids()) {
    UpdateListedActor(
        frame, slot,
        Required(actors[slot],
                 "AI perception lost its captured roster source"));
  }
}
}  // namespace VS::Battle::Ai
