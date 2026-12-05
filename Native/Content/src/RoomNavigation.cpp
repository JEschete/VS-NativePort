#include "Content/RoomNavigation.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <utility>

#include "Content/MpdFile.hpp"
#include "Content/RoomGeometryLayout.hpp"
#include "Content/RoomNavigationCodec.hpp"

namespace VS::Content {
namespace {

namespace nav = room_navigation;
using Status = nav::Status;

constexpr std::uint32_t kStepKinds = 4;
constexpr std::uint32_t kFacings = 8;
constexpr std::uint32_t kPlatformLinks = 2;
// Field/PlatformLayers.hpp kFirstPlatformLayer.
constexpr std::int32_t kFirstPlatformLayer = 2;
// The sections this family writes.
constexpr std::size_t kSections = 9;

bool InGrid(const RoomNavigation& navigation, const RoomTile& tile) {
  if (!navigation.collision) return false;
  return tile.x >= 0 && tile.z >= 0 &&
         std::cmp_less(tile.x, navigation.collision->columns) &&
         std::cmp_less(tile.z, navigation.collision->rows);
}

// The tile's row-major index in navigation.tiles, if the tile is on the grid.
std::optional<std::size_t> GridCell(const RoomNavigation& navigation,
                                    const RoomTile& tile) {
  if (!navigation.collision || !InGrid(navigation, tile)) return std::nullopt;
  return (static_cast<std::size_t>(tile.z) * navigation.collision->columns) +
         static_cast<std::size_t>(tile.x);
}

Status ValidateGrid(const RoomNavigation& navigation) {
  if (!navigation.collision) {
    if (!navigation.tiles.empty()) {
      return std::unexpected("navigation.tiles: the room has no collision");
    }
    return {};
  }
  const RoomCollision& collision = *navigation.collision;
  const std::size_t tiles = std::size_t{collision.columns} * collision.rows;
  const std::size_t samples = tiles * nav::kSamplesPerTile;
  if (tiles == 0 || collision.floor.size() != samples ||
      collision.ceiling.size() != samples) {
    return std::unexpected(std::format(
        "navigation.collision: a {}x{} grid needs {} samples a layer, not {} "
        "and {}",
        collision.columns, collision.rows, samples, collision.floor.size(),
        collision.ceiling.size()));
  }
  if (navigation.tiles.size() != tiles) {
    return std::unexpected(std::format(
        "navigation.tiles: {} cells; the {}x{} grid needs {}",
        navigation.tiles.size(), collision.columns, collision.rows, tiles));
  }
  for (std::size_t index = 0; index < tiles; ++index) {
    if (static_cast<std::uint8_t>(navigation.tiles[index].passability) >
        static_cast<std::uint8_t>(RoomPassability::kClosed)) {
      return std::unexpected(
          std::format("navigation.tiles {}: unknown passability", index));
    }
  }
  return {};
}

Status ValidateBounds(const RoomCameraBounds& bounds, std::string_view where) {
  if (bounds.min.x > bounds.max.x || bounds.min.z > bounds.max.z) {
    return std::unexpected(std::format("{}: min ({}, {}) is past max ({}, {})",
                                       where, bounds.min.x, bounds.min.z,
                                       bounds.max.x, bounds.max.z));
  }
  return {};
}

Status ValidateRouteEnd(const RoomAiRouteEnd& end, std::string_view where) {
  if (end.step_kind >= kStepKinds) {
    return std::unexpected(
        std::format("{}: step kind {} is not 0 to 3", where, end.step_kind));
  }
  if (end.step_length < 1 || (end.platform_gate && end.step_length != 1)) {
    return std::unexpected(std::format(
        "{}: step length {}; walking ends step 1 or more tiles and gate ends 1",
        where, end.step_length));
  }
  return {};
}

Status ValidateRoutes(const RoomAiNavigation& ai) {
  std::set<std::pair<std::uint32_t, std::uint32_t>> seen;
  for (std::size_t index = 0; index < ai.routes.size(); ++index) {
    const RoomAiRoute& route = ai.routes[index];
    const std::string where = std::format("navigation.ai.routes {}", index);
    if (!seen.emplace(route.from_area, route.to_area).second) {
      return std::unexpected(std::format("{}: area {} to {} is routed twice",
                                         where, route.from_area,
                                         route.to_area));
    }
    if (auto first = ValidateRouteEnd(route.first, where); !first) {
      return first;
    }
    if (route.second) {
      if (auto second = ValidateRouteEnd(*route.second, where); !second) {
        return second;
      }
    }
  }
  return {};
}

Status ValidateAi(const RoomNavigation& navigation) {
  if (!navigation.ai) return {};
  const RoomAiNavigation& ai = *navigation.ai;
  if (ai.blocked_directions.size() > navigation.tiles.size()) {
    return std::unexpected(std::format(
        "navigation.ai.blocked_directions: {} tiles; the grid has {}",
        ai.blocked_directions.size(), navigation.tiles.size()));
  }
  if (auto bounds = ValidateBounds(ai.bounds, "navigation.ai.bounds");
      !bounds) {
    return bounds;
  }
  if (auto routes = ValidateRoutes(ai); !routes) {
    return routes;
  }
  std::set<std::pair<std::uint32_t, std::uint32_t>> seen;
  for (std::size_t index = 0; index < ai.platform_links.size(); ++index) {
    const RoomAiPlatformLink& link = ai.platform_links[index];
    if (link.link >= kPlatformLinks ||
        !seen.emplace(link.platform, link.link).second) {
      return std::unexpected(std::format(
          "navigation.ai.platform_links {}: link {} of platform {} is not 0 "
          "or 1 or is listed twice",
          index, link.link, link.platform));
    }
  }
  return {};
}

Status ValidateFloorTriggers(const RoomNavigation& navigation) {
  std::set<std::uint32_t> save_ids;
  for (std::size_t index = 0; index < navigation.floor_triggers.size();
       ++index) {
    const RoomFloorTrigger& trigger = navigation.floor_triggers[index];
    const std::string where =
        std::format("navigation.floor_triggers {}", index);
    const std::optional<std::size_t> grid_cell =
        GridCell(navigation, trigger.tile);
    if (!grid_cell) {
      return std::unexpected(
          std::format("{}: tile ({}, {}) is outside the grid", where,
                      trigger.tile.x, trigger.tile.z));
    }
    // The trigger checks test the cell bit before they look for a record
    // (ChestInteractions.cpp TryAshleyTileTrap), so without it the record
    // never fires. Layers from 2 up read the platform's deck cell
    // (Field/CollisionMap.cpp CollisionCellAt).
    const RoomTileCell* cell = nullptr;
    if (trigger.layer < kFirstPlatformLayer) {
      cell = &navigation.tiles[*grid_cell];
    } else if (const auto platform = static_cast<std::size_t>(
                   trigger.layer - kFirstPlatformLayer);
               platform < navigation.platforms.size()) {
      cell = &navigation.platforms[platform].deck_cell;
    }
    if (cell == nullptr || !cell->room_trigger) {
      return std::unexpected(std::format(
          "{}: tile ({}, {}) layer {} has no room_trigger cell, so the "
          "trigger could never fire",
          where, trigger.tile.x, trigger.tile.z, trigger.layer));
    }
    if (trigger.kind == RoomFloorTriggerKind::kSavePoint &&
        (trigger.save_point_id == 0 ||
         !save_ids.insert(trigger.save_point_id).second)) {
      return std::unexpected(
          std::format("{}: save point id {} is 0 or used twice", where,
                      trigger.save_point_id));
    }
  }
  return {};
}

Status ValidateLock(const RoomNavigation& navigation, std::size_t index) {
  const RoomLockTrigger& lock = navigation.lock_triggers[index];
  const std::string where = std::format("navigation.locks {}", index);
  if (!InGrid(navigation, lock.tile)) {
    return std::unexpected(std::format("{}: tile ({}, {}) is outside the grid",
                                       where, lock.tile.x, lock.tile.z));
  }
  if ((lock.lock == RoomLockKind::kItem ||
       lock.lock == RoomLockKind::kItemOrMagic) &&
      lock.item == 0) {
    return std::unexpected(
        std::format("{}: an item lock names no item", where));
  }
  if (lock.linked_lock) {
    const std::uint32_t link = *lock.linked_lock;
    if (link >= navigation.lock_triggers.size() || link == index ||
        navigation.lock_triggers[link].linked_lock != index) {
      return std::unexpected(
          std::format("{}: linked lock {} is not another lock that links back",
                      where, link));
    }
  }
  return {};
}

Status ValidateViews(const RoomNavigation& navigation,
                     std::size_t geometry_groups) {
  for (std::size_t index = 0; index < navigation.view_occlusion.size();
       ++index) {
    const RoomViewOcclusion& view = navigation.view_occlusion[index];
    const std::string where =
        std::format("navigation.view_occlusion {}", index);
    if (view.facing >= kFacings) {
      return std::unexpected(
          std::format("{}: facing {} is not 0 to 7", where, view.facing));
    }
    for (const std::uint32_t group : view.hide_groups) {
      if (group >= geometry_groups) {
        return std::unexpected(
            std::format("{}: group {} is not one of the {} geometry groups",
                        where, group, geometry_groups));
      }
    }
  }
  return {};
}

Status ValidatePlatforms(const RoomNavigation& navigation,
                         std::size_t geometry_groups) {
  for (std::size_t index = 0; index < navigation.platforms.size(); ++index) {
    const RoomMovingPlatform& platform = navigation.platforms[index];
    const std::string where = std::format("navigation.platforms {}", index);
    if (platform.group && *platform.group >= geometry_groups) {
      return std::unexpected(
          std::format("{}: group {} is not one of the {} geometry groups",
                      where, *platform.group, geometry_groups));
    }
    const std::size_t points = platform.waypoints.size();
    if (platform.deck_cell.door) {
      return std::unexpected(std::format(
          "{}: the deck cell's door bit is the live docked bit, not content",
          where));
    }
    if (points < 2 || platform.travel_ticks.size() != 2 * (points - 1)) {
      return std::unexpected(std::format(
          "{}: {} waypoints and {} travel ticks; a path needs 2 or more "
          "waypoints and a forward and a backward segment per gap",
          where, points, platform.travel_ticks.size()));
    }
  }
  return {};
}

using Encoded = std::expected<nav::Bytes, std::string>;

Status CheckDomains(const RoomNavigation& navigation) {
  for (auto status :
       {nav::CheckGridDomains(navigation), nav::CheckAiDomains(navigation),
        nav::CheckTriggerDomains(navigation),
        nav::CheckPlatformDomains(navigation)}) {
    if (!status) return status;
  }
  return {};
}

Status Put(MpdFile& file, MpdRoomSection section, Encoded bytes) {
  if (!bytes) return std::unexpected(bytes.error());
  (*file.room)[static_cast<std::size_t>(section)] = std::move(*bytes);
  return {};
}

nav::Bytes Section7Of(const RoomNavigation& navigation,
                      const RoomNavigationImport* import) {
  if (import != nullptr && import->section7) return *import->section7;
  return nav::CanonicalSection7(navigation);
}

std::expected<std::size_t, std::string> GeometryGroups(const MpdFile& file) {
  const auto layout =
      MeasureRoomGeometry(MpdSection(file, MpdRoomSection::kGeometry));
  if (!layout) return std::unexpected(layout.error());
  return layout->groups.size();
}

void KeepCollision(std::span<const std::byte> stored,
                   const RoomNavigation& records,
                   RoomNavigationImport& import) {
  if (!records.collision) return;
  const auto canonical = nav::CanonicalCollision(*records.collision);
  if (!canonical || !std::ranges::equal(*canonical, stored)) {
    import.collision = nav::Bytes(stored.begin(), stored.end());
  }
}

Status DecodeSections(const MpdFile& file, RoomNavigationDecoded& decoded) {
  RoomNavigation& records = decoded.records;
  RoomNavigationImport& import = decoded.import;
  const auto section = [&](MpdRoomSection id) { return MpdSection(file, id); };
  auto collision = nav::DecodeCollision(section(MpdRoomSection::kCollisionMap));
  if (!collision) return std::unexpected(collision.error());
  records.collision = std::move(*collision);
  KeepCollision(section(MpdRoomSection::kCollisionMap), records, import);
  auto bounds = nav::DecodeCameraBounds(section(MpdRoomSection::kZoneBounds));
  if (!bounds) return std::unexpected(bounds.error());
  records.camera_bounds = *bounds;
  if (auto tiles = nav::DecodeTiles(section(MpdRoomSection::kTileCells),
                                    records, import);
      !tiles) {
    return tiles;
  }
  if (auto ai = nav::DecodeAi(section(MpdRoomSection::kAiNavigation), records,
                              import);
      !ai) {
    return ai;
  }
  if (auto floor = nav::DecodeFloorTriggers(
          section(MpdRoomSection::kFloorTriggers), records, import);
      !floor) {
    return floor;
  }
  if (auto locks = nav::DecodeLockTriggers(
          section(MpdRoomSection::kLockTriggers), records, import);
      !locks) {
    return locks;
  }
  if (auto views = nav::DecodeViewTriggers(
          section(MpdRoomSection::kViewTriggers), records);
      !views) {
    return views;
  }
  if (auto platforms = nav::DecodePlatforms(
          section(MpdRoomSection::kMovingPlatforms), records, import);
      !platforms) {
    return platforms;
  }
  const auto section7 = section(MpdRoomSection::kSection7);
  if (!std::ranges::equal(section7, nav::CanonicalSection7(records))) {
    import.section7 = nav::Bytes(section7.begin(), section7.end());
  }
  return {};
}

}  // namespace

std::expected<RoomNavigationDecoded, std::string> DecodeRoomNavigation(
    const MpdFile& file) {
  RoomNavigationDecoded decoded;
  if (!file.room) return decoded;
  const auto groups = GeometryGroups(file);
  if (!groups) return std::unexpected(groups.error());
  if (auto sections = DecodeSections(file, decoded); !sections) {
    return std::unexpected(sections.error());
  }
  if (auto valid = ValidateRoomNavigation(decoded.records, *groups); !valid) {
    return std::unexpected(valid.error());
  }
  return decoded;
}

std::expected<void, std::string> ValidateRoomNavigation(
    const RoomNavigation& navigation, std::size_t geometry_groups) {
  if (auto grid = ValidateGrid(navigation); !grid) {
    return grid;
  }
  if (navigation.camera_bounds) {
    if (auto bounds = ValidateBounds(*navigation.camera_bounds,
                                     "navigation.camera_bounds");
        !bounds) {
      return bounds;
    }
  }
  if (auto ai = ValidateAi(navigation); !ai) {
    return ai;
  }
  if (auto floor = ValidateFloorTriggers(navigation); !floor) {
    return floor;
  }
  for (std::size_t index = 0; index < navigation.lock_triggers.size();
       ++index) {
    if (auto lock = ValidateLock(navigation, index); !lock) {
      return lock;
    }
  }
  if (auto views = ValidateViews(navigation, geometry_groups); !views) {
    return views;
  }
  if (auto platforms = ValidatePlatforms(navigation, geometry_groups);
      !platforms) {
    return platforms;
  }
  return CheckDomains(navigation);
}

std::expected<void, std::string> EncodeRoomNavigation(
    const RoomNavigation& navigation, const RoomNavigationImport* import,
    MpdFile& file) {
  if (!file.room && navigation == RoomNavigation{}) return {};
  if (auto domains = CheckDomains(navigation); !domains) {
    return domains;
  }
  MpdFile encoded = file;
  if (!encoded.room) encoded.room.emplace();
  const std::array<std::pair<MpdRoomSection, Encoded>, kSections> sections{
      {{MpdRoomSection::kCollisionMap,
        nav::EncodeCollision(navigation.collision, import)},
       {MpdRoomSection::kTileCells, nav::EncodeTiles(navigation, import)},
       {MpdRoomSection::kZoneBounds,
        nav::EncodeCameraBounds(navigation.camera_bounds)},
       {MpdRoomSection::kSection7, Section7Of(navigation, import)},
       {MpdRoomSection::kAiNavigation, nav::EncodeAi(navigation, import)},
       {MpdRoomSection::kFloorTriggers,
        nav::EncodeFloorTriggers(navigation, import)},
       {MpdRoomSection::kLockTriggers,
        nav::EncodeLockTriggers(navigation, import)},
       {MpdRoomSection::kViewTriggers, nav::EncodeViewTriggers(navigation)},
       {MpdRoomSection::kMovingPlatforms,
        nav::EncodePlatforms(navigation, import)}}};
  for (const auto& [id, bytes] : sections) {
    if (auto put = Put(encoded, id, bytes); !put) {
      return put;
    }
  }
  file = std::move(encoded);
  return {};
}

}  // namespace VS::Content
