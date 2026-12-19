#include "Field/LoadedRoom.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "Audio/SoundEffectBank.hpp"
#include "Content/ConvertedRooms.hpp"
#include "Content/DataStore.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomGeometry.hpp"
#include "Content/RoomNavigation.hpp"
#include "Core/Log.hpp"
#include "Field/CollisionSampling.hpp"
#include "Field/DoorRecord.hpp"
#include "Field/Mpd.hpp"
#include "Field/PlatformPlacement.hpp"
#include "Items/ChestLoot.hpp"
#include "Render/RoomDraw.hpp"

namespace VS::Field {
namespace {
std::optional<RoomInstance> currentRoom;

// The bank the room's effect scripts play: its sound effects, numbered from 1.
// The game never changes them, so the bank is built once per load.
std::unique_ptr<const Audio::SoundEffectBank> RoomSoundBank(
    const Content::RoomDefinition& room) {
  const std::vector<Content::RoomSoundEffect>& effects =
      room.gameplay.sound_effects;
  if (effects.empty()) return nullptr;
  std::vector<Audio::SoundBankEffect> bank;
  bank.reserve(effects.size());
  for (const Content::RoomSoundEffect& effect : effects) {
    bank.push_back({.sample_bank = effect.sample_bank,
                    .entries = effect.entries,
                    .programs = effect.programs});
  }
  std::unique_ptr<const Audio::SoundEffectBank> built =
      Audio::SoundEffectBank::Build(bank);
  if (built == nullptr) {
    VS::Core::LogError("field", "room sound effects overflow a sound bank");
  }
  return built;
}

// The chests the room's containers place, closed, the first holding the room's
// loot: the room load then opens those whose flags are set. A converted room's
// fields fit the chest's 16-bit fields, as its validation
// (Content::ValidateRoom) checks before the room loads.
std::vector<Items::TreasureChest> RoomChests(
    const Content::RoomDefinition& room, Items::InventoryModel::Catalog items) {
  const auto half = [](auto value) { return static_cast<std::int16_t>(value); };
  std::vector<Items::TreasureChest> chests;
  chests.reserve(room.gameplay.containers.size());
  for (const Content::RoomContainer& container : room.gameplay.containers) {
    chests.push_back({.tile_x = half(container.tile_x),
                      .tile_z = half(container.tile_z),
                      .layer = half(container.layer),
                      .lid_rotation_id = half(container.lid_rotation),
                      .lock_level = half(container.lock),
                      .required_item = half(container.required_item),
                      .opened_flag = half(container.opened_flag),
                      .facing = half(container.facing)});
  }
  if (room.gameplay.loot && !chests.empty()) {
    // Rooms such as MAP416 hold loot but no container, so nothing offers it.
    if (!items) {
      const auto* store = Content::DataStore::Get();
      if (store != nullptr) items = store->ItemsShared();
    }
    auto loot = Items::ChestLoot(*room.gameplay.loot, std::move(items));
    if (!loot) {
      throw std::invalid_argument(loot.error());
    }
    chests.front().loot = std::move(*loot);
  }
  return chests;
}

// The room's floor triggers as the game starts them, each holding its
// record's activation. A converted room's save point ids fit the byte, as its
// validation checks before the room loads.
std::vector<FloorTrigger> RoomFloorTriggers(
    const Content::RoomDefinition& room) {
  std::vector<FloorTrigger> triggers;
  triggers.reserve(room.navigation.floor_triggers.size());
  for (const Content::RoomFloorTrigger& record :
       room.navigation.floor_triggers) {
    const bool save_point =
        record.kind == Content::RoomFloorTriggerKind::kSavePoint;
    const std::uint32_t activation =
        save_point ? record.save_point_id : (record.disabled ? 1U : 0U);
    triggers.push_back({.record = record,
                        .activation = static_cast<std::uint8_t>(activation)});
  }
  return triggers;
}

// The room's locked doors, closed, each holding its record's lock.
std::vector<LockTrigger> RoomLockTriggers(const Content::RoomDefinition& room) {
  std::vector<LockTrigger> locks;
  locks.reserve(room.navigation.lock_triggers.size());
  for (const Content::RoomLockTrigger& record : room.navigation.lock_triggers) {
    locks.push_back({.record = record, .lock = record.lock});
  }
  return locks;
}

std::vector<MovingPlatform> RoomMovingPlatforms(
    const Content::RoomDefinition& room) {
  std::vector<MovingPlatform> platforms;
  platforms.reserve(room.navigation.platforms.size());
  for (const Content::RoomMovingPlatform& record : room.navigation.platforms) {
    platforms.push_back(InitialMovingPlatform(record));
  }
  return platforms;
}

// The room's height samples; a map with no header for a room without
// collision.
std::expected<CollisionHeightMap, std::string> RoomHeights(
    const Content::RoomDefinition& room) {
  if (!room.navigation.collision) return CollisionHeightMap{};
  auto heights = CollisionHeightMap::FromRecords(*room.navigation.collision);
  if (!heights) {
    VS::Core::LogError("field", "room collision refused: {}", heights.error());
  }
  return heights;
}

// The groups' state as the room loads: each group's record.
std::vector<Render::RoomGroupState> RoomGroupStates(
    const Content::RoomDefinition& room) {
  std::vector<Render::RoomGroupState> states;
  states.reserve(room.geometry.groups.size());
  for (const Content::RoomGeometryGroup& group : room.geometry.groups) {
    states.push_back(Render::InitialRoomGroupState(group));
  }
  return states;
}

// The room loader's relocation of every polygon's texture page, wrapping at
// 16 bits as the original's halfword add did.
void MoveTexturePages(Content::RoomGeometry& geometry) {
  const auto move = [](std::vector<Content::RoomPolygon>& polygons) {
    for (Content::RoomPolygon& polygon : polygons) {
      polygon.texture_page = static_cast<std::uint16_t>(
          polygon.texture_page + std::uint32_t{kRoomTexturePageOffset});
    }
  };
  for (Content::RoomGeometryGroup& group : geometry.groups) {
    move(group.triangles);
    move(group.quads);
  }
}

RoomInstance& Install(Content::SharedRoom definition,
                      Content::RoomDefinition room,
                      Items::InventoryModel::Catalog items) {
  std::vector<Render::RoomGroupState> group_states = RoomGroupStates(room);
  std::expected<CollisionHeightMap, std::string> heights = RoomHeights(room);
  std::unique_ptr<const Audio::SoundEffectBank> bank = RoomSoundBank(room);
  std::vector<Items::TreasureChest> chests = RoomChests(room, std::move(items));
  std::vector<FloorTrigger> floor_triggers = RoomFloorTriggers(room);
  std::vector<LockTrigger> lock_triggers = RoomLockTriggers(room);
  std::vector<MovingPlatform> platforms = RoomMovingPlatforms(room);
  std::vector<bool> minimap_visited(room.gameplay.minimap.size());
  std::vector<std::uint8_t> placement_hidden(room.gameplay.placements.size());
  return currentRoom.emplace(
      RoomInstance{.definition = std::move(definition),
                   .room = std::move(room),
                   .group_states = std::move(group_states),
                   .heights = std::move(heights),
                   .weather_area = std::nullopt,
                   .sound_bank = std::move(bank),
                   .chests = std::move(chests),
                   .floor_triggers = std::move(floor_triggers),
                   .lock_triggers = std::move(lock_triggers),
                   .moving_platforms = std::move(platforms),
                   .minimap_visited = std::move(minimap_visited),
                   .placement_hidden = std::move(placement_hidden),
                   .owner_room_index = 0,
                   .displayed = false});
}
}  // namespace

std::int16_t TriggerKind(const Content::RoomFloorTrigger& trigger) noexcept {
  return trigger.kind == Content::RoomFloorTriggerKind::kSavePoint
             ? kSavePointTriggerKind
             : static_cast<std::int16_t>(trigger.trap_kind);
}

std::int16_t DoorKind(const Content::RoomLockTrigger& lock) noexcept {
  constexpr std::int16_t kCompanionBase = 3;
  return lock.companion == Content::RoomDoorCompanion::kNone
             ? 0
             : static_cast<std::int16_t>(
                   static_cast<std::int16_t>(lock.companion) + kCompanionBase);
}

DoorRecord RoomDoorRecord(const Content::RoomDoor& door) noexcept {
  return {
      .destination_zone_id = static_cast<std::uint8_t>(door.target.zone),
      .destination_room_id = static_cast<std::uint8_t>(door.target.slot),
      .tile_x = static_cast<std::uint8_t>(door.tile_x & kDoorTileMask),
      .tile_z = static_cast<std::uint8_t>(door.tile_z & kDoorTileMask),
      .floor_layer =
          static_cast<std::uint8_t>(door.floor_layer & kDoorFloorLayerMask),
      .entry_surface =
          static_cast<std::uint8_t>(door.entry_surface & kDoorEntrySurfaceMask),
      .required_flag_value =
          static_cast<std::uint8_t>(door.required_flag_value),
      .required_flag_id = static_cast<std::uint16_t>(door.required_flag &
                                                     kDoorRequiredFlagIdMask),
      .entry_tile_x =
          static_cast<std::uint8_t>(door.entry_tile_x & kDoorTileMask),
      .entry_tile_z =
          static_cast<std::uint8_t>(door.entry_tile_z & kDoorTileMask),
      .entry_facing =
          static_cast<std::uint8_t>(door.entry_facing & kDoorEntryFacingMask),
      .has_entry_step = door.entry_step,
      .walks_in = door.walks_in,
      .door_id = static_cast<std::uint8_t>(door.minimap_door),
  };
}

std::uint8_t PlatformGeometryGroup(
    const Content::RoomMovingPlatform& platform) noexcept {
  constexpr std::uint32_t kNoGroup = 0xFF;
  return static_cast<std::uint8_t>(platform.group.value_or(kNoGroup));
}

MovingPlatform InitialMovingPlatform(
    const Content::RoomMovingPlatform& record) {
  constexpr std::uint8_t kNoRider = 127;
  constexpr std::uint32_t kWaypointMask = 3;
  MovingPlatform platform{.record = record,
                          .waypoints = {},
                          .segments = {},
                          .path = {},
                          .deck_cell = record.deck_cell};
  const std::size_t points =
      std::min(record.waypoints.size(), platform.waypoints.size());
  for (std::size_t index = 0; index < points; ++index) {
    const Content::RoomPlatformWaypoint& point = record.waypoints[index];
    platform.waypoints[index] = {.x = point.x,
                                 .y = point.y,
                                 .z = point.z,
                                 .dwell_ticks = point.wait_ticks};
  }
  for (std::size_t index = 0; index < platform.segments.size(); ++index) {
    const std::optional<Content::RoomPlatformSegment> segment =
        Content::PlatformSegment(record, index);
    if (!segment) break;
    platform.segments[index] = {.x = segment->x,
                                .y = segment->y,
                                .z = segment->z,
                                .dwell_ticks = segment->ticks};
  }
  const MovingPlatformWaypoint& first = platform.waypoints.front();
  platform.path = {
      .hidden = record.hidden,
      .waiting = false,
      .moving_forward = true,
      .rider_actor = kNoRider,
      .start_waypoint = 0,
      .current_waypoint = 1,
      .current_segment = 0,
      .end_waypoint = static_cast<std::uint8_t>(points == 0 ? 0 : points - 1),
      .terminal_waypoint =
          static_cast<std::uint8_t>(record.dock_waypoint & kWaypointMask),
      .motion_ticks = 0,
      .x = first.x,
      .y = first.y,
      .z = first.z};
  return platform;
}

const Content::ConvertedRoom* CurrentRoomDefinition() noexcept {
  return currentRoom ? currentRoom->definition.get() : nullptr;
}

RoomInstance* CurrentRoomInstance() noexcept {
  return currentRoom ? &*currentRoom : nullptr;
}

std::span<const Content::RoomDoor> CurrentRoomDoors() noexcept {
  if (!currentRoom) return {};
  return currentRoom->room.gameplay.doors;
}

std::span<MovingPlatform> CurrentRoomPlatforms() noexcept {
  if (!currentRoom) return {};
  return currentRoom->moving_platforms;
}

void SetCurrentRoomDefinition(Content::SharedRoom room,
                              Items::InventoryModel::Catalog items) {
  if (room == nullptr) {
    ClearCurrentRoom();
    return;
  }
  Content::RoomDefinition records = room->room;
  MoveTexturePages(records.geometry);
  Install(std::move(room), std::move(records), std::move(items));
}

RoomInstance& InstallCurrentRoom(Content::RoomDefinition room,
                                 Items::InventoryModel::Catalog items) {
  return Install(nullptr, std::move(room), std::move(items));
}

void ClearCurrentRoom() noexcept { currentRoom.reset(); }
}  // namespace VS::Field
