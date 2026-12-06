#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/JsonText.hpp"
#include "Content/RoomGeometry.hpp"
#include "Content/RoomNavigation.hpp"
#include "Content/RoomNavigationCodec.hpp"
#include "Content/RoomReferences.hpp"

// The navigation member of the room document (schemas/rooms/
// room-navigation.schema.json). Absent sections are null; tile cells list
// only their non-default members.
namespace VS::Content {
namespace {

namespace nav = room_navigation;

template <typename Enum, std::size_t kCount>
std::string NameOf(const std::array<std::string_view, kCount>& names,
                   Enum value) {
  return std::string(names[static_cast<std::size_t>(value)]);
}

JsonDocument TileJson(const RoomTile& tile) {
  return JsonDocument::array({tile.x, tile.z});
}

JsonDocument BoundsJson(const RoomCameraBounds& bounds) {
  return {{"min", TileJson(bounds.min)}, {"max", TileJson(bounds.max)}};
}

JsonDocument CollisionJson(const std::optional<RoomCollision>& collision) {
  if (!collision) return nullptr;
  return {{"columns", collision->columns},
          {"rows", collision->rows},
          {"height_origin", collision->height_origin},
          {"floor_samples", std::string(kRoomCollisionFloorFile)},
          {"ceiling_samples", std::string(kRoomCollisionCeilingFile)}};
}

// Rows of `columns` entries by z; the last row may be short.
template <typename Value, typename Convert>
JsonDocument Rows(const std::vector<Value>& values, std::uint32_t columns,
                  Convert convert) {
  JsonDocument rows = JsonDocument::array();
  JsonDocument row = JsonDocument::array();
  for (const Value& value : values) {
    row.push_back(convert(value));
    if (row.size() == columns) {
      rows.push_back(std::move(row));
      row = JsonDocument::array();
    }
  }
  if (!row.empty()) rows.push_back(std::move(row));
  return rows;
}

JsonDocument EndJson(const RoomAiRouteEnd& end) {
  JsonDocument json{{"tile", TileJson(end.tile)}, {"step_kind", end.step_kind}};
  if (end.platform_gate) {
    json["platform_gate"] = *end.platform_gate;
  } else {
    json["step_length"] = end.step_length;
  }
  return json;
}

JsonDocument RouteJson(const RoomAiRoute& route) {
  JsonDocument ends = JsonDocument::array({EndJson(route.first)});
  if (route.second) ends.push_back(EndJson(*route.second));
  return {{"from_area", route.from_area},
          {"to_area", route.to_area},
          {"ends", std::move(ends)}};
}

JsonDocument SlotsJson(const RoomAiWaypointSlots& slots) {
  JsonDocument json = JsonDocument::array();
  for (const auto& slot : slots) {
    json.push_back(slot ? TileJson(*slot) : JsonDocument(nullptr));
  }
  return json;
}

JsonDocument AiJson(const std::optional<RoomAiNavigation>& ai,
                    std::uint32_t columns) {
  if (!ai) return nullptr;
  JsonDocument routes = JsonDocument::array();
  for (const RoomAiRoute& route : ai->routes) {
    routes.push_back(RouteJson(route));
  }
  JsonDocument patrol = JsonDocument::array();
  for (const auto& row : ai->patrol_routes) patrol.push_back(SlotsJson(row));
  JsonDocument links = JsonDocument::array();
  for (const RoomAiPlatformLink& link : ai->platform_links) {
    links.push_back({{"platform", link.platform},
                     {"link", link.link},
                     {"ground", TileJson(link.ground)},
                     {"deck", TileJson(link.deck)}});
  }
  return {
      {"allows_non_spell_actions", ai->allows_non_spell_actions},
      {"default_action_delay", ai->default_action_delay},
      {"engagement_limit", ai->engagement_limit},
      {"bounds", BoundsJson(ai->bounds)},
      {"routes", std::move(routes)},
      {"patrol_routes", std::move(patrol)},
      {"room_waypoints", SlotsJson(ai->room_waypoints)},
      {"platform_links", std::move(links)},
      {"blocked_directions", Rows(ai->blocked_directions, columns,
                                  [](std::uint8_t value) { return value; })}};
}

std::expected<JsonDocument, std::string> FloorJson(
    const RoomFloorTrigger& trigger, const RoomReferences& references) {
  JsonDocument json{{"tile", TileJson(trigger.tile)}, {"layer", trigger.layer}};
  if (trigger.kind == RoomFloorTriggerKind::kSavePoint) {
    json["save_point"] = trigger.save_point_id;
    return json;
  }
  auto action =
      references.IdOf(kRoomActionDomain, std::int64_t{trigger.trap_kind} +
                                             std::int64_t{kRoomTrapActionBase});
  if (!action) return std::unexpected(action.error());
  json["trap"] = {{"action", *std::move(action)},
                  {"ai_mark", NameOf(nav::kTrapAiMarkNames, trigger.ai_mark)},
                  {"disabled", trigger.disabled}};
  return json;
}

std::expected<JsonDocument, std::string> LockJson(
    const RoomLockTrigger& lock, const RoomReferences& references) {
  JsonDocument item = nullptr;
  if (lock.item != 0) {
    auto id = references.IdOf(kRoomItemDomain, lock.item);
    if (!id) return std::unexpected(id.error());
    item = *id;
  }
  return JsonDocument{
      {"tile", TileJson(lock.tile)},
      {"layer", lock.layer},
      {"companion", NameOf(nav::kCompanionNames, lock.companion)},
      {"lock", NameOf(nav::kLockKindNames, lock.lock)},
      {"item", std::move(item)},
      {"open_effect", lock.open_effect},
      {"linked_lock", lock.linked_lock ? JsonDocument(*lock.linked_lock)
                                       : JsonDocument(nullptr)},
      {"enabled", lock.enabled}};
}

JsonDocument ViewJson(const RoomViewOcclusion& view) {
  return {{"tile", TileJson(view.tile)},
          {"layer", view.layer},
          {"camera_yaw", RoomCameraYaw(nav::HalfTurnEighth(view.facing))},
          {"camera", NameOf(nav::kCameraNames, view.far_camera)},
          {"hide_groups", view.hide_groups}};
}

JsonDocument PlatformJson(const RoomMovingPlatform& platform) {
  using nav::kFixedOne;
  JsonDocument waypoints = JsonDocument::array();
  for (const RoomPlatformWaypoint& point : platform.waypoints) {
    waypoints.push_back(
        {{"position",
          JsonDocument::array(
              {point.x / kFixedOne, point.y / kFixedOne, point.z / kFixedOne})},
         {"wait_ticks", point.wait_ticks}});
  }
  return {{"group", platform.group ? JsonDocument(*platform.group)
                                   : JsonDocument(nullptr)},
          {"needs_rider", platform.needs_rider},
          {"hidden", platform.hidden},
          {"freeze_tint", platform.freeze_tint},
          {"dock_waypoint", platform.dock_waypoint},
          {"waypoints", std::move(waypoints)},
          {"travel_ticks", platform.travel_ticks},
          {"deck_cell", nav::CellJson(platform.deck_cell)}};
}

}  // namespace

namespace room_navigation {

JsonDocument CellJson(const RoomTileCell& cell) {
  JsonDocument json = JsonDocument::object();
  const auto flag = [&](std::string_view key, bool value) {
    if (value) json[std::string(key)] = true;
  };
  const auto number = [&](std::string_view key, std::uint32_t value) {
    if (value != 0) json[std::string(key)] = value;
  };
  number("surface_kind", cell.surface_kind);
  flag("slope", cell.slope);
  flag("blocks_sphere", cell.blocks_sphere);
  if (cell.passability != RoomPassability::kOpen) {
    json["passability"] = NameOf(kPassabilityNames, cell.passability);
  }
  flag("event_trigger", cell.event_trigger);
  flag("door", cell.door);
  flag("room_trigger", cell.room_trigger);
  flag("pit", cell.pit);
  flag("occludes_view", cell.occludes_view);
  flag("sphere_floor", cell.sphere_floor);
  flag("no_gimmick", cell.no_gimmick);
  number("ai_area", cell.ai_area);
  flag("ai_no_walk", cell.ai_no_walk);
  flag("ai_no_flight", cell.ai_no_flight);
  flag("ai_target_exposed", cell.ai_target_exposed);
  flag("ai_flight_detour_stop", cell.ai_flight_detour_stop);
  flag("ai_walk_detour_stop", cell.ai_walk_detour_stop);
  return json;
}

}  // namespace room_navigation

std::expected<JsonDocument, std::string> RoomNavigationJson(
    const RoomNavigation& navigation, const RoomReferences& references) {
  const std::uint32_t columns =
      navigation.collision ? navigation.collision->columns : 0;
  JsonDocument floors = JsonDocument::array();
  for (std::size_t index = 0; index < navigation.floor_triggers.size();
       ++index) {
    auto floor = FloorJson(navigation.floor_triggers[index], references);
    if (!floor) {
      return std::unexpected(std::format("navigation.floor_triggers {}: {}",
                                         index, floor.error()));
    }
    floors.push_back(*std::move(floor));
  }
  JsonDocument locks = JsonDocument::array();
  for (std::size_t index = 0; index < navigation.lock_triggers.size();
       ++index) {
    auto lock = LockJson(navigation.lock_triggers[index], references);
    if (!lock) {
      return std::unexpected(
          std::format("navigation.locks {}: {}", index, lock.error()));
    }
    locks.push_back(std::move(*lock));
  }
  JsonDocument json{
      {"collision", CollisionJson(navigation.collision)},
      {"tiles", Rows(navigation.tiles, columns, nav::CellJson)},
      {"camera_bounds", navigation.camera_bounds
                            ? BoundsJson(*navigation.camera_bounds)
                            : JsonDocument(nullptr)},
      {"ai", AiJson(navigation.ai, columns)},
      {"floor_triggers", std::move(floors)},
      {"locks", std::move(locks)},
      {"view_occlusion", JsonDocument::array()},
      {"platforms", JsonDocument::array()}};
  for (const RoomViewOcclusion& view : navigation.view_occlusion) {
    json["view_occlusion"].push_back(ViewJson(view));
  }
  for (const RoomMovingPlatform& platform : navigation.platforms) {
    json["platforms"].push_back(PlatformJson(platform));
  }
  return json;
}

}  // namespace VS::Content
