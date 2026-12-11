#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Battle/Ai/RoomAiMap.hpp"
#include "Content/JsonText.hpp"
#include "Content/MpdFields.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomGeometryLayout.hpp"
#include "Content/RoomNavigation.hpp"
#include "Content/RoomReferences.hpp"
#include "Field/CollisionMap.hpp"
#include "Field/CollisionSampling.hpp"
#include "Field/LoadedRoom.hpp"
#include "Field/Mpd.hpp"
#include "Field/PlatformPlacement.hpp"
#include "Field/RoomLoading.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/MpdRooms.hpp"

// The navigation records over every extracted room (#198): exact rebuild,
// canonical re-decode, the authored form and the Game readers of each section.
namespace {

namespace content = VS::Content;
using content::MpdRoomSection;
using content::RoomNavigation;
using content::RoomNavigationDecoded;
using VS::test_support::Engaged;
using VS::test_support::ErrorOf;
using VS::test_support::ExtractedRoom;
using VS::test_support::ExtractedRooms;
using VS::test_support::Reparsed;
using VS::test_support::Required;

// Measured on the configured disc (spec-navigation §0-§9).
constexpr std::size_t kExtractedNavigationRooms = 421;
constexpr std::size_t kExtractedAiRooms = 418;
constexpr std::size_t kExtractedTileCells = 92'049;
constexpr std::size_t kExtractedUnreadCells = 544;  // bit 15
constexpr std::size_t kExtractedClosedTiles = 34'735;
constexpr std::size_t kExtractedRoutes = 277;
constexpr std::size_t kExtractedGateEnds = 27;
constexpr std::size_t kExtractedPatrolWaypoints = 12;
constexpr std::size_t kExtractedRoomWaypoints = 3;
constexpr std::size_t kExtractedStaleAiRooms = 65;
// MAP213: 188 bytes past its 120 tiles. MAP212 and MAP214 end short.
constexpr std::size_t kExtractedAiTails = 1;
constexpr std::size_t kExtractedFloorTriggers = 137;
constexpr std::size_t kExtractedSavePoints = 35;
constexpr std::size_t kExtractedLocks = 529;
constexpr std::size_t kExtractedItemLocks = 76;
constexpr std::size_t kExtractedLinkedLocks = 4;
constexpr std::size_t kExtractedViews = 4'414;
constexpr std::size_t kExtractedFarViews = 1'920;
constexpr std::size_t kExtractedPlatforms = 40;
constexpr std::size_t kExtractedNonCanonicalCollision = 0;

constexpr std::array kNavigationSections{
    MpdRoomSection::kCollisionMap,  MpdRoomSection::kTileCells,
    MpdRoomSection::kAiNavigation,  MpdRoomSection::kSection7,
    MpdRoomSection::kFloorTriggers, MpdRoomSection::kLockTriggers,
    MpdRoomSection::kViewTriggers,  MpdRoomSection::kMovingPlatforms,
    MpdRoomSection::kZoneBounds,
};

constexpr std::int16_t kSavePointKind = 16;
constexpr std::uint32_t kNoPlatformGroup = 0xFF;

struct NavigationCounts {
  std::size_t rooms = 0;
  std::size_t ai_rooms = 0;
  std::size_t cells = 0;
  std::size_t unread_cells = 0;
  std::size_t closed_tiles = 0;
  std::size_t routes = 0;
  std::size_t gate_ends = 0;
  std::size_t patrol_waypoints = 0;
  std::size_t room_waypoints = 0;
  std::size_t stale_ai = 0;
  std::size_t ai_tails = 0;
  std::size_t floor_triggers = 0;
  std::size_t save_points = 0;
  std::size_t locks = 0;
  std::size_t item_locks = 0;
  std::size_t linked_locks = 0;
  std::size_t views = 0;
  std::size_t far_views = 0;
  std::size_t platforms = 0;
  std::size_t non_canonical_collision = 0;
};

// A count over the extracted rooms and the value measured on the disc.
struct ExpectedCount {
  std::string_view name;
  std::size_t NavigationCounts::* field;
  std::size_t expected;
};

constexpr std::array<ExpectedCount, 20> kExpectedCounts{{
    {"rooms", &NavigationCounts::rooms, kExtractedNavigationRooms},
    {"ai_rooms", &NavigationCounts::ai_rooms, kExtractedAiRooms},
    {"cells", &NavigationCounts::cells, kExtractedTileCells},
    {"unread_cells", &NavigationCounts::unread_cells, kExtractedUnreadCells},
    {"closed_tiles", &NavigationCounts::closed_tiles, kExtractedClosedTiles},
    {"routes", &NavigationCounts::routes, kExtractedRoutes},
    {"gate_ends", &NavigationCounts::gate_ends, kExtractedGateEnds},
    {"patrol_waypoints", &NavigationCounts::patrol_waypoints,
     kExtractedPatrolWaypoints},
    {"room_waypoints", &NavigationCounts::room_waypoints,
     kExtractedRoomWaypoints},
    {"stale_ai", &NavigationCounts::stale_ai, kExtractedStaleAiRooms},
    {"ai_tails", &NavigationCounts::ai_tails, kExtractedAiTails},
    {"floor_triggers", &NavigationCounts::floor_triggers,
     kExtractedFloorTriggers},
    {"save_points", &NavigationCounts::save_points, kExtractedSavePoints},
    {"locks", &NavigationCounts::locks, kExtractedLocks},
    {"item_locks", &NavigationCounts::item_locks, kExtractedItemLocks},
    {"linked_locks", &NavigationCounts::linked_locks, kExtractedLinkedLocks},
    {"views", &NavigationCounts::views, kExtractedViews},
    {"far_views", &NavigationCounts::far_views, kExtractedFarViews},
    {"platforms", &NavigationCounts::platforms, kExtractedPlatforms},
    {"non_canonical_collision", &NavigationCounts::non_canonical_collision,
     kExtractedNonCanonicalCollision},
}};

void CountAi(const content::RoomAiNavigation& ai, NavigationCounts& counts) {
  ++counts.ai_rooms;
  counts.routes += ai.routes.size();
  for (const content::RoomAiRoute& route : ai.routes) {
    counts.gate_ends += route.first.platform_gate ? 1 : 0;
    counts.gate_ends += route.second && route.second->platform_gate ? 1 : 0;
  }
  for (const content::RoomAiWaypointSlots& patrol : ai.patrol_routes) {
    counts.patrol_waypoints += static_cast<std::size_t>(std::ranges::count_if(
        patrol, [](const auto& slot) { return slot.has_value(); }));
  }
  counts.room_waypoints += static_cast<std::size_t>(std::ranges::count_if(
      ai.room_waypoints, [](const auto& slot) { return slot.has_value(); }));
}

void CountTriggers(const RoomNavigation& records, NavigationCounts& counts) {
  counts.floor_triggers += records.floor_triggers.size();
  counts.save_points += static_cast<std::size_t>(std::ranges::count(
      records.floor_triggers, content::RoomFloorTriggerKind::kSavePoint,
      &content::RoomFloorTrigger::kind));
  counts.locks += records.lock_triggers.size();
  for (const content::RoomLockTrigger& lock : records.lock_triggers) {
    counts.item_locks += lock.lock == content::RoomLockKind::kItem ? 1 : 0;
    counts.linked_locks += lock.linked_lock ? 1 : 0;
  }
  counts.views += records.view_occlusion.size();
  counts.far_views += static_cast<std::size_t>(std::ranges::count(
      records.view_occlusion, true, &content::RoomViewOcclusion::far_camera));
  counts.platforms += records.platforms.size();
}

void Count(const RoomNavigationDecoded& decoded, NavigationCounts& counts) {
  const RoomNavigation& records = decoded.records;
  if (!records.collision) return;
  ++counts.rooms;
  counts.cells += records.tiles.size();
  counts.unread_cells += decoded.import.cell_bits.size();
  counts.closed_tiles += static_cast<std::size_t>(
      std::ranges::count(records.tiles, content::RoomPassability::kClosed,
                         &content::RoomTileCell::passability));
  if (records.ai) CountAi(*records.ai, counts);
  counts.stale_ai += decoded.import.ai_stale ? 1 : 0;
  counts.ai_tails += decoded.import.ai_tail ? 1 : 0;
  counts.non_canonical_collision += decoded.import.collision ? 1 : 0;
  CountTriggers(records, counts);
}

// The file with this family's sections emptied.
content::MpdFile WithoutNavigation(const content::MpdFile& file) {
  content::MpdFile stripped = file;
  if (!stripped.room) return stripped;
  for (const MpdRoomSection section : kNavigationSections) {
    (*stripped.room)[static_cast<std::size_t>(section)].clear();
  }
  return stripped;
}

// The first of this family's sections that differs, or empty.
std::string DifferentSection(const content::MpdFile& expected,
                             const content::MpdFile& actual) {
  if (expected.room.has_value() != actual.room.has_value()) {
    return "the room sections' presence";
  }
  for (const MpdRoomSection section : kNavigationSections) {
    if (!std::ranges::equal(content::MpdSection(expected, section),
                            content::MpdSection(actual, section))) {
      return std::format("section {}", static_cast<int>(section));
    }
  }
  return {};
}

std::size_t GeometryGroups(const content::MpdFile& file) {
  if (!file.room) return 0;
  return Required(content::MeasureRoomGeometry(
                      content::MpdSection(file, MpdRoomSection::kGeometry)))
      .groups.size();
}

TEST_CASE("Extracted rooms rebuild their navigation sections exactly",
          "[content-tables][mpd][room-nav][extract]") {
  const auto& rooms = ExtractedRooms();
  if (rooms.empty()) SKIP("no extracted room files");
  NavigationCounts counts;
  std::vector<std::string> differences;
  for (const ExtractedRoom& room : rooms) {
    CAPTURE(room.name);
    const RoomNavigationDecoded decoded =
        Required(content::DecodeRoomNavigation(room.file));
    Count(decoded, counts);
    content::MpdFile rebuilt = WithoutNavigation(room.file);
    const auto encoded = content::EncodeRoomNavigation(
        decoded.records, &decoded.import, rebuilt);
    INFO(ErrorOf(encoded));
    REQUIRE(encoded.has_value());
    if (auto differs = DifferentSection(room.file, rebuilt); !differs.empty()) {
      differences.push_back(room.name + ": " + differs);
    }
  }
  CHECK(differences == std::vector<std::string>{});
  for (const ExpectedCount& count : kExpectedCounts) {
    CAPTURE(count.name);
    CHECK(counts.*count.field == count.expected);
  }
}

TEST_CASE("Extracted navigation re-decodes from the canonical encoding",
          "[content-tables][mpd][room-nav][extract]") {
  const auto& rooms = ExtractedRooms();
  if (rooms.empty()) SKIP("no extracted room files");
  std::vector<std::string> differences;
  for (const ExtractedRoom& room : rooms) {
    CAPTURE(room.name);
    const RoomNavigationDecoded decoded =
        Required(content::DecodeRoomNavigation(room.file));
    content::MpdFile canonical = WithoutNavigation(room.file);
    REQUIRE(Required(
        content::EncodeRoomNavigation(decoded.records, nullptr, canonical)
            .transform([] { return true; })));
    const RoomNavigationDecoded again =
        Required(content::DecodeRoomNavigation(canonical));
    if (again.records != decoded.records) differences.push_back(room.name);
  }
  CHECK(differences == std::vector<std::string>{});
}

// Binds every item the locks name and every trap action to a stable id.
content::RoomReferences StableReferences(const RoomNavigation& records) {
  content::RoomReferences references;
  for (const content::RoomLockTrigger& lock : records.lock_triggers) {
    if (lock.item == 0) continue;
    REQUIRE(Required(
        references.Add("item", lock.item, std::format("item-{}", lock.item))
            .transform([] { return true; })));
  }
  for (std::uint32_t kind = 0; kind < content::kRoomTrapKinds; ++kind) {
    const std::uint32_t action = content::kRoomTrapActionBase + kind;
    REQUIRE(Required(references
                         .Add(content::kRoomActionDomain, action,
                              std::format("action.trap-{}", action))
                         .transform([] { return true; })));
  }
  return references;
}

TEST_CASE("Extracted navigation round-trips through the authored form",
          "[content-tables][mpd][room-nav][extract]") {
  const auto& rooms = ExtractedRooms();
  if (rooms.empty()) SKIP("no extracted room files");
  std::vector<std::string> differences;
  for (const ExtractedRoom& room : rooms) {
    CAPTURE(room.name);
    const RoomNavigationDecoded decoded =
        Required(content::DecodeRoomNavigation(room.file));
    const content::RoomReferences references =
        StableReferences(decoded.records);
    const content::JsonDocument json = Reparsed(
        Required(content::RoomNavigationJson(decoded.records, references)));
    const std::vector<content::ImageFile> files =
        Required(content::RoomNavigationFiles(decoded.records));
    const RoomNavigation read = Required(content::RoomNavigationOf(
        json, references, content::FileListReader(files),
        GeometryGroups(room.file), room.name));
    const content::RoomNavigationImport import =
        Required(content::RoomNavigationImportOf(
            Reparsed(content::RoomNavigationImportJson(decoded.import)),
            room.name));
    if (read != decoded.records || import != decoded.import) {
      differences.push_back(room.name);
    }
  }
  CHECK(differences == std::vector<std::string>{});
}

// --- Cross-checks against the Game readers of the same bytes ---

// The runtime builds its heights from the records; the room file's sampler
// reads the section after the loader replaces the stored pattern count with
// the tile count. Both must give every sample.
void CheckCollision(const content::RoomCollision& collision,
                    std::span<const std::byte> section) {
  std::vector<std::byte> loaded(section.begin(), section.end());
  VS::test_support::ResolveCollisionCellCount(loaded);
  const auto map =
      Required(VS::Field::CollisionHeightMap::FromRecords(collision));
  const auto& header = Engaged(map.Header());
  CHECK(header.width == static_cast<std::int16_t>(collision.columns));
  CHECK(header.height == static_cast<std::int16_t>(collision.rows));
  CHECK(header.height_origin == collision.height_origin);
  const std::uint32_t width =
      collision.columns * content::kRoomCollisionSamplesPerTileSide;
  REQUIRE(width != 0);
  std::size_t mismatches = 0;
  for (std::size_t at = 0; at < collision.floor.size(); ++at) {
    const auto x = static_cast<std::uint32_t>(at % width);
    const auto z = static_cast<int>(at / width);
    for (const int layer :
         {VS::Field::kCollisionFloorLayer, VS::Field::kCollisionCeilingLayer}) {
      const std::uint8_t stored =
          (layer == VS::Field::kCollisionFloorLayer ? collision.floor
                                                    : collision.ceiling)[at];
      const bool same =
          map.Sample(x, z, layer) == stored &&
          VS::Field::SampleCollisionHeightCode(loaded, x, z, layer) == stored;
      mismatches += same ? 0 : 1;
    }
  }
  CHECK(mismatches == 0);
}

bool SameCell(const content::RoomTileCell& cell,
              const VS::Field::MpdTileCell& game) {
  return cell.surface_kind == game.surface_kind &&
         cell.slope == (game.is_slope != 0) &&
         cell.blocks_sphere == (game.blocks_sphere_terrain != 0) &&
         static_cast<std::uint32_t>(cell.passability) == game.passability &&
         cell.event_trigger == (game.has_event_trigger != 0) &&
         cell.door == (game.is_platform_docked != 0) &&
         cell.room_trigger == (game.has_room_trigger != 0) &&
         cell.pit == (game.is_pit != 0) &&
         cell.occludes_view == ((game.occlusion_and_floor_flags & 1U) != 0) &&
         cell.sphere_floor == ((game.occlusion_and_floor_flags & 2U) != 0) &&
         cell.no_gimmick == (game.forbids_gimmick_placement != 0) &&
         cell.ai_area == game.ai_area &&
         cell.ai_no_walk == (game.ai_no_walk != 0) &&
         cell.ai_no_flight == (game.ai_no_flight != 0) &&
         cell.ai_target_exposed == (game.ai_target_exposed != 0) &&
         cell.ai_flight_detour_stop == (game.ai_flight_detour_stop != 0) &&
         cell.ai_walk_detour_stop == (game.ai_walk_detour_stop != 0);
}

void CheckTiles(const RoomNavigation& records,
                std::span<const std::byte> section) {
  REQUIRE(section.size() ==
          records.tiles.size() * VS::Field::kMpdTileCellBytes);
  std::size_t mismatches = 0;
  for (std::size_t index = 0; index < records.tiles.size(); ++index) {
    VS::Field::MpdTileCell game{};
    std::memcpy(&game, section.data() + (index * sizeof game), sizeof game);
    mismatches += SameCell(records.tiles[index], game) ? 0 : 1;
  }
  CHECK(mismatches == 0);
}

void CheckCameraBounds(const RoomNavigation& records,
                       std::span<const std::byte> section) {
  const auto game = VS::Field::RoomCameraBounds(records.camera_bounds);
  REQUIRE(game.has_value() == !section.empty());
  if (!game) return;
  CHECK(game->min_x == content::mpd::S16(section, 0));
  CHECK(game->min_z == content::mpd::S16(section, 2));
  CHECK(game->max_x == content::mpd::S16(section, 4));
  CHECK(game->max_z == content::mpd::S16(section, 6));
}

TEST_CASE("Extracted collision, cells and bounds match the Game readers",
          "[content-tables][mpd][room-nav][extract]") {
  const auto& rooms = ExtractedRooms();
  if (rooms.empty()) SKIP("no extracted room files");
  for (const ExtractedRoom& room : rooms) {
    CAPTURE(room.name);
    const RoomNavigation records =
        Required(content::DecodeRoomNavigation(room.file)).records;
    if (!records.collision) continue;
    CheckCollision(
        *records.collision,
        content::MpdSection(room.file, MpdRoomSection::kCollisionMap));
    CheckTiles(records,
               content::MpdSection(room.file, MpdRoomSection::kTileCells));
    CheckCameraBounds(
        records, content::MpdSection(room.file, MpdRoomSection::kZoneBounds));
  }
}

// The Game's AI map source over the room's collision cells, typed floor
// triggers and AI record, as RoomState reads the room instance.
VS::Battle::Ai::RoomAiSource GameAiSource(
    const content::MpdFile& file, const content::RoomCollision& grid,
    std::vector<content::RoomFloorTrigger> triggers,
    std::optional<content::RoomAiNavigation> record) {
  namespace battle_ai = VS::Battle::Ai;
  using VS::Core::Math::TileCoordinate;
  const auto cells = content::MpdSection(file, MpdRoomSection::kTileCells);
  const auto columns = grid.columns;
  const auto rows = grid.rows;
  battle_ai::RoomAiSource source;
  source.collision_extent = battle_ai::RoomCollisionExtent{
      .width = static_cast<int>(columns), .height = static_cast<int>(rows)};
  source.collision_cell =
      [cells, columns,
       rows](TileCoordinate tile) -> std::optional<std::uint32_t> {
    if (tile.x >= columns || tile.z >= rows) return std::nullopt;
    return content::mpd::U32(cells, (std::size_t{tile.z} * columns + tile.x) *
                                        content::mpd::kWordBytes);
  };
  source.floor_height = [](int, int) { return 0; };
  source.trap_ai_mark = [triggers = std::move(triggers)](TileCoordinate tile) {
    const auto first = std::ranges::find_if(
        triggers, [tile](const content::RoomFloorTrigger& trigger) {
          return std::cmp_equal(trigger.tile.x, tile.x) &&
                 std::cmp_equal(trigger.tile.z, tile.z);
        });
    if (first == triggers.end() ||
        first->kind != content::RoomFloorTriggerKind::kTrap) {
      return content::RoomTrapAiMark::kNone;
    }
    return first->ai_mark;
  };
  source.ai = std::move(record);
  // std::function keeps its small target inline; NRVO or the move rebinds it.
  // NOLINTNEXTLINE(clang-analyzer-core.StackAddressEscape)
  return source;
}

// The AI map flags the records describe for a tile.
std::uint16_t RecordFlags(const RoomNavigation& records, std::uint32_t columns,
                          std::uint32_t x, std::uint32_t z) {
  const content::RoomTileCell& cell =
      records.tiles[(std::size_t{z} * columns) + x];
  unsigned flags = cell.ai_area | (cell.ai_no_walk ? 0x10U : 0U) |
                   (cell.pit ? 0x20U : 0U) | (cell.ai_no_flight ? 0x40U : 0U) |
                   (cell.ai_walk_detour_stop ? 0x800U : 0U) |
                   (cell.ai_flight_detour_stop ? 0x1000U : 0U) |
                   (cell.ai_target_exposed ? 0x2000U : 0U);
  const auto trigger = std::ranges::find_if(
      records.floor_triggers, [&](const content::RoomFloorTrigger& found) {
        return std::cmp_equal(found.tile.x, x) &&
               std::cmp_equal(found.tile.z, z);
      });
  if (trigger != records.floor_triggers.end() &&
      trigger->kind == content::RoomFloorTriggerKind::kTrap) {
    if (trigger->ai_mark == content::RoomTrapAiMark::kFlag100) flags |= 0x100;
    if (trigger->ai_mark == content::RoomTrapAiMark::kFlag200) flags |= 0x200;
  }
  return static_cast<std::uint16_t>(flags);
}

void CheckAiSettings(const VS::Battle::Ai::RoomAiSettings& settings,
                     const content::RoomAiNavigation& ai) {
  CHECK(settings.allows_non_spell_actions == ai.allows_non_spell_actions);
  CHECK(settings.default_action_delay == ai.default_action_delay);
  CHECK(settings.engagement_limit == ai.engagement_limit);
  CHECK(settings.min_tile_x == ai.bounds.min.x);
  CHECK(settings.min_tile_z == ai.bounds.min.z);
  CHECK(settings.max_tile_x == ai.bounds.max.x);
  CHECK(settings.max_tile_z == ai.bounds.max.z);
}

// The AI tables hold the words the MPD's ai_navigation section stores: route
// words from 0, patrol rows from 0x400, room waypoints from 0x440, link ends
// (x bits 0-4, z 5-9) from 0x454 and one direction byte per tile from 0x498.
void CheckAiTables(const VS::Battle::Ai::RoomAiTables& tables,
                   std::span<const std::byte> section, std::size_t tiles) {
  namespace mpd = content::mpd;
  constexpr std::size_t kPatrolAt = 0x400;
  constexpr std::size_t kWaypointsAt = 0x440;
  constexpr std::size_t kGateEndsAt = 0x454;
  constexpr std::size_t kDirectionsAt = 0x498;
  constexpr unsigned kCoordinateMask = 0x1F;
  REQUIRE(section.size() >= kDirectionsAt);
  std::size_t mismatches = 0;
  for (std::size_t index = 0; index < tables.routes.size(); ++index) {
    mismatches +=
        tables.routes[index] == mpd::U32(section, index * mpd::kWordBytes) ? 0
                                                                           : 1;
  }
  for (std::size_t index = 0; index < tables.patrol_routes.size(); ++index) {
    mismatches += tables.patrol_routes[index] ==
                          mpd::U16(section, kPatrolAt + (index * 2))
                      ? 0
                      : 1;
  }
  for (std::size_t index = 0; index < tables.waypoints.size(); ++index) {
    mismatches +=
        tables.waypoints[index] == mpd::U16(section, kWaypointsAt + (index * 2))
            ? 0
            : 1;
  }
  for (std::size_t index = 0; index < tables.gate_ends.size(); ++index) {
    const unsigned end = mpd::U16(section, kGateEndsAt + (index * 2));
    mismatches +=
        tables.gate_ends[index].x == (end & kCoordinateMask) &&
                tables.gate_ends[index].z == ((end >> 5) & kCoordinateMask)
            ? 0
            : 1;
  }
  CHECK(mismatches == 0);
  const auto directions = section.subspan(kDirectionsAt);
  const std::size_t covered = std::min(directions.size(), tiles);
  REQUIRE(tables.blocked_directions.size() == covered);
  for (std::size_t index = 0; index < covered; ++index) {
    mismatches +=
        tables.blocked_directions[index] == mpd::U8(directions, index) ? 0 : 1;
  }
  CHECK(mismatches == 0);
}

void CheckAiMap(const content::MpdFile& file, const RoomNavigation& records) {
  const content::RoomCollision& collision = Engaged(records.collision);
  const auto built = VS::Battle::Ai::BuildRoomAiMap(
      GameAiSource(file, collision, records.floor_triggers, records.ai));
  const auto& grid = Engaged(built);
  CheckAiSettings(grid.settings, Engaged(records.ai));
  CheckAiTables(Engaged(grid.navigation),
                content::MpdSection(file, MpdRoomSection::kAiNavigation),
                std::size_t{collision.columns} * collision.rows);
  std::size_t mismatches = 0;
  for (std::uint32_t z = 0; z < collision.rows; ++z) {
    for (std::uint32_t x = 0; x < collision.columns; ++x) {
      mismatches +=
          grid.flags[z][x] == RecordFlags(records, collision.columns, x, z) ? 0
                                                                            : 1;
    }
  }
  CHECK(mismatches == 0);
}

TEST_CASE("Extracted AI settings, tables and tile flags match the Game AI map",
          "[content-tables][mpd][room-nav][extract]") {
  const auto& rooms = ExtractedRooms();
  if (rooms.empty()) SKIP("no extracted room files");
  for (const ExtractedRoom& room : rooms) {
    CAPTURE(room.name);
    const RoomNavigation records =
        Required(content::DecodeRoomNavigation(room.file)).records;
    if (records.ai) CheckAiMap(room.file, records);
  }
}

void CheckFloorTriggers(const RoomNavigation& records,
                        std::span<const std::byte> section) {
  REQUIRE(section.size() ==
          records.floor_triggers.size() * VS::Field::kMpdFloorTriggerBytes);
  for (std::size_t index = 0; index < records.floor_triggers.size(); ++index) {
    const content::RoomFloorTrigger& trigger = records.floor_triggers[index];
    VS::Field::MpdFloorTrigger game{};
    std::memcpy(&game, section.data() + (index * sizeof game), sizeof game);
    CHECK(game.tile_x == trigger.tile.x);
    CHECK(game.tile_z == trigger.tile.z);
    CHECK(game.floor_layer == trigger.layer);
    CHECK((game.kind == kSavePointKind) ==
          (trigger.kind == content::RoomFloorTriggerKind::kSavePoint));
    if (trigger.kind == content::RoomFloorTriggerKind::kSavePoint) {
      CHECK(static_cast<std::uint8_t>(game.activation) ==
            trigger.save_point_id);
    } else {
      CHECK(game.kind == static_cast<std::int16_t>(trigger.trap_kind));
      constexpr std::array kMarks{content::RoomTrapAiMark::kFlag100,
                                  content::RoomTrapAiMark::kFlag200};
      const auto switch_value = game.lock_state.switch_value;
      CHECK(trigger.ai_mark ==
            (switch_value == 0 || switch_value == 1
                 ? kMarks.at(static_cast<std::size_t>(switch_value))
                 : content::RoomTrapAiMark::kNone));
    }
  }
}

void CheckLocks(const RoomNavigation& records,
                std::span<const std::byte> section) {
  REQUIRE(section.size() ==
          records.lock_triggers.size() * VS::Field::kMpdLockTriggerBytes);
  for (std::size_t index = 0; index < records.lock_triggers.size(); ++index) {
    const content::RoomLockTrigger& lock = records.lock_triggers[index];
    VS::Field::MpdLockTrigger game{};
    std::memcpy(&game, section.data() + (index * sizeof game), sizeof game);
    CHECK(game.trigger.tile_x == lock.tile.x);
    CHECK(game.trigger.tile_z == lock.tile.z);
    CHECK(game.key_or_sigil == lock.item);
    CHECK(static_cast<std::uint8_t>(game.trigger.lock_state.lock.room_effect) ==
          lock.open_effect);
    CHECK((game.linked_lock_index >= 0) == lock.linked_lock.has_value());
    if (lock.linked_lock) {
      CHECK(std::cmp_equal(game.linked_lock_index, *lock.linked_lock));
    }
  }
}

TEST_CASE("Extracted floor and lock triggers match the Game records",
          "[content-tables][mpd][room-nav][extract]") {
  const auto& rooms = ExtractedRooms();
  if (rooms.empty()) SKIP("no extracted room files");
  for (const ExtractedRoom& room : rooms) {
    CAPTURE(room.name);
    const RoomNavigation records =
        Required(content::DecodeRoomNavigation(room.file)).records;
    CheckFloorTriggers(records, content::MpdSection(
                                    room.file, MpdRoomSection::kFloorTriggers));
    CheckLocks(records,
               content::MpdSection(room.file, MpdRoomSection::kLockTriggers));
  }
}

void CheckViewRecord(const content::RoomViewOcclusion& view,
                     const VS::Field::MpdViewTrigger& game) {
  CHECK(game.tile_x == view.tile.x);
  CHECK(game.tile_z == view.tile.z);
  CHECK(game.floor_layer == view.layer);
  CHECK(game.view_direction == view.facing);
  CHECK((game.mode != 0) == view.far_camera);
  REQUIRE(game.effect_count == view.hide_groups.size());
}

// The view record at `at` and the group ids after it; the bytes they span.
std::size_t CheckView(const content::RoomViewOcclusion& view,
                      std::span<const std::byte> section, std::size_t at) {
  REQUIRE(at + VS::Field::kMpdViewTriggerBytes <= section.size());
  VS::Field::MpdViewTrigger game{};
  std::memcpy(&game, section.data() + at, sizeof game);
  CheckViewRecord(view, game);
  for (std::size_t id = 0; id < view.hide_groups.size(); ++id) {
    CHECK(content::mpd::S8(section, at + sizeof game + id) ==
          static_cast<std::int8_t>(view.hide_groups[id]));
  }
  return sizeof game + ((game.effect_count + 3U) & ~3U);
}

void CheckViews(const RoomNavigation& records,
                std::span<const std::byte> section) {
  std::size_t at = 0;
  for (const content::RoomViewOcclusion& view : records.view_occlusion) {
    at += CheckView(view, section, at);
  }
  CHECK(at == section.size());
}

// The instance's platform as the room starts it holds the room file's record
// the original ran on: its path, the waypoint and segment slots the path uses
// (segments forward then back) and its deck. The slots past the path are zero:
// the room files carry authoring residue there, which the motion code never
// indexes, a reset past the path refuses, and the room's import keeps for the
// rebuild.
void CheckInitialPlatform(const content::RoomMovingPlatform& platform,
                          const VS::Field::MpdMovingPlatform& game) {
  const VS::Field::MovingPlatform runtime =
      VS::Field::InitialMovingPlatform(platform);
  const VS::Field::MovingPlatformWaypointState path{
      .hidden = game.is_hidden != 0,
      .waiting = game.is_waiting != 0,
      .moving_forward = game.is_moving_forward != 0,
      .rider_actor = static_cast<std::uint8_t>(game.rider_actor),
      .start_waypoint = static_cast<std::uint8_t>(game.start_waypoint),
      .current_waypoint = static_cast<std::uint8_t>(game.current_waypoint),
      .current_segment = static_cast<std::uint8_t>(game.current_segment),
      .end_waypoint = static_cast<std::uint8_t>(game.end_waypoint),
      .terminal_waypoint = static_cast<std::uint8_t>(game.terminal_waypoint),
      .motion_ticks = static_cast<std::uint16_t>(game.motion_ticks),
      .x = game.position_x,
      .y = game.position_y,
      .z = game.position_z};
  CHECK(runtime.path == path);
  CHECK(VS::Field::PlatformGeometryGroup(platform) == game.scene_object_id);
  const std::size_t waypoints = platform.waypoints.size();
  REQUIRE(waypoints >= 1U);
  REQUIRE(waypoints <= runtime.waypoints.size());
  const std::size_t segments = 2U * (waypoints - 1U);
  const auto slot = [](const VS::Core::Math::VECTOR& vector) {
    return VS::Field::MovingPlatformWaypoint{.x = vector.vx,
                                             .y = vector.vy,
                                             .z = vector.vz,
                                             .dwell_ticks = vector.pad};
  };
  const auto path_slots =
      [&slot](std::span<const VS::Field::MovingPlatformWaypoint> runtime_slots,
              std::span<const VS::Core::Math::VECTOR> file_slots,
              std::size_t used) {
        CHECK(std::ranges::equal(
            runtime_slots.first(used), file_slots.first(used),
            std::ranges::equal_to{}, std::identity{}, slot));
        CHECK(std::ranges::all_of(
            runtime_slots.subspan(used),
            [](const VS::Field::MovingPlatformWaypoint& unused) {
              return unused == VS::Field::MovingPlatformWaypoint{};
            }));
      };
  path_slots(runtime.waypoints, game.waypoints, waypoints);
  path_slots(runtime.segments, game.segment_velocities, segments);
  CHECK(platform.deck_cell == runtime.deck_cell);
}

void CheckFileWaypoints(const content::RoomMovingPlatform& platform,
                        const VS::Field::MpdMovingPlatform& game) {
  REQUIRE(platform.waypoints.size() == game.end_waypoint + 1U);
  for (std::size_t point = 0; point < platform.waypoints.size(); ++point) {
    CHECK(game.waypoints[point].vx == platform.waypoints[point].x);
    CHECK(game.waypoints[point].vy == platform.waypoints[point].y);
    CHECK(game.waypoints[point].vz == platform.waypoints[point].z);
    CHECK(game.waypoints[point].pad == platform.waypoints[point].wait_ticks);
  }
}

void CheckFilePlatform(const content::RoomMovingPlatform& platform,
                       const VS::Field::MpdMovingPlatform& game) {
  CHECK(platform.group.value_or(kNoPlatformGroup) == game.scene_object_id);
  CHECK(platform.needs_rider == (game.needs_rider != 0));
  CHECK(platform.hidden == (game.is_hidden != 0));
  CHECK(platform.freeze_tint == (game.swaps_colors_when_frozen != 0));
  CHECK(platform.dock_waypoint == game.terminal_waypoint);
  CheckFileWaypoints(platform, game);
  CHECK(SameCell(platform.deck_cell, game.tile_cell));
}

void CheckPlatforms(const RoomNavigation& records,
                    std::span<const std::byte> section) {
  REQUIRE(section.size() ==
          records.platforms.size() * VS::Field::kMpdMovingPlatformBytes);
  for (std::size_t index = 0; index < records.platforms.size(); ++index) {
    const content::RoomMovingPlatform& platform = records.platforms[index];
    VS::Field::MpdMovingPlatform game{};
    std::memcpy(&game, section.data() + (index * sizeof game), sizeof game);
    CheckFilePlatform(platform, game);
    CheckInitialPlatform(platform, game);
  }
}

TEST_CASE("Extracted views and platforms match the Game records",
          "[content-tables][mpd][room-nav][extract]") {
  const auto& rooms = ExtractedRooms();
  if (rooms.empty()) SKIP("no extracted room files");
  for (const ExtractedRoom& room : rooms) {
    CAPTURE(room.name);
    const RoomNavigation records =
        Required(content::DecodeRoomNavigation(room.file)).records;
    CheckViews(records,
               content::MpdSection(room.file, MpdRoomSection::kViewTriggers));
    CheckPlatforms(records, content::MpdSection(
                                room.file, MpdRoomSection::kMovingPlatforms));
  }
}

}  // namespace
