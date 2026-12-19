#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

#include "Battle/Ai/AiState.hpp"
#include "Battle/Ai/RoomAiMap.hpp"
#include "Battle/Ai/RoomAiMapLive.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomNavigation.hpp"
#include "Field/CollisionSampling.hpp"
#include "Field/LoadedRoom.hpp"
#include "Items/ItemRecords.hpp"
#include "TestSupport/ItemCatalogRoot.hpp"

// A synthetic room as the current room's instance for one test's scope
// (Field/LoadedRoom.hpp, #198): the records the room's consumers read in
// place of the room file's sections.
namespace VS::test_support {

// A room of `count` default containers: closed, unlocked chests on tile 0, 0.
[[nodiscard]] inline Content::RoomDefinition ContainerRoom(std::size_t count) {
  Content::RoomDefinition room;
  room.gameplay.containers.resize(count);
  return room;
}

// A room of `count` enabled, unlocked doors with no companion, each on tile
// (index, 0) of layer 0; a test sets the records' locks and links.
[[nodiscard]] inline Content::RoomDefinition DoorRoom(std::size_t count) {
  Content::RoomDefinition room;
  room.navigation.lock_triggers.resize(count);
  for (std::size_t index = 0; index < count; ++index) {
    auto& door = room.navigation.lock_triggers[index];
    door.tile.x = static_cast<std::int32_t>(index);
  }
  return room;
}

// A room of `count` visible platforms on geometry group 0 with no waypoints,
// as all-zero room file records were; a test sets their path.
[[nodiscard]] inline Content::RoomDefinition PlatformRoom(std::size_t count) {
  Content::RoomDefinition room;
  room.navigation.platforms.resize(count);
  for (Content::RoomMovingPlatform& platform : room.navigation.platforms) {
    platform.group = 0;
  }
  return room;
}

// A room whose minimap names only itself, `zone` room `slot` (its map number
// - 1), with no geometry; the minimap's current room address.
[[nodiscard]] inline Content::RoomDefinition MinimapRoomAt(std::uint32_t zone,
                                                           std::int32_t slot) {
  Content::RoomDefinition room;
  Content::RoomMinimapRoom record;
  record.zone = zone;
  record.slot = slot;
  room.gameplay.minimap.push_back(std::move(record));
  return room;
}

// A collision grid of columns x rows tiles whose floor samples all hold
// floor_code and whose ceiling samples all hold ceiling_code.
[[nodiscard]] inline Content::RoomCollision FlatCollision(
    std::uint32_t columns, std::uint32_t rows, std::int32_t height_origin,
    std::uint8_t floor_code, std::uint8_t ceiling_code) {
  constexpr std::size_t kSide = Content::kRoomCollisionSamplesPerTileSide;
  const std::size_t samples = std::size_t{columns} * rows * kSide * kSide;
  return Content::RoomCollision{
      .columns = columns,
      .rows = rows,
      .height_origin = height_origin,
      .floor = std::vector<std::uint8_t>(samples, floor_code),
      .ceiling = std::vector<std::uint8_t>(samples, ceiling_code)};
}

// A collision grid of columns x rows tiles with no samples, which the room's
// heights refuse.
[[nodiscard]] inline Content::RoomCollision UnsampledCollision(
    std::uint32_t columns, std::uint32_t rows) {
  Content::RoomCollision collision;
  collision.columns = columns;
  collision.rows = rows;
  return collision;
}

// Sets every sample of tile (tile_x, tile_z) in layer, the grid's floor or
// ceiling, to code.
inline void SetTileSamples(const Content::RoomCollision& collision,
                           std::vector<std::uint8_t>& layer,
                           std::uint32_t tile_x, std::uint32_t tile_z,
                           std::uint8_t code) {
  constexpr std::size_t kSide = Content::kRoomCollisionSamplesPerTileSide;
  const std::size_t row_samples = std::size_t{collision.columns} * kSide;
  for (std::size_t z = 0; z < kSide; ++z) {
    for (std::size_t x = 0; x < kSide; ++x) {
      layer.at(((tile_z * kSide + z) * row_samples) + (tile_x * kSide) + x) =
          code;
    }
  }
}

// A room on collision with cells as its tile cells, or an open cell for
// every tile when none are given.
[[nodiscard]] inline Content::RoomDefinition CollisionRoom(
    Content::RoomCollision collision,
    std::vector<Content::RoomTileCell> cells = {}) {
  if (cells.empty()) {
    cells.resize(std::size_t{collision.columns} * collision.rows);
  }
  Content::RoomDefinition room;
  room.navigation.collision = std::move(collision);
  room.navigation.tiles = std::move(cells);
  return room;
}

// Rebuilds an instance's height samples from its collision records after a
// test changed them, as installing the room does.
inline void RebuildRoomHeights(Field::RoomInstance& instance) {
  const auto& collision = instance.room.navigation.collision;
  if (collision) {
    instance.heights = Field::CollisionHeightMap::FromRecords(*collision);
  } else {
    instance.heights = Field::CollisionHeightMap{};
  }
}

// Replaces an instance's platforms with `count` all-zero platforms: visible,
// on geometry group 0, at the origin and with their path state cleared.
inline void ZeroPlatforms(std::vector<Field::MovingPlatform>& platforms,
                          std::size_t count) {
  platforms.assign(count, Field::MovingPlatform{});
  for (Field::MovingPlatform& platform : platforms) platform.record.group = 0;
}

class ScopedRoomInstance {
 public:
  explicit ScopedRoomInstance(Content::RoomDefinition room = {})
      : instance_(&Field::InstallCurrentRoom(std::move(room), ItemCatalog())) {}
  ~ScopedRoomInstance() { Field::ClearCurrentRoom(); }
  ScopedRoomInstance(const ScopedRoomInstance&) = delete;
  ScopedRoomInstance& operator=(const ScopedRoomInstance&) = delete;
  ScopedRoomInstance(ScopedRoomInstance&&) = delete;
  ScopedRoomInstance& operator=(ScopedRoomInstance&&) = delete;

  [[nodiscard]] Content::RoomDefinition& Room() const noexcept {
    return instance_->room;
  }
  [[nodiscard]] Field::RoomInstance& Instance() const noexcept {
    return *instance_;
  }
  // The chests the instance built from the room's containers.
  [[nodiscard]] std::vector<Items::TreasureChest>& Chests() const noexcept {
    return instance_->chests;
  }
  // The floor triggers the instance built from the room's records.
  [[nodiscard]] std::vector<Field::FloorTrigger>& FloorTriggers()
      const noexcept {
    return instance_->floor_triggers;
  }
  // The locked doors the instance built from the room's records.
  [[nodiscard]] std::vector<Field::LockTrigger>& LockTriggers() const noexcept {
    return instance_->lock_triggers;
  }
  // The moving platforms the instance built from the room's records.
  [[nodiscard]] std::vector<Field::MovingPlatform>& Platforms() const noexcept {
    return instance_->moving_platforms;
  }
  // The room's tile cells, which the game changes in place.
  [[nodiscard]] std::vector<Content::RoomTileCell>& Cells() const noexcept {
    return instance_->room.navigation.tiles;
  }
  // The room's minimap records, whose doors the game marks entered.
  [[nodiscard]] std::vector<Content::RoomMinimapRoom>& Minimap()
      const noexcept {
    return instance_->room.gameplay.minimap;
  }
  // Whether each minimap record is visited, as the room loader sets them.
  [[nodiscard]] std::vector<bool>& MinimapVisited() const noexcept {
    return instance_->minimap_visited;
  }
  // Rebuilds the height samples after a test changed the room's collision.
  void RebuildHeights() const { RebuildRoomHeights(*instance_); }

 private:
  static const Items::InventoryModel::Catalog& ItemCatalog() {
    static const auto catalog = AllItemCatalog();
    return catalog;
  }
  Field::RoomInstance* instance_;
};

// An isolated live AI room for an integration fixture; retiring it also retires
// its captures rather than restoring an earlier room lifetime.
class ScopedRoomAiState {
 public:
  ScopedRoomAiState() {
    Battle::Ai::BattleRoomAiRuntime().PublishRoomAiMap({});
    State() = {};
  }
  ~ScopedRoomAiState() { Battle::Ai::BattleRoomAiRuntime().ReleaseRoomAiMap(); }
  ScopedRoomAiState(const ScopedRoomAiState&) = delete;
  ScopedRoomAiState& operator=(const ScopedRoomAiState&) = delete;

  [[nodiscard]] Battle::Ai::RoomAiState& State() const {
    auto* state = Battle::Ai::BattleRoomAiRuntime().PublishedState();
    if (state == nullptr) {
      throw std::logic_error("The fixture's AI room retired");
    }
    return *state;
  }

  [[nodiscard]] Field::TerrainCells& Flags() const {
    auto* flags = Battle::Ai::BattleRoomAiRuntime().TileFlags();
    if (flags == nullptr) {
      throw std::logic_error("The fixture's AI room retired");
    }
    return *flags;
  }

  [[nodiscard]] Field::TerrainCells& Heights() const {
    auto* heights = Battle::Ai::BattleRoomAiRuntime().TerrainHeights();
    if (heights == nullptr) {
      throw std::logic_error("The fixture's AI room retired");
    }
    return *heights;
  }
};

// The battle runtime's room AI tables for one test's scope, empty tables by
// default or none; the previous tables come back on exit.
class ScopedRoomAiTables {
 public:
  explicit ScopedRoomAiTables(std::optional<Battle::Ai::RoomAiTables> tables =
                                  Battle::Ai::RoomAiTables{})
      : saved_(
            std::exchange(Battle::Ai::LiveRoomAiTables(), std::move(tables))) {}
  ~ScopedRoomAiTables() { Battle::Ai::LiveRoomAiTables() = std::move(saved_); }
  ScopedRoomAiTables(const ScopedRoomAiTables&) = delete;
  ScopedRoomAiTables& operator=(const ScopedRoomAiTables&) = delete;
  ScopedRoomAiTables(ScopedRoomAiTables&&) = delete;
  ScopedRoomAiTables& operator=(ScopedRoomAiTables&&) = delete;

  // The installed tables, emplaced empty when none are installed.
  [[nodiscard]] Battle::Ai::RoomAiTables& Tables() const {
    std::optional<Battle::Ai::RoomAiTables>& tables =
        Battle::Ai::LiveRoomAiTables();
    if (!tables) tables.emplace();
    return *tables;
  }

 private:
  std::optional<Battle::Ai::RoomAiTables> saved_;
};

}  // namespace VS::test_support
