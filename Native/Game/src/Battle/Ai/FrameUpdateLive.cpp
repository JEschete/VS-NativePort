// Hand-maintained (tools/port/owned.csv).
// Live binding for the typed frame update (FrameUpdate.cpp).
#include "Battle/Ai/FrameUpdateLive.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "Actors/ActorAllocation.hpp"
#include "Actors/ActorMotionLive.hpp"
#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/Animation.hpp"
#include "Actors/ModelInstance.hpp"
#include "Actors/ShpModel.hpp"
#include "Actors/TextureAnimationRecords.hpp"
#include "Battle/Action.hpp"
#include "Battle/ActionTable.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActionExecutionLive.hpp"
#include "Battle/Ai/ActionPlanning.hpp"
#include "Battle/Ai/ActorPerceptionLive.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/ActorStateStore.hpp"
#include "Battle/Ai/AiViews.hpp"
#include "Battle/Ai/BlockedMovementLive.hpp"
#include "Battle/Ai/EngagementLive.hpp"
#include "Battle/Ai/LiveRequire.hpp"
#include "Battle/Ai/Movement.hpp"
#include "Battle/Ai/Navigation.hpp"
#include "Battle/Ai/OrbitingBoss.hpp"
#include "Battle/Ai/Perception.hpp"
#include "Battle/Ai/RoomAiMap.hpp"
#include "Battle/Ai/RoomAiMapLive.hpp"
#include "Battle/Ai/RoomState.hpp"
#include "Battle/Ai/SceneStateStore.hpp"
#include "Battle/CombatActionLive.hpp"
#include "Battle/Damage.hpp"
#include "Core/Diagnostics.hpp"
#include "Field/GimmickPlacementLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/PlatformPlacementLive.hpp"
#include "Items/ItemRecords.hpp"
#include "Legacy/Psx.hpp"
#include "Render/Palette.hpp"

VS::Battle::Ai::LiveFrameOperation::LiveFrameOperation() {
  const auto continuation = CaptureLiveFrameContinuation();
  FrameWork::operator=(continuation.work);
  room_generation = continuation.room_generation;
}

VS::Battle::Ai::LiveFrameOperation::~LiveFrameOperation() {
  static_cast<void>(CommitLiveFrameContinuation(
      {.work = *this, .room_generation = room_generation}));
}

namespace {
std::optional<std::size_t> TerrainRegionCellIndex(
    const VS::Battle::Ai::FrameContext& frame, int tile_x, int tile_z) {
  const unsigned width = frame.roomBounds & 0xFFu;
  const unsigned height = (frame.roomBounds >> 8) & 0xFFu;
  const auto& regions = frame.terrainRegions;
  if (!regions || width == 0 || width > VS::Battle::Ai::kNavigationGridSide ||
      height == 0 || height > VS::Battle::Ai::kNavigationGridSide ||
      static_cast<unsigned>(tile_x) >= width ||
      static_cast<unsigned>(tile_z) >= height) {
    VS::Core::Errorf("ai", "Invalid AI direction cell: tile=%d,%d grid=%u,%u",
                     tile_x, tile_z, width, height);
    return std::nullopt;
  }
  const std::size_t index =
      static_cast<std::size_t>(tile_z) * width + static_cast<unsigned>(tile_x);
  if (index >= regions->size()) {
    VS::Core::Errorf("ai",
                     "AI direction cell exceeds source payload: tile=%d,%d "
                     "index=%zu bytes=%zu",
                     tile_x, tile_z, index, regions->size());
    return std::nullopt;
  }
  return index;
}
}  // namespace

std::uint8_t* VS::Battle::Ai::FindTerrainRegionCell(FrameContext& frame,
                                                    int tile_x, int tile_z) {
  const auto index = TerrainRegionCellIndex(frame, tile_x, tile_z);
  if (!index) return nullptr;
  return frame.terrainRegions->data() + *index;
}

const std::uint8_t* VS::Battle::Ai::FindTerrainRegionCell(
    const FrameContext& frame, int tile_x, int tile_z) {
  const auto index = TerrainRegionCellIndex(frame, tile_x, tile_z);
  if (!index) return nullptr;
  return frame.terrainRegions->data() + *index;
}

namespace {
constexpr unsigned kRouteEndpointShift = 16;

VS::Battle::Ai::ActorAiState* AsActorAiState(void* view) {
  return static_cast<VS::Battle::Ai::ActorAiState*>(view);
}

class LiveActorAiFrame final : public VS::Battle::Ai::ActorAiFrame {
 public:
  LiveActorAiFrame(const VS::Battle::Ai::RoomAiRuntime& room,
                   const VS::Battle::Ai::ActorStateStore& states)
      : room_(room), states_(states) {}
  [[nodiscard]] bool HasTileFlags() const override {
    return VS::Battle::Ai::tileFlagMap != nullptr;
  }
  [[nodiscard]] bool HasRoomAndActors() const override {
    return room_.PublishedState() != nullptr &&
           VS::Battle::actors[0] != nullptr;
  }
  void CacheWorkingState() override {
    VS::Battle::Ai::CacheLiveActorAiWorkingState(frame_, states_);
  }
  [[nodiscard]] std::uint32_t AttributeActorMask() const override {
    return static_cast<std::uint32_t>(VS::Battle::Ai::attributeActorMask);
  }
  [[nodiscard]] std::uint32_t PerceptionTarget() const override {
    return static_cast<std::uint32_t>(frame_.second_perception_target);
  }
  void SetPerceptionTarget(std::uint32_t target) override {
    frame_.second_perception_target = static_cast<std::int32_t>(target);
    VS::Battle::Ai::secondPerceptionTarget = static_cast<int>(target);
  }
  void UpdatePerception() override {
    VS::Battle::Ai::UpdateLiveActorPerception(frame_);
  }
  void UpdateDecisions() override {
    VS::Battle::Ai::UpdateLiveActorDecisions(frame_);
  }
  void AnimateEngagement() override {
    VS::Battle::Ai::AnimateLiveEngagementPhaseInFrame(frame_);
  }
  void SaveRandomState() override {
    VS::Battle::Ai::SaveLiveMovementRandomState(frame_);
  }

 private:
  const VS::Battle::Ai::RoomAiRuntime& room_;
  const VS::Battle::Ai::ActorStateStore& states_;
  VS::Battle::Ai::LiveFrameOperation frame_;
};
}  // namespace

namespace VS::Battle::Ai {
std::optional<FrameRoomInputs> CaptureFrameRoomInputs(
    const RoomAiState* source) {
  if (source == nullptr) return std::nullopt;
  return FrameRoomInputs{
      .bounds = {.min_x = source->min_tile_x,
                 .min_z = source->min_tile_z,
                 .max_x = source->max_tile_x,
                 .max_z = source->max_tile_z},
      .flight_ceiling = source->flight_ceiling,
      .contact_mask = source->reserved_e_prefix[0],
      .readiness_level = source->readiness_level,
      .default_action_delay = source->default_action_delay,
      .special_actors = source->special_actors,
      .engagement = {.engaged_mask = EngagedMask(*source),
                     .engaged_count = source->engaged_count,
                     .limit = source->engagement_limit,
                     .approach_moves = source->approach_moves}};
}

FrameModelSlot CaptureFrameModelInputs(const Actors::ActorRecord* source) {
  if (source == nullptr) return std::nullopt;
  const auto& model = source->instance;
  return FrameModelInputs{
      .position = Actors::LiveMotionVector(model.position),
      .current_tile = {model.current_tile_x, model.current_tile_layer,
                       model.current_tile_z, model.current_tile_spare},
      .previous_tile = {model.previous_tile_x, model.previous_tile_layer,
                        model.previous_tile_z, model.previous_tile_spare},
      .movement_mode = model.movement_mode,
      .locomotion_state = model.locomotion_state,
      .support_layer = model.support_layer,
      .grounded_x = std::bit_cast<std::int16_t>(
          static_cast<std::uint16_t>(model.grounded_xy)),
      .grounded_z = model.grounded_z,
      .facing = model.facing,
      .look_yaw = model.look_yaw,
      .occupancy_radius = source->occupancy_radius,
      .occupancy_height = source->occupancy_height,
      .collision_height = source->collision_height};
}

FrameModels CaptureLiveFrameModelInputs() {
  FrameModels models;
  const auto bindings = Actors::CaptureLiveActorModelBindings();
  for (std::size_t slot = 0; slot < models.size(); ++slot) {
    models[slot] = CaptureFrameModelInputs(bindings[slot].record);
  }
  return models;
}

std::optional<FrameGimmicks> CaptureLiveFrameGimmickInputs() {
  static_assert(std::size(VS::Field::gimmickInstances) ==
                kCandidateTargetSlots);
  FrameGimmicks gimmicks;
  for (std::size_t slot = 0; slot < gimmicks.size(); ++slot) {
    const auto* source = VS::Field::gimmickInstances[slot];
    if (source == nullptr) continue;
    if (!Field::IsLiveGimmickPrefixReadable(source)) {
      Core::Errorf("ai", "AI gimmick capture found an unreadable record: %zu",
                   slot);
      return std::nullopt;
    }
    gimmicks[slot] =
        FrameGimmickInputs{.tile_x = static_cast<std::uint8_t>(source->tile_x),
                           .tile_z = static_cast<std::uint8_t>(source->tile_z),
                           .kind = source->object_info.object_id};
  }
  return gimmicks;
}

std::optional<Core::Math::Position3> CaptureLivePlayerBattlePosition() {
  const auto source = Actors::CaptureLiveActorInstanceBindings()[0];
  if (source.actor == nullptr) return std::nullopt;
  const auto* model = source.actor->model;
  if (source.identity != Actors::SpawnedActor::kNone) {
    const auto components =
        Required(Actors::LiveActorComponents(source.identity),
                 "AI battle position requires its actor's expected components");
    model = reinterpret_cast<const Actors::ModelInstance*>(components.body);
  }
  if (model == nullptr) return std::nullopt;
  return Core::Math::PositionOf(model->position);
}

FrameActorSlot CaptureFrameActorInputs(const ActorAiState* source) {
  if (source == nullptr) return std::nullopt;
  return FrameActorInputs{
      .actor_id = source->actor_id,
      .next_position = Actors::LiveMotionVector(source->next_position),
      .radius = source->radius,
      .collision_radius = source->collision_radius,
      .max_range =
          source->stats != nullptr
              ? std::max(source->stats->walk_speed, source->stats->run_speed)
              : source->max_range,
      .body_height = source->body_height,
      .point_height = source->point_height,
      .distances_squared = source->distances_squared};
}

namespace {
FrameAiModelCapture CaptureAiModelInputs(
    const ModelStatePrefix* source,
    std::optional<const Actors::ActorRecord*> expected_body) {
  FrameAiModelCapture inputs;
  const auto* model = reinterpret_cast<const Actors::ActorRecord*>(source);
  if (model != nullptr) {
    if (expected_body && model != *expected_body) {
      inputs = std::unexpected("AI model is not its published body");
    } else if (const auto placement = CaptureFrameModelInputs(model)) {
      inputs = FrameAiModelInputs{
          .placement = *placement,
          .flies = model->instance.motion_locked != 0,
          .running = model->is_running != 0,
          .forces_perception = model->instance.was_drawn != 0};
    }
  }
  return inputs;
}

template <typename T>
std::optional<T> CaptureLinkedValue(const void* source) {
  static_assert(std::is_trivially_copyable_v<T>);
  if (source == nullptr) return std::nullopt;
  T value{};
  std::memcpy(&value, source, sizeof(value));
  return value;
}
}  // namespace

FrameActorGeometryInputs CaptureFrameActorGeometryInputs(
    const ActorAiState* source,
    std::optional<const Actors::ActorRecord*> expected_body) {
  static_assert(sizeof(Actors::MotionVector) == sizeof(Core::Math::SVECTOR));
  if (source == nullptr) return {};
  return {.model = CaptureAiModelInputs(source->model, expected_body),
          .position = CaptureLinkedValue<Actors::MotionVector>(
              source->native_pointer60),
          .tile = CaptureLinkedValue<std::uint32_t>(source->native_pointer64)};
}

namespace {
void CaptureFrameRosterActorConditions(FrameRosterInputs& roster,
                                       std::size_t actor_id,
                                       const VS::Battle::ActorStats& stats) {
  roster.enemy_classes[actor_id] = static_cast<std::uint8_t>(stats.enemy_class);
  roster.target_conditions[actor_id] =
      ActorCondition{stats.current_hp,
                     stats.max_hp,
                     stats.current_mp,
                     stats.max_mp,
                     static_cast<std::uint32_t>(stats.statuses),
                     static_cast<std::int16_t>(stats.weapon.current_dp),
                     static_cast<std::int16_t>(stats.weapon.max_dp),
                     static_cast<std::int16_t>(stats.shield.current_dp),
                     static_cast<std::int16_t>(stats.shield.max_dp)};
  std::vector<std::int32_t> limb_max_hp(stats.limbs.size());
  for (std::size_t limb = 0; limb < limb_max_hp.size(); ++limb) {
    limb_max_hp[limb] = stats.limbs[limb].max_hp;
  }
  roster.target_limb_max_hp[actor_id] = limb_max_hp;
}

std::optional<FrameRosterInputs::ActionUsability> CaptureFrameActionUsability(
    const VS::Battle::Actor& actor) {
  if (actor.stats == nullptr) return std::nullopt;
  const VS::Battle::ActorStats& stats = *actor.stats;
  if (stats.limb_actions.size() != stats.limbs.size()) return std::nullopt;
  FrameRosterInputs::ActionUsability inputs;
  inputs.has_dynamic_slots = true;
  inputs.limb_hp.resize(stats.limbs.size());
  inputs.slot_actions.resize(stats.limbs.size());
  inputs.dynamic_slot_actions.resize(stats.limbs.size());
  for (std::size_t limb = 0; limb < inputs.limb_hp.size(); ++limb) {
    inputs.limb_hp[limb] = stats.limbs[limb].hp;
    for (std::size_t column = 0; column < inputs.slot_actions[limb].size();
         ++column) {
      inputs.slot_actions[limb][column] =
          stats.limb_actions[limb][column].action_id;
    }
    const auto action_count =
        VS::Actors::LiveActorLimbActionCount(&actor, limb);
    if (!action_count) return std::nullopt;
    auto& dynamic_actions = inputs.dynamic_slot_actions[limb];
    dynamic_actions.reserve(*action_count);
    for (std::size_t index = 0; index < *action_count; ++index) {
      const auto action = VS::Actors::LiveActorLimbAction(&actor, limb, index);
      if (!action) return std::nullopt;
      dynamic_actions.push_back(action->action_id);
    }
  }
  inputs.resources = {.hp = stats.current_hp,
                      .max_hp = stats.max_hp,
                      .mp = stats.current_mp,
                      .max_mp = stats.max_mp,
                      .weapon_pp = stats.weapon.current_pp,
                      .statuses = static_cast<std::uint32_t>(stats.statuses)};
  return inputs;
}

std::expected<void, std::string> CaptureFrameRosterActorInputs(
    FrameRosterInputs& roster, const VS::Battle::Actor* actor) {
  if (actor == nullptr) return {};
  if (actor->id < 0 ||
      static_cast<std::size_t>(actor->id) >= kFrameActorSlots) {
    return std::unexpected("AI roster has an invalid actor ID");
  }
  if (actor->stats == nullptr) return {};

  const auto actor_id = static_cast<std::size_t>(actor->id);
  CaptureFrameRosterActorConditions(roster, actor_id, *actor->stats);
  const auto action_usability = CaptureFrameActionUsability(*actor);
  if (!action_usability) {
    return std::unexpected("AI roster could not capture limb action slots");
  }
  roster.target_action_usability[actor_id] = *action_usability;
  return {};
}

std::optional<FrameRosterInputs::TargetAi> CaptureFrameTargetAi(
    const VS::Battle::Ai::ActorAiState* state) {
  if (state == nullptr) return std::nullopt;
  FrameRosterInputs::TargetAi target;
  target.is_dead = state->is_dead;
  target.resource_status_restricted = state->resource_status_restricted;
  target.low_mp = state->low_mp;
  target.low_hp = state->low_hp;
  target.max_spell_cost = state->max_spell_cost;
  target.point_height = state->point_height;
  for (std::size_t peer = 0; peer < target.classifications.size(); ++peer) {
    target.classifications[peer] = state->relations[peer].classification;
  }
  return target;
}

std::expected<std::optional<FrameRosterInputs::TargetAi>, std::string>
CaptureRosterTargetAi(const FrameContext& frame, const ActorStateStore& states,
                      std::size_t slot) {
  const auto* source = frame.Actor(slot);
  if (const auto& binding = frame.actor_bindings[slot]) {
    const auto* owned = states.Find(binding->actor);
    if (owned != source) {
      return std::unexpected(
          "AI target capture requires its captured owned actor");
    }
    return CaptureFrameTargetAi(owned);
  }
  return CaptureFrameTargetAi(source);
}
}  // namespace

FrameRosterCapture CaptureLiveFrameRoster(const FrameContext& frame,
                                          const ActorStateStore& states) {
  static_assert(Actors::kSpawnActorSlots == kFrameActorSlots);
  static_assert(kFrameActorSlots == kBattleActorSlotCount);
  static_assert(std::size(VS::Battle::actors) >= kFrameActorSlots);
  FrameRosterSnapshot snapshot;
  auto& roster = snapshot.inputs;
  std::array<bool, kFrameActorSlots> seen{};
  const auto sources = Actors::CaptureLiveActorInstanceBindings();
  for (std::size_t slot = 0; slot < roster.enemy_classes.size(); ++slot) {
    const auto captured =
        CaptureFrameRosterActorInputs(roster, VS::Battle::actors[slot]);
    if (!captured) return std::unexpected(captured.error());
    const auto target = CaptureRosterTargetAi(frame, states, slot);
    if (!target) return std::unexpected(target.error());
    roster.target_ai[slot] = *target;
  }
  auto identity = sources[0].identity;
  auto* actor = sources[0].actor;
  while (actor != nullptr) {
    const auto slot = identity != Actors::SpawnedActor::kNone
                          ? Actors::LiveActorSlot(identity)
                          : std::optional<std::size_t>(actor->id);
    if (!slot || *slot >= seen.size() || seen[*slot]) {
      return std::unexpected("AI roster has a repeated or out-of-range slot");
    }
    seen[*slot] = true;
    roster.order.ids[roster.order.count++] = static_cast<std::uint8_t>(*slot);
    roster.actor_ids[*slot] = static_cast<std::int16_t>(actor->id);
    roster.command_states[*slot] = actor->command_state;
    roster.command_flags[*slot] = actor->command_flags;
    snapshot.bindings[*slot] = {.actor = actor, .identity = identity};
    identity = actor->next;
    if (identity == Actors::SpawnedActor::kNone) break;
    actor = Actors::ResolveLiveActorAllocation(identity);
    if (actor == nullptr) {
      return std::unexpected("AI roster has a retired successor");
    }
  }
  return snapshot;
}

FramePlanningCapture CaptureLiveFramePlanningActors() {
  FramePlanningActors snapshot;
  std::array<bool, kFrameActorSlots> seen{};
  const auto sources = Actors::CaptureLiveActorInstanceBindings();
  auto* actor = VS::Battle::actors[0];
  while (actor != nullptr) {
    if (snapshot.count >= snapshot.entries.size() || actor->id < 0 ||
        actor->id >= kBattleActorSlotCount || seen[actor->id]) {
      return std::unexpected(
          "planning simulation actor list is invalid or repeated");
    }
    seen[actor->id] = true;
    Actors::ActorInstanceBinding binding{.actor = actor};
    for (const auto& source : sources) {
      if (source.actor == actor) {
        binding = source;
        break;
      }
    }
    snapshot.entries[snapshot.count++] = {
        .binding = binding,
        .actor_id = static_cast<std::uint8_t>(actor->id),
        .skeleton = Actors::SkeletonSnapshot::CaptureLive(actor->id)};
    if (actor->next == Actors::SpawnedActor::kNone) break;
    actor = Actors::ResolveLiveActorInstance(actor->next);
    if (actor == nullptr) {
      return std::unexpected(
          "planning simulation actor list has a retired successor");
    }
  }
  return snapshot;
}

VS::Battle::Actor* ResolveLiveFramePlanningActor(
    const FramePlanningActor& captured) {
  auto* actor = captured.binding.actor;
  if (captured.binding.identity != Actors::SpawnedActor::kNone &&
      Actors::ResolveLiveActorInstance(captured.binding.identity) != actor) {
    return nullptr;
  }
  if (actor == nullptr || actor->id != captured.actor_id) return nullptr;
  return actor;
}

namespace {
bool IsCurrentRoomBinding(const RoomAiRuntime* source,
                          std::uint64_t generation) {
  if (source != nullptr) {
    return generation == source->RoomGeneration();
  }
  return generation == 0 ||
         generation == BattleRoomAiRuntime().RoomGeneration();
}
}  // namespace

bool FrameContext::RoomBindingIsCurrent() const {
  return IsCurrentRoomBinding(room_source, room_generation);
}

namespace {
// The frame's one entry for `actor_id` while its bound actor still holds the
// slot.
const FramePlanningActor* ResolveFramePlanningEntry(const FrameContext& frame,
                                                    unsigned actor_id) {
  if (actor_id >= kBattleActorSlotCount ||
      actor_id >= std::size(VS::Battle::actors) ||
      !frame.RoomBindingIsCurrent() || !frame.planning_actors) {
    return nullptr;
  }
  const auto& planning = *frame.planning_actors;
  if (planning.count > planning.entries.size()) return nullptr;
  const FramePlanningActor* captured = nullptr;
  for (std::size_t index = 0; index < planning.count; ++index) {
    const auto& entry = planning.entries[index];
    if (entry.actor_id != actor_id) continue;
    if (captured != nullptr) return nullptr;
    captured = &entry;
  }
  if (captured == nullptr) return nullptr;
  auto* actor = ResolveLiveFramePlanningActor(*captured);
  return actor != nullptr && actor == VS::Battle::actors[actor_id] ? captured
                                                                   : nullptr;
}
}  // namespace

VS::Battle::Actor* ResolveLiveFramePlanningActor(const FrameContext& frame,
                                                 unsigned actor_id) {
  const FramePlanningActor* captured =
      ResolveFramePlanningEntry(frame, actor_id);
  return captured != nullptr ? captured->binding.actor : nullptr;
}

const Actors::SkeletonSnapshot* ResolveLiveFramePlanningSkeleton(
    const FrameContext& frame, unsigned actor_id) {
  const FramePlanningActor* captured =
      ResolveFramePlanningEntry(frame, actor_id);
  return captured != nullptr ? &captured->skeleton : nullptr;
}

RoomAiState* FrameContext::RoomForMutation() const {
  if (!room || !RoomBindingIsCurrent() || room_source == nullptr ||
      room_source->PublishedState() == nullptr) {
    Core::Warnf("ai", "AI mutation lost its captured room");
    return nullptr;
  }
  return room_source->PublishedState();
}

void CaptureFrameRoomBinding(FrameContext& frame, const RoomAiRuntime& room) {
  frame.room = CaptureFrameRoomInputs(room.PublishedState());
  frame.room_source = &room;
  frame.room_generation = room.RoomGeneration();
}

ArenaOrbitState* FrameContext::ArenaForMutation() const {
  if (!arena_orbit || !RoomBindingIsCurrent() || arena_source == nullptr ||
      arena_source->Arena() != *arena_orbit ||
      arena_generation != arena_source->ArenaGeneration()) {
    Core::Warnf("ai", "AI mutation lost its captured arena");
    return nullptr;
  }
  return *arena_orbit;
}

void CaptureFrameArenaInputs(FrameContext& frame,
                             const SceneStateStore& scene) {
  frame.arena_orbit = scene.Arena();
  frame.arena_source = &scene;
  frame.arena_generation = scene.ArenaGeneration();
}

std::uint16_t FrameContext::TileFlagsAt(int x, int z) const {
  if (!tileFlags || static_cast<unsigned>(x) >= kNavigationGridSide ||
      static_cast<unsigned>(z) >= kNavigationGridSide) {
    Core::Errorf("ai", "AI tile flags require a map and valid tile (%d,%d)", x,
                 z);
    std::abort();
  }
  return (*tileFlags)[static_cast<std::size_t>(z)][static_cast<std::size_t>(x)];
}

const Field::MovingPlatformQueryInputs& FrameContext::PlatformInputs() const {
  if (!moving_platforms) {
    Core::Errorf("ai", "AI platform query refused its captured inputs: %s",
                 moving_platforms.error().c_str());
    std::abort();
  }
  return *moving_platforms;
}

const FrameModelInputs* FrameContext::Model(int slot) const {
  if (slot < 0 || static_cast<std::size_t>(slot) >= models.size()) {
    Core::Errorf("ai", "AI model input slot is out of bounds: slot=%d", slot);
    return nullptr;
  }
  const auto& model = models[static_cast<std::size_t>(slot)];
  return model ? &*model : nullptr;
}

const FrameRosterSnapshot& FrameContext::Roster() const {
  if (!roster) {
    Core::Errorf("ai", "AI roster refused its captured inputs: %s",
                 roster.error().c_str());
    std::abort();
  }
  if (roster->inputs.order.count > roster->inputs.order.ids.size()) {
    Core::Errorf("ai", "AI roster exceeds its captured actor slots");
    std::abort();
  }
  return *roster;
}

const FrameRosterInputs& FrameContext::RosterInputs() const {
  return Roster().inputs;
}

FrameBattleActorBinding::FrameBattleActorBinding(const FrameContext& frame,
                                                 std::size_t slot)
    : room_source_(frame.room_source),
      room_generation_(frame.room_generation),
      slot_(slot) {
  Require(slot < kFrameActorSlots,
          "AI battle binding requires a slot inside the roster");
  source_ = frame.Roster().bindings[slot];
}

namespace {
VS::Battle::Actor* ResolveBattleActorSource(
    const Actors::ActorInstanceBinding& source, std::size_t slot) {
  if (source.identity != Actors::SpawnedActor::kNone) {
    const auto* current = Actors::ResolveLiveActorAllocation(source.identity);
    if (current == nullptr || current != source.actor) {
      Core::Debugf("ai", "AI battle actor binding has retired: slot=%zu", slot);
      return nullptr;
    }
    const auto components = Actors::LiveActorComponents(source.identity);
    if (!components || current->stats != components->stats) {
      Core::Debugf("ai", "AI battle actor lost its expected stats: slot=%zu",
                   slot);
      return nullptr;
    }
  }
  return source.actor;
}
}  // namespace

VS::Battle::Actor* FrameBattleActorBinding::Get() const {
  if (!IsCurrentRoomBinding(room_source_, room_generation_)) {
    Core::Debugf("ai", "AI battle actor belongs to a retired room: slot=%zu",
                 slot_);
    return nullptr;
  }
  return ResolveBattleActorSource(source_, slot_);
}

VS::Battle::Actor& FrameBattleActorBinding::RequireCurrent() const {
  auto* actor = Get();
  Require(actor != nullptr, "AI query requires its captured battle actor");
  return *actor;
}

ActorAiState* FrameContext::Actor(std::size_t slot) const {
  if (slot >= kFrameActorSlots) {
    Core::Errorf("ai", "AI query actor slot is out of bounds: slot=%zu", slot);
    return nullptr;
  }
  if (!RoomBindingIsCurrent()) {
    Core::Debugf("ai", "AI query actor belongs to a retired room: slot=%zu",
                 slot);
    return nullptr;
  }
  if (const auto& binding = actor_bindings[slot]) {
    auto* state = Actors::ResolveLiveActorAiBinding(*binding);
    if (state == nullptr && actors[slot] != nullptr) {
      Core::Debugf("ai", "AI query actor binding has retired: slot=%zu", slot);
    }
    return state;
  }
  return actors[slot];
}

namespace {
std::optional<Actors::ActorAiBinding> CaptureSourceOwner(
    const FrameContext& frame, ActorAiState* source) {
  for (std::size_t slot = 0; slot < kFrameActorSlots; ++slot) {
    if (frame.actors[slot] == source && frame.actor_bindings[slot]) {
      return frame.actor_bindings[slot];
    }
  }
  return Actors::CaptureLiveActorAiBindingForState(source);
}
}  // namespace

FrameActorBinding::FrameActorBinding(ActorAiState* source)
    : FrameActorBinding(nullptr, source) {}

FrameActorBinding::FrameActorBinding(const FrameContext& frame,
                                     ActorAiState* source)
    : FrameActorBinding(&frame, source) {}

FrameActorBinding::FrameActorBinding(const FrameContext* frame,
                                     ActorAiState* source)
    : room_source_(frame != nullptr ? frame->room_source
                                    : &BattleRoomAiRuntime()),
      room_generation_(frame != nullptr ? frame->room_generation
                                        : room_source_->RoomGeneration()),
      source_(source),
      owner_source_(source) {
  if (source == nullptr) return;
  override_ = CaptureLiveNavigationOverrideBinding(source);
  if (override_) owner_source_ = override_->parent;
  owner_ = frame != nullptr
               ? CaptureSourceOwner(*frame, owner_source_)
               : Actors::CaptureLiveActorAiBindingForState(owner_source_);
}

ActorAiState* FrameActorBinding::Get() const {
  if (source_ == nullptr) return nullptr;
  if (!IsCurrentRoomBinding(room_source_, room_generation_)) {
    Core::Debugf("ai", "AI actor source belongs to a retired room");
    return nullptr;
  }
  return ResolveSource();
}

ActorAiState* FrameActorBinding::ResolveSource() const {
  if (source_ == nullptr) return nullptr;
  if (owner_ && Actors::ResolveLiveActorAiBinding(*owner_) != owner_source_) {
    Core::Debugf("ai", "AI actor source owner has retired");
    return nullptr;
  }
  if (override_ &&
      ResolveLiveNavigationOverrideBinding(*override_) != source_) {
    return nullptr;
  }
  return source_;
}

ActorAiState& FrameActorBinding::RequireCurrent() const {
  auto* source = Get();
  Require(source != nullptr, "AI query requires its captured actor source");
  return *source;
}

const ActorAiState& FrameActorBinding::SourceForCapture() const {
  const auto* source = ResolveSource();
  Require(source != nullptr, "AI query requires its captured actor source");
  return *source;
}

std::optional<const Actors::ActorRecord*> FrameActorBinding::ExpectedBody()
    const {
  if (!owner_) return std::nullopt;
  const auto components = Actors::LiveActorComponents(owner_->actor);
  if (!components) {
    Core::Errorf("ai", "AI primary model capture lost its actor");
    std::abort();
  }
  return components->body;
}

const ModelStatePrefix* FrameActorBinding::ModelForCapture() const {
  const auto* model = SourceForCapture().model;
  if (model != nullptr) {
    const auto expected = ExpectedBody();
    Require(!expected || reinterpret_cast<const Actors::ActorRecord*>(model) ==
                             *expected,
            "AI primary model is not its published body");
  }
  return model;
}

std::optional<bool> FrameActorBinding::CaptureFlightFlag() const {
  const auto* model = ModelForCapture();
  return model != nullptr ? std::optional(model->flies != 0) : std::nullopt;
}

std::optional<FrameAiFacingInputs> FrameActorBinding::CaptureFacing() const {
  const auto* model = ModelForCapture();
  if (model == nullptr) return std::nullopt;
  const auto& instance = *reinterpret_cast<const Actors::ModelInstance*>(model);
  return FrameAiFacingInputs{.flies = model->flies != 0,
                             .facing = instance.facing,
                             .look_yaw = instance.look_yaw};
}

FrameAiModelCapture FrameActorBinding::CaptureModel() const {
  const auto& source = SourceForCapture();
  return CaptureAiModelInputs(source.model, ExpectedBody());
}

std::optional<Actors::MotionVector> FrameActorBinding::CapturePositionLink()
    const {
  return CaptureLinkedValue<Actors::MotionVector>(
      SourceForCapture().native_pointer60);
}

std::optional<std::uint32_t> FrameActorBinding::CaptureTileLink() const {
  return CaptureLinkedValue<std::uint32_t>(SourceForCapture().native_pointer64);
}

const VS::Battle::ActorStats* FrameActorBinding::DirectStatsForCapture() const {
  const auto* stats = SourceForCapture().stats;
  if (stats != nullptr && owner_) {
    const auto components = Required(Actors::LiveActorComponents(owner_->actor),
                                     "AI direct stats capture lost its actor");
    Require(stats == components.stats,
            "AI direct stats are not its published component");
  }
  return stats;
}

const VS::Battle::Actor* FrameActorBinding::BattleActorForCapture() const {
  auto* actor = reinterpret_cast<VS::Battle::Actor*>(SourceForCapture().actor);
  if (actor != nullptr && owner_) {
    const auto slot = Required(Actors::LiveActorSlot(owner_->actor),
                               "AI primary battle actor lost its slot");
    actor = ResolveBattleActorSource({actor, owner_->actor}, slot);
    Require(actor != nullptr,
            "AI primary battle actor is not its published source");
  }
  return actor;
}

Actors::ActorRecord* FrameActorBinding::ModelForMutation() const {
  auto& source = RequireCurrent();
  static_cast<void>(ModelForCapture());
  return reinterpret_cast<Actors::ActorRecord*>(source.model);
}

VS::Battle::Actor* FrameActorBinding::BattleActorForMutation() const {
  auto& source = RequireCurrent();
  static_cast<void>(BattleActorForCapture());
  return reinterpret_cast<VS::Battle::Actor*>(source.actor);
}

const FrameActorInputs* FrameContext::ActorInputs(std::size_t slot) const {
  if (slot >= actor_inputs.size()) {
    Core::Errorf("ai", "AI actor input slot is out of bounds: slot=%zu", slot);
    return nullptr;
  }
  const auto& input = actor_inputs[slot];
  return input ? &*input : nullptr;
}

const FrameActorGeometryInputs& FrameContext::Geometry(std::size_t slot) const {
  if (slot >= actor_geometry.size()) {
    Core::Errorf("ai", "AI geometry slot is out of bounds: slot=%zu", slot);
    std::abort();
  }
  return actor_geometry[slot];
}

const FrameAiModelInputs* FrameContext::AiModel(std::size_t slot) const {
  const auto& input = Geometry(slot).model;
  if (!input) {
    Core::Errorf("ai", "AI model input refused: slot=%zu %s", slot,
                 input.error().c_str());
    std::abort();
  }
  const auto& model = *input;
  return model ? &*model : nullptr;
}

const Actors::MotionVector* FrameContext::PositionLink(std::size_t slot) const {
  const auto& position = Geometry(slot).position;
  return position ? &*position : nullptr;
}

const std::uint32_t* FrameContext::TileLink(std::size_t slot) const {
  const auto& tile = Geometry(slot).tile;
  return tile ? &*tile : nullptr;
}

void RefreshLiveFrameActorInputs(FrameContext& frame, std::size_t slot) {
  if (!frame.RoomBindingIsCurrent() || slot >= frame.actor_inputs.size()) {
    Core::Errorf("ai",
                 "AI actor inputs require a current room and valid slot: "
                 "slot=%zu",
                 slot);
    std::abort();
  }
  frame.actor_inputs[slot] = CaptureFrameActorInputs(frame.Actor(slot));
}

void RefreshFrameTileFlags(FrameContext& frame, const RoomAiRuntime& room) {
  if (!frame.RoomBindingIsCurrent() ||
      (frame.room_source != nullptr && frame.room_source != &room)) {
    Core::Errorf("ai", "AI tile flags require the captured current room owner");
    std::abort();
  }
  const auto* flags = room.TileFlags();
  frame.tileFlags = Field::CaptureTerrainCells(flags ? flags->data() : nullptr);
}

void RefreshLiveFrameRoomInputs(FrameContext& frame) {
  if (!frame.RoomBindingIsCurrent() || frame.room_source == nullptr) {
    Core::Errorf("ai", "AI room inputs require a captured current room owner");
    std::abort();
  }
  frame.room = CaptureFrameRoomInputs(frame.room_source->PublishedState());
}

void RefreshLiveFrameTargetAi(FrameContext& frame,
                              const ActorStateStore& states) {
  if (!frame.RoomBindingIsCurrent()) {
    Core::Errorf("ai", "AI target inputs cannot refresh a retired context");
    std::abort();
  }
  if (!frame.roster) return;
  auto& target_ai = frame.roster->inputs.target_ai;
  for (std::size_t slot = 0; slot < target_ai.size(); ++slot) {
    const auto target = CaptureRosterTargetAi(frame, states, slot);
    if (!target) {
      Core::Errorf("ai", "AI target refresh refused: %s",
                   target.error().c_str());
      std::abort();
    }
    target_ai[slot] = *target;
  }
}

void CaptureLiveFrameActorBindings(FrameContext& frame,
                                   const ActorStateStore& states) {
  const auto& room_owner = BattleRoomAiRuntime();
  const auto generation = room_owner.RoomGeneration();
  if ((frame.room_source != nullptr && frame.room_source != &room_owner) ||
      (frame.room_generation != 0 && frame.room_generation != generation)) {
    Core::Errorf("ai", "AI query capture cannot reuse a retired room context");
    std::abort();
  }
  frame.room_generation = generation;
  static_assert(std::size(frame.actors) == kFrameActorSlots);
  const auto sources = Actors::CaptureLiveActorInstanceBindings();
  for (std::size_t slot = 0; slot < kFrameActorSlots; ++slot) {
    const auto owner = sources[slot].identity;
    auto& binding = frame.actor_bindings[slot];
    auto* caller_state = binding ? nullptr : frame.actors[slot];
    binding = Actors::CaptureLiveActorAiBinding(owner);
    if (owner != Actors::SpawnedActor::kNone && !binding) {
      Core::Errorf("ai", "AI query capture lost its actor owner: slot=%zu",
                   slot);
      std::abort();
    }
    if (binding) {
      auto* owned = states.Find(owner);
      if (owned != Actors::ResolveLiveActorAiBinding(*binding)) {
        Core::Errorf(
            "ai", "AI query capture requires its actor store: slot=%zu", slot);
        std::abort();
      }
      frame.actors[slot] = owned;
    } else {
      frame.actors[slot] = caller_state;
    }
  }
}

namespace {
void CaptureLiveFrameActors(FrameContext& frame,
                            const ActorStateStore& states) {
  CaptureLiveFrameActorBindings(frame, states);
  for (std::size_t slot = 0; slot < kFrameActorSlots; ++slot) {
    const auto& binding = frame.actor_bindings[slot];
    frame.actor_inputs[slot] = CaptureFrameActorInputs(frame.actors[slot]);
    std::optional<const Actors::ActorRecord*> expected_body;
    if (binding) {
      const auto components = Actors::LiveActorComponents(binding->actor);
      if (!components) {
        Core::Errorf("ai", "AI geometry capture lost its actor: slot=%zu",
                     slot);
        std::abort();
      }
      expected_body = components->body;
    }
    frame.actor_geometry[slot] =
        CaptureFrameActorGeometryInputs(frame.actors[slot], expected_body);
  }
}
}  // namespace

int CaptureFrameRoomNavigationInputs(FrameContext& frame,
                                     const RoomAiRuntime& room_owner) {
  static_assert(kNavigationGridSide == Field::kTerrainGridSide);
  static_assert(kTerrainRegionCells ==
                static_cast<std::size_t>(kNavigationGridSide) *
                    kNavigationGridSide);
  CaptureFrameRoomBinding(frame, room_owner);
  const auto* heights = room_owner.TerrainHeights();
  frame.heightMap =
      Field::CaptureTerrainCells(heights ? heights->data() : nullptr);
  RefreshFrameTileFlags(frame, room_owner);
  const RoomAiTables* tables = room_owner.NavigationTables();
  WorkingStateSource source;
  if (tables) source.blocked_directions = tables->blocked_directions;
  if (const auto* room = room_owner.PublishedState()) {
    std::array<std::uint8_t, kRoomExtentBytes> extent{};
    static_assert(sizeof room->collision_extent == extent.size());
    memcpy(extent.data(), room->collision_extent.data(), extent.size());
    source.room_extent = extent;
  }
  WorkingStateWindow window = CacheActorAiWorkingState(source);
  frame.terrainRegions = std::move(window.terrain_regions);
  frame.area_routes.reset();
  frame.patrol_routes.reset();
  frame.waypoints.reset();
  frame.route_gate_ends.reset();
  if (tables) {
    auto& routes = frame.area_routes.emplace();
    for (std::size_t index = 0; index < routes.size(); ++index) {
      const std::uint32_t word = tables->routes[index];
      routes[index] = {static_cast<std::uint16_t>(word),
                       static_cast<std::uint16_t>(word >> kRouteEndpointShift)};
    }
    frame.patrol_routes = tables->patrol_routes;
    frame.waypoints = tables->waypoints;
    frame.route_gate_ends = tables->gate_ends;
  }
  frame.roomBounds = window.room_bounds;
  return static_cast<int>(frame.roomBounds);
}

int CaptureLiveActorAiQueryInputs(FrameContext& frame,
                                  const ActorStateStore& states) {
  const auto& room_owner = BattleRoomAiRuntime();
  const auto generation = room_owner.RoomGeneration();
  if ((frame.room_source != nullptr && frame.room_source != &room_owner) ||
      (frame.room_generation != 0 && frame.room_generation != generation)) {
    Core::Errorf("ai", "AI query capture cannot reuse a retired room context");
    std::abort();
  }
  frame.room_generation = generation;
  frame.frame_tick_budget = VS::Battle::Ai::frameTickBudget;
  frame.second_perception_target = VS::Battle::Ai::secondPerceptionTarget;
  frame.candidate_engaged_this_update =
      VS::Battle::Ai::candidateEngagedThisUpdate;
  CaptureLiveFrameActors(frame, states);
  CaptureFrameRoomNavigationInputs(frame, room_owner);
  memcpy(frame.directions, VS::Battle::Ai::directionDeltas.data(),
         sizeof frame.directions);
  std::copy_n(VS::Battle::Ai::routeStepDirections.begin(),
              frame.route_step_directions.size(),
              frame.route_step_directions.begin());
  frame.moving_platforms = Field::CaptureLiveMovingPlatformQueryInputs();
  frame.models = CaptureLiveFrameModelInputs();
  frame.gimmicks = CaptureLiveFrameGimmickInputs();
  frame.player_battle_position = CaptureLivePlayerBattlePosition();
  frame.roster = CaptureLiveFrameRoster(frame, states);
  frame.planning_actors = CaptureLiveFramePlanningActors();
  frame.action_queue = CaptureLiveActionQueueInputs();
  CaptureFrameArenaInputs(frame, LiveSceneStateStore());
  CaptureLiveEngagedListInputs(frame);
  return static_cast<int>(frame.roomBounds);
}

// decomp: BATTLE.PRG func_800E65DC (src/BATTLE/BATTLE.PRG/7DDDC.s:14).
int CacheLiveActorAiWorkingState(FrameContext& frame,
                                 const ActorStateStore& states) {
  const int bounds = CaptureLiveActorAiQueryInputs(frame, states);
  frame.randomState =
      static_cast<std::uint32_t>(VS::Battle::Ai::savedMovementRandomState);
  return bounds;
}

// decomp: BATTLE.PRG func_800E511C; stages at 0x800F16BC (7C7E0.s:108).
void RunLiveActorAiUpdateStages() {
  LiveActorAiFrame frame(BattleRoomAiRuntime(), LiveActorStateStore());
  if (RunActorAiUpdateStages(frame) ==
      FrameUpdateResult::kMissingRoomOrActors) {
    VS::Core::Errorf("ai",
                     "AI update requires a room and the linked actor list");
    abort();
  }
}

// decomp: BATTLE.PRG func_800E4358 (src/BATTLE/BATTLE.PRG/6E4CCShared.h:477).
void TickLiveActorDecisionTimers(VS::Battle::Ai::PerceptionUpdateView* view) {
  VS::Battle::Ai::ActorAiState* state = AsActorAiState(view);
  DecisionTimers timers{state->decision_delay, state->min_action_delay};
  TickActorDecisionTimers(timers);
  state->decision_delay = timers.decision_delay;
  state->min_action_delay = timers.min_action_delay;
}

// decomp: BATTLE.PRG func_800E6828 (src/BATTLE/BATTLE.PRG/7DDDC.s:165).
void InitializeLiveActorLocomotionMode(VS::Battle::Ai::AiCreationView* view) {
  VS::Battle::Ai::ActorAiState* state = AsActorAiState(view);
  LocomotionState locomotion{state->locomotion_flags, state->movement_flags,
                             state->locomotion_mode};
  InitializeActorLocomotionMode(locomotion);
  state->movement_flags = locomotion.movement_flags;
  state->locomotion_mode = locomotion.mode;
}

void SetActorAiVerticalMovementSteps(ActorAiState& state,
                                     std::int64_t walk_step,
                                     std::int64_t run_step) {
  VerticalMovementSteps steps;
  SetActorVerticalMovementSteps(steps, walk_step, run_step);
  state.walk_step = steps.walk_step;
  state.run_step = steps.run_step;
  state.max_range = steps.max_range;
}

// decomp: BATTLE.PRG func_800E685C (src/BATTLE/BATTLE.PRG/7DDDC.s:182).
void SetLiveActorVerticalMovementSteps(int actor_id, std::int64_t walk_step,
                                       std::int64_t run_step) {
  if (static_cast<unsigned>(actor_id) >= kFrameActorSlots) {
    VS::Core::Errorf("ai", "Vertical movement steps for invalid actor %d",
                     actor_id);
    abort();
  }
  ActorAiState* state = LiveActorStateStore().Find(
      Actors::LiveActorIdentityAt(static_cast<std::size_t>(actor_id)));
  if (state == nullptr) return;
  SetActorAiVerticalMovementSteps(*state, walk_step, run_step);
}

NavigationDirectionCodes LiveDirectionCodes(const FrameContext& frame) {
  NavigationDirectionCodes codes{};
  std::memcpy(codes.data(), frame.directions, codes.size());
  return codes;
}

bool LiveHasRoomData(const FrameContext& frame) {
  return frame.area_routes.has_value();
}

std::optional<std::uint8_t> LiveTerrainRegionCell(FrameContext& frame, int x,
                                                  int z) {
  if (!frame.terrainRegions) return std::nullopt;
  const std::uint8_t* cell = FindTerrainRegionCell(frame, x, z);
  if (cell == nullptr) return std::nullopt;
  return *cell;
}

std::optional<RoomTileBounds> LiveRoomTileBounds(const FrameContext& frame) {
  if (!frame.room) return std::nullopt;
  return frame.room->bounds;
}
}  // namespace VS::Battle::Ai
