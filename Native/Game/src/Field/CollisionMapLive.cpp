// Hand-maintained (tools/port/owned.csv).
#include "Field/CollisionMapLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/ModelInstance.hpp"
#include "Actors/Movement.hpp"
#include "Content/RoomNavigation.hpp"
#include "Core/Log.hpp"
#include "Field/Collision.hpp"
#include "Field/CollisionMap.hpp"
#include "Field/CollisionSampling.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/LoadedRoom.hpp"
#include "Field/PlatformPlacement.hpp"
#include "Field/PlatformPlacementLive.hpp"
#include "Legacy/Psx.hpp"

using VS::Core::Math::SVECTOR;

namespace {
using VS::Field::CollisionCellRef;
using VS::Field::CollisionCells;
using VS::Field::CollisionCellSource;
using VS::Field::CollisionHeightMap;
using VS::Field::GimmickSupportState;
using VS::Field::kGimmickSlotCount;
using VS::Field::kMovingPlatformCapacity;
using VS::Field::PlatformContact;

using VS::Content::RoomTileCell;

using PlatformCells = std::array<RoomTileCell, kMovingPlatformCapacity>;
using GimmickState = std::optional<GimmickSupportState>;
using GimmickStates = std::array<GimmickState, kGimmickSlotCount>;
using ActorRecordTable = decltype(VS::Actors::actorRecords);

constexpr std::size_t kActorSlotCount = std::tuple_size_v<ActorRecordTable>;
constexpr std::size_t kFirstRoomActor = 2;

static_assert(std::tuple_size_v<decltype(VS::Field::gimmickInstances)> ==
              kGimmickSlotCount);

// The room's platforms, or none when there are more than collision serves.
std::span<VS::Field::MovingPlatform> LivePlatformRecords() {
  const std::span<VS::Field::MovingPlatform> platforms =
      VS::Field::CurrentRoomPlatforms();
  if (platforms.size() > kMovingPlatformCapacity) {
    VS::Core::LogWarn("field.collision", "{} moving platforms refused",
                      platforms.size());
    return {};
  }
  return platforms;
}

// The room's tile cells, which the game changes in place: the room instance's
// copy of the records.
std::span<RoomTileCell> LiveRoomCells() {
  VS::Field::RoomInstance* const instance = VS::Field::CurrentRoomInstance();
  if (instance == nullptr) return {};
  return instance->room.navigation.tiles;
}

// The room's height samples; an empty map without a room or when its records
// were refused at load.
const CollisionHeightMap& LiveHeights() {
  static const CollisionHeightMap none;
  const VS::Field::RoomInstance* const instance =
      VS::Field::CurrentRoomInstance();
  if (instance == nullptr || !instance->heights) return none;
  return *instance->heights;
}

CollisionCells LiveCells(PlatformCells& platform_cells) {
  const auto platforms = LivePlatformRecords();
  for (std::size_t index = 0; index < platforms.size(); ++index) {
    platform_cells.at(index) = platforms[index].deck_cell;
  }
  return CollisionCells{
      .map = LiveHeights().Header(),
      .room = LiveRoomCells(),
      .platforms = std::span<const RoomTileCell>(platform_cells)
                       .first(platforms.size())};
}

RoomTileCell* CellPointer(std::optional<CollisionCellRef> cell) {
  if (!cell) return nullptr;
  if (cell->source == CollisionCellSource::kRoom) {
    return &LiveRoomCells()[cell->index];
  }
  return &LivePlatformRecords()[cell->index].deck_cell;
}

std::vector<PlatformContact> LiveVisiblePlatforms() {
  std::vector<PlatformContact> contacts;
  const auto records = LivePlatformRecords();
  for (std::size_t index = 0; index < records.size(); ++index) {
    const auto contact = VS::Field::FindLiveMovingPlatformById(
        static_cast<int>(index) + VS::Field::kPlatformCollisionLayer);
    if (contact) {
      contacts.push_back(*contact);
    }
  }
  return contacts;
}

GimmickStates LiveGimmicks() {
  GimmickStates states{};
  for (std::size_t slot = 0; slot < kGimmickSlotCount; ++slot) {
    const VS::Field::GimmickInstance* gimmick =
        VS::Field::gimmickInstances[slot];
    const auto identity = VS::Actors::LiveActorIdentityAt(slot);
    if (identity != VS::Actors::SpawnedActor::kNone) {
      const auto definition = VS::Actors::LiveActorDefinition(identity);
      const auto components = VS::Actors::LiveActorComponents(identity);
      if (!definition || !components) {
        VS::Core::LogError("field.collision",
                           "Published actor {} has no support components",
                           slot);
        std::abort();
      }
      if (definition->Resources().gimmick) gimmick = components->gimmick;
    }
    if (gimmick == nullptr) continue;
    states.at(slot) = GimmickSupportState{
        .skipped = gimmick->is_skipped != 0,
        .falling = gimmick->object_info.is_removed != 0,
        .motion_state = gimmick->motion_state,
        .tile_x = static_cast<std::uint8_t>(gimmick->tile_x),
        .tile_z = static_cast<std::uint8_t>(gimmick->tile_z),
        .mode = gimmick->mode,
        .x = gimmick->position_x,
        .y = gimmick->position_y,
        .z = gimmick->position_z,
        .motion_frame = gimmick->object_info.motion_frame,
        .bone_count = static_cast<std::uint8_t>(gimmick->bone_count)};
  }
  return states;
}

VS::Actors::ActorRecord* LiveActor(int actor_index, const char* caller) {
  if (actor_index < 0 ||
      static_cast<std::size_t>(actor_index) >= kActorSlotCount) {
    VS::Core::LogWarn("field.collision", "{} refused actor slot {}", caller,
                      actor_index);
    return nullptr;
  }
  return VS::Actors::actorRecords[actor_index];
}

class LiveActorCollisionFlags final : public VS::Field::ActorCollisionFlags {
 public:
  explicit LiveActorCollisionFlags(VS::Actors::ActorRecord* actor)
      : actor_(actor) {}

  [[nodiscard]] std::optional<VS::Field::CollisionBypass> Bypass(
      std::int32_t /*actor_index*/) const override {
    if (actor_ == nullptr) return std::nullopt;
    return VS::Field::CollisionBypass{
        .actor_collision = actor_->bypass_actor_collision != 0,
        .ignored = actor_->ignored_by_collision != 0};
  }

  void SetBypass(std::int32_t /*actor_index*/,
                 VS::Field::CollisionBypass bypass) override {
    actor_->bypass_actor_collision = bypass.actor_collision ? 1 : 0;
    actor_->ignored_by_collision = bypass.ignored ? 1 : 0;
  }

 private:
  VS::Actors::ActorRecord* actor_;
};

}  // namespace

namespace VS::Field {
CollisionRoomInputs CaptureLiveCollisionRoomInputs() {
  CollisionRoomInputs inputs;
  if (const RoomInstance* const instance = CurrentRoomInstance()) {
    inputs.heights = instance->heights;
    if (inputs.heights) inputs.map = inputs.heights->Header();
    const std::optional<Content::RoomCollision>& collision =
        instance->room.navigation.collision;
    const std::vector<RoomTileCell>& tiles = instance->room.navigation.tiles;
    if (tiles.size() !=
        (collision ? std::size_t{collision->columns} * collision->rows : 0)) {
      inputs.cells =
          std::unexpected("room collision cells do not match the grid");
    } else {
      inputs.cells = tiles;
    }
  }
  const auto records = LivePlatformRecords();
  auto platforms = CaptureLiveMovingPlatformQueryInputs();
  if (!platforms || records.size() != CurrentRoomPlatforms().size()) {
    inputs.platform_cells = std::unexpected(
        "platform collision cells are missing or exceed their capacity");
    inputs.platforms =
        std::unexpected(platforms ? "platform contacts exceed their capacity"
                                  : platforms.error());
  } else {
    std::vector<RoomTileCell> decks;
    decks.reserve(records.size());
    for (const MovingPlatform& platform : records) {
      decks.push_back(platform.deck_cell);
    }
    inputs.platform_cells = std::move(decks);
    inputs.platforms = std::move(platforms);
  }
  inputs.gimmicks = LiveGimmicks();
  inputs.surface_ids.assign(tileSurfaceIds.begin(), tileSurfaceIds.end());
  return inputs;
}

std::span<RoomTileCell> LiveRoomCollisionCells() { return LiveRoomCells(); }

int LiveCollisionMapDimensions(int /*unused*/) {
  return CollisionMapDimensions(LiveHeights().Header());
}

std::optional<CameraBounds> LiveRoomCameraBounds() {
  const VS::Field::RoomInstance* instance = VS::Field::CurrentRoomInstance();
  if (instance == nullptr) return std::nullopt;
  const auto& authored = instance->room.navigation.camera_bounds;
  const std::optional<CameraBounds> bounds = RoomCameraBounds(authored);
  if (authored && !bounds) {
    VS::Core::LogWarn("field.collision",
                      "Camera bounds ({}, {}) to ({}, {}) do not fit the zone "
                      "context's 16-bit bounds; using the grid",
                      authored->min.x, authored->min.z, authored->max.x,
                      authored->max.z);
  }
  return bounds;
}

RoomTileCell* LiveCollisionCellAt(unsigned int tile_x, unsigned int tile_z,
                                  int layer) {
  PlatformCells platform_cells{};
  return CellPointer(
      CollisionCellAt(LiveCells(platform_cells), tile_x, tile_z, layer));
}

const RoomTileCell* LiveCollisionCellOrAbsent(unsigned int tile_x,
                                              unsigned int tile_z, int layer) {
  static const RoomTileCell absent{.surface_kind = kAbsentCellWord};
  const RoomTileCell* cell = LiveCollisionCellAt(tile_x, tile_z, layer);
  return cell != nullptr ? cell : &absent;
}

int SetLiveCollisionCellBlocked(int tile_x, int tile_z, int layer,
                                int blocked) {
  PlatformCells platform_cells{};
  const CollisionCells cells = LiveCells(platform_cells);
  if (cells.room.empty()) return 0;
  const auto target = SetCollisionCellBlocked(cells, tile_x, tile_z, layer);
  if (!target) {
    VS::Core::LogWarn(
        "field.collision",
        "Blocking cell x={} z={} layer={} outside the tables refused", tile_x,
        tile_z, layer);
    return 0;
  }
  CellPointer(target)->passability = blocked != 0
                                         ? Content::RoomPassability::kClosed
                                         : Content::RoomPassability::kOpen;
  return 1;
}

RoomTileCell* FindLiveCollisionCellAtPosition(const SVECTOR* position,
                                              int layer) {
  if (position == nullptr) {
    VS::Core::LogWarn("field.collision",
                      "Cell lookup without a position refused");
    return nullptr;
  }
  PlatformCells platform_cells{};
  return CellPointer(FindCollisionCellAtPosition(
      LiveCells(platform_cells), position->vx, position->vz, layer));
}

std::int16_t LiveInterpolatedFloorHeight(int world_x, int world_z) {
  return InterpolatedFloorHeight(LiveHeights(), world_x, world_z);
}

std::int16_t LiveFloorHeightAt(int world_x, int world_z) {
  return FloorHeightAt(LiveHeights(), world_x, world_z);
}

std::int16_t LiveCeilingHeightAt(int world_x, int world_z) {
  return CeilingHeightAt(LiveHeights(), world_x, world_z);
}

int LiveFloorAndCeilingHeightsAt(int world_x, int world_z) {
  const FloorAndCeiling heights =
      FloorAndCeilingHeightsAt(LiveHeights(), world_x, world_z);
  const auto floor = static_cast<std::uint16_t>(heights.floor);
  const auto ceiling =
      static_cast<std::uint32_t>(static_cast<std::uint16_t>(heights.ceiling));
  constexpr int kCeilingShift = 16;
  return static_cast<int>((ceiling << kCeilingShift) | floor);
}

int LiveRoomCeilingHeight(int world_x, int world_z) {
  return RoomCeilingHeight(LiveHeights(), world_x, world_z);
}

int LiveActorSupportHeight(int world_x, int world_z) {
  const GimmickStates gimmicks = LiveGimmicks();
  return ActorSupportHeight(LiveHeights(), gimmicks, world_x, world_z);
}

void SnapLiveRoomActorsToSupport() {
  std::array<std::optional<RoomActorSupport>, kActorSlotCount - kFirstRoomActor>
      actors{};
  for (std::size_t slot = kFirstRoomActor; slot < kActorSlotCount; ++slot) {
    const VS::Actors::ActorRecord* actor = VS::Actors::actorRecords[slot];
    if (actor == nullptr) continue;
    actors.at(slot - kFirstRoomActor) =
        RoomActorSupport{.motion_locked = actor->instance.motion_locked != 0,
                         .tile_layer = actor->instance.current_tile_layer,
                         .movement_mode = actor->instance.movement_mode,
                         .x = actor->instance.position.vx,
                         .y = actor->instance.position.vy,
                         .z = actor->instance.position.vz};
  }
  const GimmickStates gimmicks = LiveGimmicks();
  SnapRoomActorsToSupport(LiveHeights(), gimmicks, actors);
  for (std::size_t slot = kFirstRoomActor; slot < kActorSlotCount; ++slot) {
    const auto& placed = actors.at(slot - kFirstRoomActor);
    if (placed) {
      VS::Actors::actorRecords[slot]->instance.position.vy = placed->y;
    }
  }
}

int LiveGimmickSupportHeight(int tile_x, int tile_z) {
  return LiveGimmickSupport(tile_x, tile_z).height;
}

int LiveGimmickSupportHeightBelow(int tile_x, int tile_z,
                                  int reference_height) {
  const GimmickStates gimmicks = LiveGimmicks();
  return GimmickSupportHeightBelow(gimmicks, tile_x, tile_z, reference_height);
}

int LiveIsPointOnMovingPlatform(int platform_layer, const SVECTOR* position) {
  if (position == nullptr) {
    VS::Core::LogWarn("field.collision",
                      "Platform test without a position refused");
    return 0;
  }
  const auto platforms = LiveVisiblePlatforms();
  if (std::ranges::none_of(platforms, [&](const PlatformContact& platform) {
        return platform.platform_index ==
               platform_layer - kPlatformCollisionLayer;
      })) {
    VS::Core::LogWarn("field.collision", "No visible platform on layer {}",
                      platform_layer);
  }
  return IsPointOnMovingPlatform(platforms, platform_layer, position->vx,
                                 position->vz)
             ? 1
             : 0;
}

int LiveMovingPlatformCount() {
  return static_cast<int>(LivePlatformRecords().size());
}

void SetLiveActorCollisionBypass(int actor_index, int flags) {
  LiveActorCollisionFlags actors(
      LiveActor(actor_index, "SetLiveActorCollisionBypass"));
  SetActorCollisionBypass(actors, actor_index, flags);
}

int LiveActorCollisionBypass(int actor_index) {
  const LiveActorCollisionFlags actors(
      LiveActor(actor_index, "LiveActorCollisionBypass"));
  return ActorCollisionBypass(actors, actor_index);
}

GimmickSupport LiveGimmickSupport(int tile_x, int tile_z) {
  const GimmickStates gimmicks = LiveGimmicks();
  return GimmickSupportHeight(gimmicks, tile_x, tile_z);
}
}  // namespace VS::Field
