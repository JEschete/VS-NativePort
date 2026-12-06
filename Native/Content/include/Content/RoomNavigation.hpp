#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomReferences.hpp"

// Typed room records: collision, tile cells, camera bounds, AI navigation,
// floor/lock/view triggers and moving platforms (#198). ValidateRoomNavigation
// refuses values outside the ranges the game's tables hold; the MPD's own
// limits are EncodeRoomNavigation's alone. Meanings cite the native readers in
// Native\Game.
namespace VS::Content {

// One floor tile of the room grid (x and z in tiles).
struct RoomTile {
  std::int32_t x = 0;
  std::int32_t z = 0;
  bool operator==(const RoomTile&) const = default;
};

// The collision height samples: 4x4 per tile, row-major by sample z then x,
// so a layer holds 16 * columns * rows bytes. A sample's low 7 bits are the
// height code, height = (height_origin - 2 * code) * 8 world units, and bit 7
// marks no surface there (Field/CollisionMap.cpp DecodedHeight, InvalidBit).
struct RoomCollision {
  std::uint32_t columns = 0;  // tiles along x
  std::uint32_t rows = 0;     // tiles along z
  std::int32_t height_origin = 0;
  std::vector<std::uint8_t> floor;
  std::vector<std::uint8_t> ceiling;
  bool operator==(const RoomCollision&) const = default;
};

inline constexpr std::uint32_t kRoomCollisionSamplesPerTileSide = 4;

// Tile passability (Field/CollisionMap.cpp FindCollisionCellAtPosition): one
// triangular half of the tile closed, or all of it.
enum class RoomPassability : std::uint8_t {
  kOpen,
  kClosedAboveSum,         // closed where local x + z > tile size
  kClosedAboveDifference,  // closed where local x > local z
  kClosedBelowSum,         // closed where local x + z < tile size
  kClosedBelowDifference,  // closed where local x < local z
  kClosed,
  // Runtime only: a door's XOR 5 toggle turns kClosedBelowSum and
  // kClosedAboveDifference into 6 and 7, which the rules read as kClosed.
  // Room content refuses both.
  kToggledBelowSum,
  kToggledAboveDifference,
};

// A tile cell (Field/Mpd.hpp MpdTileCell; bit numbers in comments).
struct RoomTileCell {
  std::uint32_t surface_kind = 0;  // bits 0-4, mapped by TileSurfaceId
  bool slope = false;              // bit 5: ramps and stairs slide
  bool blocks_sphere = false;      // bit 6: blocks sphere terrain
  RoomPassability passability = RoomPassability::kOpen;  // bits 10-12
  bool event_trigger = false;  // bit 13: runs the room's tile event
  // Bit 14: an exit door tile (TryAshleyTileDoor); on a platform deck cell
  // the live store keeps its docked state there.
  bool door = false;
  bool room_trigger = false;   // bit 16: a floor trigger sits on the tile
  bool pit = false;            // bit 17: AI flag 0x20
  bool occludes_view = false;  // bit 18: the camera reads view_occlusion
  bool sphere_floor = false;   // bit 19: blocked but sampled as floor
  bool no_gimmick = false;     // bit 20: forbids gimmick placement
  std::uint32_t ai_area = 0;   // bits 23-26 (RoomAiMap DecodeCollisionFlags)
  bool ai_no_walk = false;     // bit 27: AI flag 0x10
  bool ai_no_flight = false;   // bit 28: AI flag 0x40
  // Bit 29, AI flag 0x2000: an actor standing here stays a ready target for
  // AI decisions even when its observer is not engaged with it.
  bool ai_target_exposed = false;
  // Bit 30, AI flag 0x1000: a flying actor's obstacle detour ends instead of
  // turning onto this tile.
  bool ai_flight_detour_stop = false;
  // Bit 31, AI flag 0x800: a walking actor's obstacle detour ends instead of
  // turning onto this tile, and a wanderer turns away from it.
  bool ai_walk_detour_stop = false;
  bool operator==(const RoomTileCell&) const = default;
};

// The cell as the MPD's tile cell word, each field masked to its bits and the
// unread bits clear: the view the cell bit rules test (SphereDraw,
// RoomAiMap). ValidateRoomNavigation refuses fields that do not fit instead.
[[nodiscard]] std::uint32_t RoomTileCellWord(const RoomTileCell& cell) noexcept;

// The camera look-at clamp in tiles (Field/Camera.cpp ClampCameraLookAtToZone).
struct RoomCameraBounds {
  RoomTile min;
  RoomTile max;
  bool operator==(const RoomCameraBounds&) const = default;
};

// An area route endpoint (Battle/Ai/AreaRoute.cpp FollowEndpoint).
struct RoomAiRouteEnd {
  RoomTile tile;
  // Index into the battle's route step direction table (StepOf).
  std::uint32_t step_kind = 0;
  // 1: a single step (TakeStep); more: a long step of that many tiles
  // (TakeLongStep). Walking ends only.
  std::uint32_t step_length = 1;
  // A platform gate end (UsePlatformGate): the bit of the live gate
  // availability mask that opens it (NavigationPrimitives AvailableRouteWord).
  std::optional<std::uint32_t> platform_gate;
  bool operator==(const RoomAiRouteEnd&) const = default;
};

// How an actor in `from_area` heads for `to_area`.
struct RoomAiRoute {
  std::uint32_t from_area = 0;
  std::uint32_t to_area = 0;
  RoomAiRouteEnd first;
  std::optional<RoomAiRouteEnd> second;
  bool operator==(const RoomAiRoute&) const = default;
};

// A platform's boarding link: the ground tile and the deck tile
// (Battle/Ai/AreaRoute.cpp FindRouteGateAtTile, ResolveRouteGateExit).
struct RoomAiPlatformLink {
  std::uint32_t platform = 0;  // index into platforms
  std::uint32_t link = 0;      // 0 or 1
  RoomTile ground;
  RoomTile deck;
  bool operator==(const RoomAiPlatformLink&) const = default;
};

// A patrol or room waypoint slot; empty slots stay because a patrol steps to
// the next active slot (Battle/Ai/Waypoints.hpp).
using RoomAiWaypointSlots = std::vector<std::optional<RoomTile>>;

// The room AI header and per-tile directions (Battle/Ai/RoomAiMap.cpp,
// AreaRoute.cpp, Navigation.hpp).
struct RoomAiNavigation {
  bool allows_non_spell_actions = false;
  std::uint32_t default_action_delay = 0;  // frames; 0 is stored as is
  std::uint32_t engagement_limit = 0;
  RoomCameraBounds bounds;  // the AI tile bounds
  std::vector<RoomAiRoute> routes;
  std::vector<RoomAiWaypointSlots> patrol_routes;
  RoomAiWaypointSlots room_waypoints;
  std::vector<RoomAiPlatformLink> platform_links;
  // Row-major by z then x over the collision columns; bit d blocks a move in
  // direction d (FindTerrainRegionCell). Tiles past the end have no entry,
  // which the runtime reads as no cell.
  std::vector<std::uint8_t> blocked_directions;
  bool operator==(const RoomAiNavigation&) const = default;
};

// A route as the MPD's route word: the first endpoint in the low halfword and
// the second, or zero, in the high one; the view the area route rules read
// (Battle/Ai/AreaRoute.cpp). Refuses the routes ValidateRoomNavigation refuses,
// with its message.
[[nodiscard]] std::expected<std::uint32_t, std::string> RoomAiRouteWord(
    const RoomAiRoute& route);

// An active waypoint slot as the MPD's waypoint word (Battle/Ai/Waypoints.hpp);
// an empty slot is 0. Refuses a tile outside 5 bits; the message names the
// tile and leaves the slot to the caller.
[[nodiscard]] std::expected<std::uint16_t, std::string> RoomAiWaypointWord(
    const RoomTile& tile);

// The AI flag a trap tile adds to the AI map (Battle/Ai/RoomAiMap.cpp). Ground
// navigation refuses a tile whose flags meet the actor's terrain reject mask
// (Battle::Ai::kTerrainRejectMasks 4, 5, 5, 7, shifted up a byte): terrain
// presets 1-3 avoid flag_100 traps and preset 3 also avoids flag_200 traps.
enum class RoomTrapAiMark : std::uint8_t { kFlag100, kFlag200, kNone };

enum class RoomFloorTriggerKind : std::uint8_t { kTrap, kSavePoint };

// A trap of kind k starts action and effect k + kRoomTrapActionBase
// (ChestInteractions.cpp); room.json names that action by id.
inline constexpr std::uint32_t kRoomTrapKinds = 16;
inline constexpr std::uint32_t kRoomTrapActionBase = 6;

// A floor trigger (Field/InteractionTarget.cpp FindRoomTriggerAtTile; the
// first record on a tile wins).
struct RoomFloorTrigger {
  RoomTile tile;
  std::int32_t layer = 0;
  RoomFloorTriggerKind kind = RoomFloorTriggerKind::kTrap;
  // Trap: 0 to kRoomTrapKinds - 1.
  std::uint32_t trap_kind = 0;
  RoomTrapAiMark ai_mark = RoomTrapAiMark::kNone;
  bool disabled = false;  // activation 1 (kDisabledTrapActivation)
  // Save point: CurrentSavePointId's id.
  std::uint32_t save_point_id = 0;
  bool operator==(const RoomFloorTrigger&) const = default;
};

// InteractWithLockedRoomObject's lock states (ChestInteractions.cpp).
enum class RoomLockKind : std::uint8_t { kNone, kItem, kMagic, kItemOrMagic };

// The door's second tile (Field/RoomSwitches.cpp CompanionDoorTile).
enum class RoomDoorCompanion : std::uint8_t {
  kNone,
  kMinusZ,
  kPlusX,
  kPlusZ,
  kMinusX,
};

// A locked door (Field/RoomSwitches.cpp, ChestInteractions.cpp).
struct RoomLockTrigger {
  RoomTile tile;
  std::int32_t layer = 0;
  RoomDoorCompanion companion = RoomDoorCompanion::kNone;
  RoomLockKind lock = RoomLockKind::kNone;
  std::int64_t item = 0;          // legacy item number, 0 for none
  std::uint32_t open_effect = 0;  // room effect index (StartRoomEffect)
  std::optional<std::uint32_t> linked_lock;  // index into lock_triggers
  // A nonzero activation: on the first record it enables every door
  // (InteractiveDoorAtTile); on a linked record it animates the link.
  bool enabled = true;
  bool operator==(const RoomLockTrigger&) const = default;
};

// Which geometry groups to hide for a camera tile and facing
// (Field/RoomRendering.cpp ApplyCameraGeometryOcclusion; first match wins).
struct RoomViewOcclusion {
  RoomTile tile;
  std::uint32_t layer = 0;
  // CameraViewDirection of the camera's yaw (RoomNavigationCodec.hpp
  // HalfTurnEighth): 4 is yaw 0, and each step adds an eighth of a turn.
  std::uint32_t facing = 0;
  bool far_camera = false;                 // the camera's distance mode
  std::vector<std::uint32_t> hide_groups;  // geometry group indexes
  bool operator==(const RoomViewOcclusion&) const = default;
};

// A moving platform waypoint: a 20.12 fixed-point position in world units
// (y as stored, placed at bounce - y) and the wait there in motion ticks.
struct RoomPlatformWaypoint {
  std::int32_t x = 0;
  std::int32_t y = 0;
  std::int32_t z = 0;
  std::int32_t wait_ticks = 0;
  bool operator==(const RoomPlatformWaypoint&) const = default;
};

// A moving platform (Field/PlatformPlacement.cpp). It runs waypoint 0 to the
// last and back; travel_ticks lists the forward then the backward segments.
struct RoomMovingPlatform {
  std::optional<std::uint32_t> group;  // the geometry group it moves
  bool needs_rider = false;
  bool hidden = false;
  bool freeze_tint = false;  // swaps colours when frozen
  // Docks when it reaches this waypoint; the script reset also returns
  // there. A value past the last waypoint never docks.
  std::uint32_t dock_waypoint = 0;
  std::vector<RoomPlatformWaypoint> waypoints;
  std::vector<std::int32_t> travel_ticks;
  RoomTileCell deck_cell;
  bool operator==(const RoomMovingPlatform&) const = default;
};

// A platform segment: its velocity per motion tick in 20.12 fixed point and
// the motion ticks it travels.
struct RoomPlatformSegment {
  std::int32_t x = 0;
  std::int32_t y = 0;
  std::int32_t z = 0;
  std::int32_t ticks = 0;
  bool operator==(const RoomPlatformSegment&) const = default;
};

// Segment `segment` of `platform`: forward segment s runs waypoint s to s + 1
// and backward segment s (last <= s < 2 * last) runs 2 * last - s to
// 2 * last - s - 1, each axis at the waypoint delta over its travel ticks,
// truncated (0 for no ticks). Empty for a segment the platform lacks.
[[nodiscard]] std::optional<RoomPlatformSegment> PlatformSegment(
    const RoomMovingPlatform& platform, std::size_t segment);

struct RoomNavigation {
  std::optional<RoomCollision> collision;
  std::vector<RoomTileCell> tiles;  // row-major, columns * rows
  std::optional<RoomCameraBounds> camera_bounds;
  std::optional<RoomAiNavigation> ai;
  std::vector<RoomFloorTrigger> floor_triggers;
  std::vector<RoomLockTrigger> lock_triggers;
  std::vector<RoomViewOcclusion> view_occlusion;
  std::vector<RoomMovingPlatform> platforms;
  bool operator==(const RoomNavigation&) const = default;
};

// Provenance: unread bytes and non-canonical encodings, only what exact
// rebuild needs. The runtime never reads it.
struct RoomNavigationCellBits {
  std::uint32_t cell = 0;  // tile index
  std::uint32_t bits = 0;  // the unread bits 7-9, 15 and 21-22 as stored
  bool operator==(const RoomNavigationCellBits&) const = default;
};

struct RoomNavigationRecordValue {
  std::uint32_t record = 0;
  std::int32_t value = 0;
  bool operator==(const RoomNavigationRecordValue&) const = default;
};

struct RoomNavigationPlatformImport {
  std::uint32_t record = 0;
  std::optional<std::uint32_t> freeze_tint_value;  // when not 3
  std::vector<std::byte> unused_slots;  // stale waypoint and segment slots
  bool operator==(const RoomNavigationPlatformImport&) const = default;
};

struct RoomNavigationImport {
  std::optional<std::vector<std::byte>> collision;  // a non-canonical map
  std::vector<RoomNavigationCellBits> cell_bits;
  std::optional<std::vector<std::byte>> section7;  // when not 256 zeros
  std::optional<std::vector<std::byte>> ai_stale;  // 0x474-0x493
  std::optional<std::vector<std::byte>> ai_tail;   // bytes past the tiles
  std::vector<std::uint16_t> gate_end_reserved;    // bits 10-15 of each end
  std::vector<RoomNavigationRecordValue> floor_switches;
  std::vector<RoomNavigationRecordValue> lock_activations;
  std::vector<RoomNavigationPlatformImport> platforms;
  bool operator==(const RoomNavigationImport&) const = default;
};

struct RoomNavigationDecoded {
  RoomNavigation records;
  RoomNavigationImport import;
};

inline constexpr std::string_view kRoomCollisionFloorFile =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped constant.
    "collision.floor.png";
inline constexpr std::string_view kRoomCollisionCeilingFile =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped constant.
    "collision.ceiling.png";

[[nodiscard]] std::expected<RoomNavigationDecoded, std::string>
DecodeRoomNavigation(const MpdFile& file);

// `geometry_groups`: the room geometry's group count, which view occlusion
// and platform groups index. Refuses values the game's tables cannot hold
// (RoomNavigationCodec.hpp Check*Domains) as well as meaningless ones.
[[nodiscard]] std::expected<void, std::string> ValidateRoomNavigation(
    const RoomNavigation& navigation, std::size_t geometry_groups);

// Checks the runtime domains, then refuses what the MPD sections cannot hold.
[[nodiscard]] std::expected<void, std::string> EncodeRoomNavigation(
    const RoomNavigation& navigation, const RoomNavigationImport* import,
    MpdFile& file);

[[nodiscard]] std::expected<JsonDocument, std::string> RoomNavigationJson(
    const RoomNavigation& navigation, const RoomReferences& references);
// The collision samples as two 8-bit greyscale PNGs (kRoomCollision*File);
// none without collision.
[[nodiscard]] std::expected<std::vector<ImageFile>, std::string>
RoomNavigationFiles(const RoomNavigation& navigation);
[[nodiscard]] std::expected<RoomNavigation, std::string> RoomNavigationOf(
    const JsonDocument& json, const RoomReferences& references,
    const ImageFileReader& read, std::size_t geometry_groups,
    std::string_view where);

[[nodiscard]] JsonDocument RoomNavigationImportJson(
    const RoomNavigationImport& import);
[[nodiscard]] std::expected<RoomNavigationImport, std::string>
RoomNavigationImportOf(const JsonDocument& json, std::string_view where);

}  // namespace VS::Content
