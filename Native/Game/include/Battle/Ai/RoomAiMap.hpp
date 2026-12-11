#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "Battle/Ai/ActorSettings.hpp"
#include "Battle/Ai/NavigationPrimitives.hpp"
#include "Battle/Ai/TileHeightSampling.hpp"
#include "Battle/Ai/Waypoints.hpp"
#include "Content/RoomNavigation.hpp"
#include "Core/Math/Distance.hpp"
#include "Field/TerrainHeight.hpp"

// The room AI map: per-tile movement flags and navigation heights built from a
// room's collision data, plus the room's AI settings and navigation tables.
// Building is a pure function of an explicit room source; the battle runtime
// publishes the result.
namespace VS::Battle::Ai {
struct RoomAiState;
inline constexpr int kRoomGridSide = 32;
inline constexpr std::uint8_t kDefaultActionDelay = 150;
inline constexpr std::uint16_t kBlockedTileFlag = 0x8000;

struct RoomCollisionExtent {
  int width = 0;
  int height = 0;
};

// Everything the room AI map reads about the current room.
struct RoomAiSource {
  // Collision grid size, absent when the room has no collision map.
  std::optional<RoomCollisionExtent> collision_extent;
  // Raw 32-bit collision cell of a tile; absent outside the collision grid.
  std::function<std::optional<std::uint32_t>(Core::Math::TileCoordinate)>
      collision_cell;
  FloorHeightQuery floor_height;
  // The AI mark of the trap the tile's floor trigger places; kNone when the
  // tile has no trap.
  std::function<Content::RoomTrapAiMark(Core::Math::TileCoordinate)>
      trap_ai_mark;
  // Room environment height parameter, absent when the room has none.
  std::optional<int> environment_parameter;
  // The room's AI navigation record, absent when the room has none.
  std::optional<Content::RoomAiNavigation> ai;
};

struct RoomAiSettings {
  std::uint8_t max_tile_x = 0;
  std::uint8_t max_tile_z = 0;
  std::uint8_t min_tile_x = 0;
  std::uint8_t min_tile_z = 0;
  // The collision grid size, kept beside the bounds as the original does.
  std::array<std::uint8_t, 2> collision_extent{};
  std::uint8_t default_action_delay = kDefaultActionDelay;
  bool allows_non_spell_actions = false;
  std::uint8_t engagement_limit = 0;
  int flight_ceiling = 0;
};

// The room's navigation tables as the AI rules read them: a route word per
// area pair (from * 16 + to; the first endpoint in the low halfword), the
// patrol rows and room waypoints as waypoint halfwords (0 for an empty slot),
// the route link ends (platform p, link l: ground end (2p + l) * 2, deck end
// one after) and one blocked-direction byte per collision tile. Route gate
// availability rewrites the route words while the room is live.
struct RoomAiTables {
  std::array<std::uint32_t, kRouteWordCount> routes{};
  RoomPatrolRoutes patrol_routes{};
  std::array<std::uint16_t, kRoomWaypointCount> waypoints{};
  std::array<RouteGateEnd, kRouteGateEndCount> gate_ends{};
  std::vector<std::uint8_t> blocked_directions;
};

// The tables of a room's AI record, or why the runtime cannot hold it: an
// area past 15, more than four patrol rows or eight slots in a row, a route or
// waypoint tile that does not fit its packed word, or a platform link past
// platform 3, link 1 or the 32-tile grid.
[[nodiscard]] std::expected<RoomAiTables, std::string> BuildRoomAiTables(
    const Content::RoomAiNavigation& ai);

using RoomAiRow = std::array<std::uint16_t, kRoomGridSide>;

struct RoomAiGrid {
  RoomAiSettings settings;
  std::array<RoomAiRow, kRoomGridSide> flags{};
  std::array<RoomAiRow, kRoomGridSide> heights{};
  // The navigation tables, absent when the room has no AI record.
  std::optional<RoomAiTables> navigation;
};

// Movement flags from a raw collision cell word.
[[nodiscard]] std::uint16_t DecodeCollisionFlags(std::uint32_t cell) noexcept;

// Builds the map, or nothing when the room cannot be held: a collision grid
// larger than 32x32, AI bounds outside 0-255, an action delay or engagement
// limit past 255, or tables BuildRoomAiTables refuses.
[[nodiscard]] std::optional<RoomAiGrid> BuildRoomAiMap(
    const RoomAiSource& source);

// What the room AI lifecycle needs from the battle runtime that owns the
// published map and the actors' AI states.
class RoomAiRuntime {
 public:
  virtual ~RoomAiRuntime() = default;
  [[nodiscard]] virtual RoomAiSource CurrentRoom() const = 0;
  // Stores a complete map before publishing its bindings, retiring scene AI.
  virtual void PublishRoomAiMap(const RoomAiGrid& grid) = 0;
  // Owned room inputs; borrowed pointers last only for this room generation.
  [[nodiscard]] virtual RoomAiState* PublishedState() const = 0;
  [[nodiscard]] virtual Field::TerrainCells* TileFlags() const = 0;
  [[nodiscard]] virtual Field::TerrainCells* TerrainHeights() const = 0;
  [[nodiscard]] virtual const RoomAiTables* NavigationTables() const = 0;
  // Advances on publication and release; captured operations retain the owner.
  [[nodiscard]] virtual std::uint64_t RoomGeneration() const = 0;
  // Settings of the published map, absent while none is published.
  [[nodiscard]] virtual std::optional<RoomAiSettings> PublishedSettings()
      const = 0;
  // Rebuilds state derived from the published map: actor working state,
  // terrain heights and route gate availability.
  virtual void RefreshDerivedRoomState() = 0;
  virtual void FreeActorAiStates() = 0;
  // Frees the published map and scene AI, clearing their bindings.
  virtual void ReleaseRoomAiMap() = 0;
};

// The battle runtime's room AI storage.
[[nodiscard]] RoomAiRuntime& BattleRoomAiRuntime();

// Builds and publishes the current room's AI map before actors are
// initialized (func_800E6F9C). Aborts on a room BuildRoomAiMap refuses.
void InitializeRoomAiMap(RoomAiRuntime& runtime);

// Initializes the room's AI navigation on room entry: the original only
// built and published the room AI map (func_800E6158).
void InitializeRoomNavigation(RoomAiRuntime& runtime);

// Frees every actor's AI state and the room AI map (func_800E6F1C).
void FreeRoomAiState(RoomAiRuntime& runtime);
}  // namespace VS::Battle::Ai
