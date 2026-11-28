// Hand-maintained (tools/port/owned.csv).
#include "Field/ActorCollisionLive.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "Actors/ActorMotionLive.hpp"
#include "Actors/ActorMovementLive.hpp"
#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/ModelInstance.hpp"
#include "Core/Log.hpp"
#include "Core/Math/ScalarMath.hpp"
#include "Field/ActorCollision.hpp"
#include "Field/CollisionMap.hpp"
#include "Field/CollisionMapLive.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/InteractionTargetLive.hpp"
#include "Field/PlatformPlacement.hpp"
#include "Legacy/Psx.hpp"

using VS::Core::Gte::SVECTOR;

namespace VS::Field {
namespace {
using Actors::LiveMotionVector;
using Actors::LiveSvector;
constexpr std::size_t kActorSlots = std::size(VS::Actors::actorRecords);
static_assert(kActorSlots == kCollisionActorSlots);
constexpr std::uint8_t kThreeBits = 0x7;
constexpr std::uint8_t kFourBits = 0xF;

template <typename Value>
Value& Required(Value* value, const char* what) {
  if (value == nullptr) {
    VS::Core::LogError("field.collision", "Actor collision requires {}", what);
    std::abort();
  }
  return *value;
}

template <typename Value>
const Value& RequiredInput(const std::expected<Value, std::string>& input) {
  if (!input) {
    VS::Core::LogError("field.collision", "Actor collision input: {}",
                       input.error());
    std::abort();
  }
  return *input;
}

CollisionActor LoadRecord(const VS::Actors::ActorRecord& record,
                          std::int32_t table_index) {
  const auto& instance = record.instance;
  return CollisionActor{
      .table_index = table_index,
      .skipped = instance.is_skipped != 0,
      .movement_pending = instance.movement_pending != 0,
      .movement_mode = instance.movement_mode,
      .locomotion_state = instance.locomotion_state,
      .motion_locked = instance.motion_locked != 0,
      .weapon_drawn = instance.weapon_drawn != 0,
      .reaction_state = instance.reaction_state,
      .pose_state = instance.pose_state,
      .support_layer = instance.support_layer,
      .slot = instance.slot,
      .attach_bone = instance.attach_bone,
      .position = LiveMotionVector(instance.position),
      .root_motion = LiveMotionVector(instance.root_motion),
      .tile_x = instance.current_tile_x,
      .tile_layer = instance.current_tile_layer,
      .tile_z = instance.current_tile_z,
      .is_carrying = record.is_carrying != 0,
      .bypass_actor_collision = record.bypass_actor_collision != 0,
      .bypass_terrain_collision = record.bypass_terrain_collision != 0,
      .ignored_by_collision = record.ignored_by_collision != 0,
      .wall_contact = record.wall_contact != 0,
      .on_ledge = record.on_ledge != 0,
      .was_on_ledge = record.was_on_ledge != 0,
      .animation_locked = record.animation_locked != 0,
      .support_gimmick = record.support_gimmick,
      .route_target = LiveMotionVector(record.route_target),
      .collision_radius = record.collision_radius,
      .occupancy_radius = record.occupancy_radius,
      .occupancy_height = record.occupancy_height,
      .model_id = record.model_id,
      .ledge_height = record.ledge_height,
      .platform_offset_x = record.platform_offset_x,
      .platform_offset_z = record.platform_offset_z,
      .platform_anchor = LiveMotionVector(record.platform_anchor),
      .terrain_facing = record.terrain_facing,
      .move_facing = record.move_facing,
      .turn_direction = record.turn_state.direction,
      .turn_distance = record.turn_state.distance};
}

// The fields the collision rules change.
void StoreRecord(const CollisionActor& actor, VS::Actors::ActorRecord& record) {
  auto& instance = record.instance;
  instance.movement_pending = actor.movement_pending ? 1 : 0;
  instance.movement_mode = actor.movement_mode & kThreeBits;
  instance.locomotion_state = actor.locomotion_state & kThreeBits;
  instance.support_layer = actor.support_layer & kFourBits;
  instance.position = LiveSvector(actor.position);
  instance.root_motion = LiveSvector(actor.root_motion);
  record.bypass_terrain_collision = actor.bypass_terrain_collision ? 1 : 0;
  record.wall_contact = actor.wall_contact ? 1 : 0;
  record.on_ledge = actor.on_ledge ? 1 : 0;
  record.was_on_ledge = actor.was_on_ledge ? 1 : 0;
  record.platform_offset_x = actor.platform_offset_x;
  record.platform_offset_z = actor.platform_offset_z;
  record.terrain_facing = actor.terrain_facing;
  record.move_facing = actor.move_facing;
}

SupportSample ToSupportSample(int mode) {
  switch (mode) {
    case static_cast<int>(SupportSample::kFloor):
      return SupportSample::kFloor;
    case static_cast<int>(SupportSample::kBelowReference):
      return SupportSample::kBelowReference;
    case static_cast<int>(SupportSample::kShadow):
      return SupportSample::kShadow;
    case static_cast<int>(SupportSample::kNoPlatforms):
      return SupportSample::kNoPlatforms;
    default:
      return SupportSample::kInterpolated;
  }
}

}  // namespace

ActorCollisionContext::ActorCollisionContext(CollisionRoomInputs room,
                                             CollisionActorBindings actors)
    : room_(std::move(room)), bindings_(std::move(actors)) {
  RefreshActorInputs();
}

bool ActorCollisionContext::SameRoom() const {
  return bindings_.room_generation == LiveInteractionTargetDomain().generation;
}

std::int32_t ActorCollisionContext::TableIndex(
    const Actors::ActorRecord* record) const {
  for (std::size_t index = 0; index < bindings_.actors.size(); ++index) {
    if (bindings_.actors[index].record == record) {
      return static_cast<std::int32_t>(index);
    }
  }
  return -1;
}

Actors::ActorRecord* ActorCollisionContext::BoundRecord(
    std::int32_t index) const {
  if (index < 0 || static_cast<std::size_t>(index) >= bindings_.actors.size()) {
    return nullptr;
  }
  const auto& binding = bindings_.actors[static_cast<std::size_t>(index)];
  if (binding.record == nullptr) return nullptr;
  if (!SameRoom()) {
    VS::Core::LogWarn("field.collision",
                      "Actor collision binding belongs to a retired room");
    return nullptr;
  }
  if (binding.identity != Actors::SpawnedActor::kNone) {
    const auto components = Actors::LiveActorComponents(binding.identity);
    if (Actors::ResolveLiveActorInstance(binding.identity) == nullptr ||
        !components ||
        (components->body != binding.record &&
         components->second_body != binding.record)) {
      VS::Core::LogWarn("field.collision",
                        "Actor collision binding lost its owner in slot {}",
                        index);
      return nullptr;
    }
  }
  return binding.record;
}

void ActorCollisionContext::RefreshActorInputs() {
  if (!SameRoom()) {
    VS::Core::LogError("field.collision",
                       "Cannot refresh actor collision after room teardown");
    std::abort();
  }
  for (std::size_t index = 0; index < actors_.size(); ++index) {
    const auto* record = BoundRecord(static_cast<std::int32_t>(index));
    actors_[index] = record == nullptr
                         ? std::nullopt
                         : std::optional<CollisionActor>{LoadRecord(
                               *record, static_cast<std::int32_t>(index))};
  }
}

bool ActorCollisionContext::IsCurrentActor(
    const Actors::ActorRecord* record) const {
  if (record == nullptr || !SameRoom()) return false;
  const auto index = TableIndex(record);
  return index < 0 || BoundRecord(index) == record;
}

void ActorCollisionContext::RefreshRoomInputs(CollisionRoomInputs room) {
  if (!SameRoom()) {
    VS::Core::LogError("field.collision",
                       "Cannot refresh collision inputs after room teardown");
    std::abort();
  }
  room_ = std::move(room);
}

std::optional<GimmickSupportState> ActorCollisionContext::GimmickState(
    std::int32_t slot) const {
  if (slot < 0 || static_cast<std::size_t>(slot) >= room_.gimmicks.size()) {
    return std::nullopt;
  }
  return room_.gimmicks[static_cast<std::size_t>(slot)];
}

std::optional<CollisionCellRef> ActorCollisionContext::CellAt(
    std::int16_t world_x, std::int16_t world_z, std::int32_t layer) const {
  const auto& cells = RequiredInput(room_.cells);
  std::span<const std::uint32_t> platforms;
  if (!cells.empty() && layer >= kPlatformCollisionLayer) {
    platforms = RequiredInput(room_.platform_cells);
  }
  return FindCollisionCellAtPosition(
      {.map = room_.map, .room = cells, .platforms = platforms}, world_x,
      world_z, layer);
}

std::optional<std::uint32_t> ActorCollisionContext::CellWord(
    CollisionCellRef cell) const {
  const auto& cells = RequiredInput(cell.source == CollisionCellSource::kRoom
                                        ? room_.cells
                                        : room_.platform_cells);
  if (cell.index >= cells.size()) return std::nullopt;
  return cells[cell.index];
}

std::int16_t ActorCollisionContext::FloorHeight(std::int32_t x,
                                                std::int32_t z) const {
  return RequiredInput(room_.heights).FloorHeight(x, z);
}

std::int16_t ActorCollisionContext::InterpolatedFloorHeight(
    std::int32_t x, std::int32_t z) const {
  return RequiredInput(room_.heights).SmoothFloorHeight(x, z);
}

std::int16_t ActorCollisionContext::CeilingHeight(std::int32_t x,
                                                  std::int32_t z) const {
  return RequiredInput(room_.heights).CeilingHeight(x, z);
}

GimmickSupport ActorCollisionContext::SupportingGimmick(std::int32_t tile_x,
                                                        std::int32_t tile_z) {
  const auto support = GimmickSupportHeight(room_.gimmicks, tile_x, tile_z);
  support_gimmick_ = support.gimmick_index;
  return support;
}

std::int32_t ActorCollisionContext::GimmickSupportBelow(
    std::int32_t tile_x, std::int32_t tile_z,
    std::int32_t reference_height) const {
  return GimmickSupportHeightBelow(room_.gimmicks, tile_x, tile_z,
                                   reference_height);
}

PlatformContactHeight ActorCollisionContext::PlatformContactAt(
    PlatformProbe probe) {
  return QueryPlatformContact(probe, 0);
}

PlatformContactHeight ActorCollisionContext::QueryPlatformContact(
    PlatformProbe probe, std::int32_t mode) {
  support_platform_ = MovingPlatformContactHeight(VisiblePlatforms(), probe,
                                                  mode, search_depth_);
  return support_platform_;
}

std::optional<PlatformContact> ActorCollisionContext::VisiblePlatform(
    std::int32_t support_layer) const {
  return FindMovingPlatformById(RequiredInput(room_.platforms).View(),
                                support_layer);
}

std::vector<PlatformContact> ActorCollisionContext::VisiblePlatforms() const {
  const auto& inputs = RequiredInput(room_.platforms);
  std::vector<PlatformContact> contacts;
  for (std::size_t index = 0; index < inputs.platforms.size(); ++index) {
    if (const auto contact = FindMovingPlatformById(
            inputs.View(), static_cast<int>(index) + kPlatformCollisionLayer)) {
      contacts.push_back(*contact);
    }
  }
  return contacts;
}

std::uint8_t ActorCollisionContext::TileSurfaceId(std::uint32_t surface) const {
  return surface < room_.surface_ids.size() ? room_.surface_ids[surface] : 0;
}

std::optional<CollisionActor> ActorCollisionContext::Actor(
    std::size_t index) const {
  return actors_.at(index);
}

void ActorCollisionContext::StoreActor(const CollisionActor& actor) {
  auto* record = BoundRecord(actor.table_index);
  if (record == nullptr) {
    VS::Core::LogWarn("field.collision",
                      "Actor collision store refused slot {}",
                      actor.table_index);
    return;
  }
  StoreNamed(actor, *record);
}

CollisionActor ActorCollisionContext::LoadNamed(
    const Actors::ActorRecord& actor) const {
  const auto index = TableIndex(&actor);
  if (!SameRoom() || (index >= 0 && BoundRecord(index) != &actor)) {
    VS::Core::LogError("field.collision",
                       "Named collision actor lost its binding");
    std::abort();
  }
  return LoadRecord(actor, index);
}

void ActorCollisionContext::StoreNamed(const CollisionActor& actor,
                                       Actors::ActorRecord& record) {
  const auto index = TableIndex(&record);
  if (!SameRoom() || (index >= 0 && BoundRecord(index) != &record)) {
    VS::Core::LogError("field.collision",
                       "Named collision store lost its binding");
    std::abort();
  }
  StoreRecord(actor, record);
  if (index >= 0) actors_.at(static_cast<std::size_t>(index)) = actor;
}

std::optional<GimmickTile> ActorCollisionContext::SupportGimmickTile(
    std::uint8_t slot) const {
  if (slot >= room_.gimmicks.size()) return std::nullopt;
  const auto& gimmick = room_.gimmicks[slot];
  if (!gimmick) return std::nullopt;
  return GimmickTile{.x = static_cast<std::int8_t>(gimmick->tile_x),
                     .z = static_cast<std::int8_t>(gimmick->tile_z)};
}

void ActorCollisionContext::UpdatePlatformContact(std::int32_t actor_index,
                                                  std::int32_t mode) {
  auto* record = BoundRecord(actor_index);
  if (record == nullptr) {
    VS::Core::LogWarn("field.collision",
                      "Platform contact update refused slot {}", actor_index);
    return;
  }
  Actors::UpdateActorPlatformContactWithContext(*this, record, mode);
  RefreshActorInputs();
}

std::uint32_t ActorCollisionContext::ProbeCellWord() const {
  return probe_.cell ? CellWord(*probe_.cell).value_or(kAbsentCellWord)
                     : kAbsentCellWord;
}

std::int32_t ActorCollisionContext::TileSupportHeight(std::int32_t x,
                                                      std::int32_t z) const {
  return ResolveActorSupportHeight(InterpolatedFloorHeight(x, z),
                                   room_.gimmicks, x, z);
}

std::int32_t ActorCollisionContext::PlatformCount() const {
  return static_cast<std::int32_t>(RequiredInput(room_.platform_cells).size());
}

std::int32_t ActorCollisionContext::PlatformBounceFrame(
    std::int32_t index) const {
  const auto& platforms = RequiredInput(room_.platforms).platforms;
  if (index < 0 || index >= PlatformCount() ||
      static_cast<std::size_t>(index) >= platforms.size()) {
    VS::Core::LogWarn("field.collision", "Bounce frame refused for platform {}",
                      index);
    return 0;
  }
  return platforms[static_cast<std::size_t>(index)].bounce_frame;
}

bool ActorCollisionContext::IsPointOnPlatform(std::int32_t layer,
                                              MotionVector point) const {
  return IsPointOnMovingPlatform(VisiblePlatforms(), layer, point.x, point.z);
}

ActorCollisionContext CaptureLiveActorCollisionContext() {
  CollisionActorBindings bindings;
  bindings.room_generation = LiveInteractionTargetDomain().generation;
  std::array<bool, kCollisionActorSlots> owned{};
  for (std::size_t slot = 0; slot < Actors::kSpawnActorSlots; ++slot) {
    const auto identity = Actors::LiveActorIdentityAt(slot);
    if (identity == Actors::SpawnedActor::kNone) continue;
    const auto components = Actors::LiveActorComponents(identity);
    const auto definition = Actors::LiveActorDefinition(identity);
    if (!components || !definition) {
      VS::Core::LogError("field.collision",
                         "Published actor {} has no collision components",
                         slot);
      std::abort();
    }
    const auto bind = [&](Actors::ActorRecordPart part,
                          Actors::ActorRecord* record) {
      const auto index = Actors::ActorPartRecordSlot(slot, part);
      if (index >= bindings.actors.size()) {
        if (record == nullptr) return;
        VS::Core::LogError(
            "field.collision",
            "Actor {} collision component exceeds the model slots", slot);
        std::abort();
      }
      owned[index] = true;
      if (record == nullptr) return;
      auto& target = bindings.actors[index];
      if (target.record != nullptr) {
        VS::Core::LogError("field.collision",
                           "Multiple actor components claim collision slot {}",
                           index);
        std::abort();
      }
      target = {.record = record, .identity = identity};
    };
    const auto resources = definition->Resources();
    if (resources.model) bind(Actors::ActorRecordPart::kBody, components->body);
    if (resources.second_model) {
      bind(Actors::ActorRecordPart::kSecondBody, components->second_body);
    }
  }
  for (std::size_t slot = 0; slot < bindings.actors.size(); ++slot) {
    if (!owned[slot]) bindings.actors[slot].record = Actors::actorRecords[slot];
  }
  return ActorCollisionContext(CaptureLiveCollisionRoomInputs(),
                               std::move(bindings));
}

VS::Actors::ActorRecord* LiveFindActorOccupyingTile(ActorCollisionContext& host,
                                                    int tile_x, int tile_z,
                                                    int minimum_height,
                                                    int mode) {
  host.RefreshActorInputs();
  const std::optional<std::size_t> index =
      FindActorOccupyingTile(host, {.tile_x = tile_x,
                                    .tile_z = tile_z,
                                    .minimum_height = minimum_height,
                                    .mode = mode});
  return index ? host.BoundRecord(static_cast<std::int32_t>(*index)) : nullptr;
}

int LiveCheckPlatformActorObstruction(ActorCollisionContext& host, int layer,
                                      SVECTOR* point) {
  host.RefreshActorInputs();
  const MotionVector typed =
      LiveMotionVector(Required(point, "a platform point"));
  return CheckPlatformActorObstruction(host, layer, typed) ? 1 : 0;
}

int LiveCanActorHangFromLedge(ActorCollisionContext& host,
                              VS::Actors::ActorRecord* actor, SVECTOR* offset,
                              SVECTOR* motion) {
  host.RefreshActorInputs();
  VS::Actors::ActorRecord& record = Required(actor, "an actor");
  CollisionActor typed = host.LoadNamed(record);
  MotionVector typed_offset =
      LiveMotionVector(Required(offset, "a ledge offset"));
  MotionVector typed_motion = LiveMotionVector(Required(motion, "a motion"));
  const bool valid =
      CanActorHangFromLedge(host, typed, typed_offset, typed_motion);
  host.StoreNamed(typed, record);
  *offset = LiveSvector(typed_offset);
  *motion = LiveSvector(typed_motion);
  return valid ? 1 : 0;
}

int LiveHasActorLedgeSideSupport(ActorCollisionContext& host,
                                 VS::Actors::ActorRecord* actor) {
  host.RefreshActorInputs();
  const CollisionActor typed = host.LoadNamed(Required(actor, "an actor"));
  return HasActorLedgeSideSupport(host, typed) ? 1 : 0;
}

int LiveSampleActorSupportHeight(ActorCollisionContext& host,
                                 const SVECTOR* origin, int offset_x,
                                 int offset_z, int mode) {
  host.RefreshActorInputs();
  return SampleActorSupportHeight(
      host, LiveMotionVector(Required(origin, "an origin")), offset_x, offset_z,
      ToSupportSample(mode));
}

int LiveSampleSupportHeightAt(ActorCollisionContext& host, int x, int y, int z,
                              int offset_x, int offset_z, int mode) {
  host.RefreshActorInputs();
  const MotionVector origin{.x = Core::Math::WrapSigned16(x),
                            .y = Core::Math::WrapSigned16(y),
                            .z = Core::Math::WrapSigned16(z)};
  return SampleActorSupportHeight(host, origin, offset_x, offset_z,
                                  ToSupportSample(mode));
}

void LiveSampleActorCollisionPerimeter(ActorCollisionContext& host,
                                       VS::Actors::ActorRecord* actor,
                                       int diagonal) {
  host.RefreshActorInputs();
  VS::Actors::ActorRecord& record = Required(actor, "an actor");
  CollisionActor typed = host.LoadNamed(record);
  SampleActorCollisionPerimeter(host, typed, diagonal);
  host.StoreNamed(typed, record);
}

// The motion may be the actor's own root motion, so it is stored last.
void LiveApplyActorWallRepulsion(ActorCollisionContext& host,
                                 VS::Actors::ActorRecord* actor,
                                 SVECTOR* motion) {
  host.RefreshActorInputs();
  VS::Actors::ActorRecord& record = Required(actor, "an actor");
  CollisionActor typed = host.LoadNamed(record);
  MotionVector typed_motion = LiveMotionVector(Required(motion, "a motion"));
  ApplyActorWallRepulsion(host.Samples(), typed, typed_motion);
  host.StoreNamed(typed, record);
  *motion = LiveSvector(typed_motion);
}

int LiveResolveActorTerrainMotion(ActorCollisionContext& host,
                                  VS::Actors::ActorRecord* actor,
                                  SVECTOR* motion, int* result,
                                  int probe_only) {
  host.RefreshActorInputs();
  VS::Actors::ActorRecord& record = Required(actor, "an actor");
  int& climb = Required(result, "a result");
  CollisionActor typed = host.LoadNamed(record);
  MotionVector typed_motion = LiveMotionVector(Required(motion, "a motion"));
  const TerrainMotionResult resolved =
      ResolveActorTerrainMotion(host, typed, typed_motion, probe_only != 0);
  host.StoreNamed(typed, record);
  *motion = LiveSvector(typed_motion);
  if (resolved.climb) climb = *resolved.climb;
  return static_cast<int>(resolved.motion);
}

int LiveCalcActorLedgeOffset(ActorCollisionContext& host,
                             VS::Actors::ActorRecord* actor, SVECTOR* offset) {
  host.RefreshActorInputs();
  VS::Actors::ActorRecord& record = Required(actor, "an actor");
  CollisionActor typed = host.LoadNamed(record);
  MotionVector typed_offset =
      LiveMotionVector(Required(offset, "a ledge offset"));
  const bool valid = CalcActorLedgeOffset(host, typed, typed_offset);
  host.StoreNamed(typed, record);
  *offset = LiveSvector(typed_offset);
  return valid ? 1 : 0;
}
}  // namespace VS::Field
