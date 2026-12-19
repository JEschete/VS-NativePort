#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "Audio/SoundEffectBank.hpp"
#include "Content/ConvertedRooms.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomNavigation.hpp"
#include "Field/CollisionSampling.hpp"
#include "Field/DoorRecord.hpp"
#include "Field/Mpd.hpp"
#include "Field/PlatformPlacement.hpp"
#include "Field/WeatherArea.hpp"
#include "Items/LootRecords.hpp"
#include "Render/RoomDraw.hpp"

// The loaded room (#198, ASSET_PIPELINE.md §6.3). Each load builds the game's
// own instance of the room from its converted records: a copy the room's
// consumers read, and change where the game changes the room (opened chests,
// docked platforms, map door marks, moving and hidden geometry), in place of
// the room file's sections the original copied into its room record. A room
// is loaded while it has an instance. The definition the instance was built
// from never changes, so the next load starts from the authored records
// again, as the original started from a fresh read of the room file.
namespace VS::Field {

// The kind the trap and save point code reads from a floor trigger: a trap's
// kind (0-15), or this for a save point.
inline constexpr std::int16_t kSavePointTriggerKind = 16;

// What the room loader adds to every polygon's texture page word
// (146C.c:15663 passes 11): the records name pages in zone TIM coordinates,
// and the zone's textures load eleven pages to the right in VRAM.
inline constexpr std::uint16_t kRoomTexturePageOffset = 11;

// A floor trigger with the state the game keeps on it, which the original
// wrote over the room file's records.
struct FloorTrigger {
  Content::RoomFloorTrigger record;
  // The value the game's scripts set (SetRoomTriggerEnabled), starting from
  // the record's: a trap is armed at 0 and disarmed at 1, and a save point
  // holds its id. Setting every trigger's value overwrites a save point's id,
  // as in the original.
  std::uint8_t activation = 0;
  // The trap marker's fade (DrawLiveRoomTriggerMarkers).
  std::uint8_t marker_fade = 0;
};

// The trigger's kind: its trap kind, or kSavePointTriggerKind.
[[nodiscard]] std::int16_t TriggerKind(
    const Content::RoomFloorTrigger& trigger) noexcept;

// A locked door with the state the game keeps on it (Field/RoomSwitches.hpp,
// Field/ChestInteractions.hpp), which the original wrote over the room file's
// records.
struct LockTrigger {
  Content::RoomLockTrigger record;
  // The lock still to open, starting from the record's: unlocking the door
  // clears it.
  Content::RoomLockKind lock = Content::RoomLockKind::kNone;
  // Nonzero while the door stands open: each finished animation stores
  // whether it was closed.
  std::int16_t open = 0;
  // Set while the door animates.
  std::uint8_t busy = 0;
  // The ticks before a closed door starts to open.
  std::uint8_t delay = 0;
};

// The door kind the collision code reads: 0, or 4-7 for a door whose second
// tile lies at -Z, +X, +Z or -X (Field/RoomSwitches.cpp CompanionDoorTile).
[[nodiscard]] std::int16_t DoorKind(
    const Content::RoomLockTrigger& lock) noexcept;

// The transition door a room's door record describes, each field kept within
// its width in the room file's record (Field/DoorRecord.hpp), so the door is
// the one the room file encodes. The conversion keeps no reserved door bytes;
// the door's reserved bytes are zero.
[[nodiscard]] DoorRecord RoomDoorRecord(const Content::RoomDoor& door) noexcept;

// A moving platform with the state the game keeps on it, which the original
// wrote over the room file's record.
struct MovingPlatform {
  Content::RoomMovingPlatform record;
  // The waypoints (position and the wait there) and the segments (velocity
  // per motion tick and travel ticks, forward then back) in the room file's
  // slots, which the motion code indexes by its 2- and 3-bit fields; slots
  // past the record's are zero.
  std::array<MovingPlatformWaypoint, kMpdPlatformWaypoints> waypoints{};
  std::array<MovingPlatformWaypoint, kMpdPlatformSegments> segments{};
  // Where it runs: from its first waypoint toward the second, with no rider.
  MovingPlatformWaypointState path;
  // The deck's tile cell, starting from the record's; its door bit holds
  // whether the platform is docked.
  Content::RoomTileCell deck_cell;
};

// The geometry group the platform moves, 255 for none, as the room file
// stores it.
[[nodiscard]] std::uint8_t PlatformGeometryGroup(
    const Content::RoomMovingPlatform& platform) noexcept;

// The platform as the room starts it.
[[nodiscard]] MovingPlatform InitialMovingPlatform(
    const Content::RoomMovingPlatform& record);

struct RoomInstance {
  // The records the instance was built from; null for a test's room.
  Content::SharedRoom definition;
  // The game's copy of the records. The game changes its tile cells
  // (room.navigation.tiles: doors, chests and switches set passability), its
  // polygons' colours and texture coordinates (room effects), and the room
  // loader moves its polygons' texture pages (kRoomTexturePageOffset).
  Content::RoomDefinition room;
  // The state of each room.geometry group, in order, starting from its
  // record: effects, moving platforms and view occlusion move, turn, hide
  // and disable groups, as the original did over the room file's group
  // records.
  std::vector<Render::RoomGroupState> group_states;
  // The collision height samples built from room.navigation.collision; a map
  // with no header when the room has no collision, and the reason when its
  // records do not fit the runtime's 16-bit grid header.
  std::expected<CollisionHeightMap, std::string> heights;
  // The weather area in world units, once InitializeRoomBackgroundColors has
  // derived it from the environment's cells; the original wrote it over the
  // record.
  std::optional<WeatherArea> weather_area;
  // The sound bank built from the records' sound effects, which the room's
  // effect scripts play in place of the room file's sound section; null when
  // the room has none.
  std::unique_ptr<const Audio::SoundEffectBank> sound_bank;
  // The chests the records' containers place, one per container in order,
  // the first holding the records' loot (Items/ChestLoot.hpp) for its loot
  // menu, with the state the game keeps on them (open, the lid toggle), which
  // the original wrote over the room file's records.
  std::vector<Items::TreasureChest> chests;
  // The traps and save points the records' floor triggers place, in order.
  std::vector<FloorTrigger> floor_triggers;
  // The locked doors the records' lock triggers place, in order, closed.
  std::vector<LockTrigger> lock_triggers;
  // The moving platforms the records place, in order, each at its first
  // waypoint.
  std::vector<MovingPlatform> moving_platforms;
  // Whether each room.gameplay.minimap record's room has been visited, in
  // order; the room loader sets them from the visit progress, record 0 (the
  // current room) always. The minimap draws only visited records, and the
  // entered door's mark lives in room.gameplay.minimap[0].doors[i].state.
  std::vector<bool> minimap_visited;
  // Each room.gameplay.placements record's hidden flag, in order, from the
  // room's remembered hidden flags (RestoreRoomEnemyCache); the placement
  // records keep none. An isolated encounter replaces the placements and
  // these together.
  std::vector<std::uint8_t> placement_hidden;
  // The room the loader loaded the instance for (Field/RoomState.hpp
  // kPrimaryRoomOwner), which alone shows, hides and releases it.
  int owner_room_index = 0;
  // Whether the room draws; each load starts it hidden.
  bool displayed = false;
};

// The current room's converted records; null when no room is loaded or it has
// no definition (tests' synthetic rooms).
[[nodiscard]] const Content::ConvertedRoom* CurrentRoomDefinition() noexcept;
// The current room's instance; null when no room is loaded.
[[nodiscard]] RoomInstance* CurrentRoomInstance() noexcept;
// The current room's transition doors in order, which the game only reads;
// empty when no room is loaded. Valid until the room changes.
[[nodiscard]] std::span<const Content::RoomDoor> CurrentRoomDoors() noexcept;
// The current room's moving platforms in order; empty when no room is loaded.
// Valid until the room changes.
[[nodiscard]] std::span<MovingPlatform> CurrentRoomPlatforms() noexcept;
// The room loader: builds the current room's instance from `room`, owned by
// room 0 and hidden, its texture pages moved by kRoomTexturePageOffset. A
// null room frees the instance.
// A supplied item catalog is the chest-loot context; otherwise the current
// data store's catalog is used. Invalid loot throws before replacing the room.
void SetCurrentRoomDefinition(Content::SharedRoom room,
                              Items::InventoryModel::Catalog items = {});
// Makes `room` the current room's instance as it is, with no definition,
// owned by room 0 and hidden (tests' synthetic rooms).
RoomInstance& InstallCurrentRoom(Content::RoomDefinition room,
                                 Items::InventoryModel::Catalog items = {});
// Frees the current room's instance: no room is loaded.
void ClearCurrentRoom() noexcept;
}  // namespace VS::Field
