#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/RoomGeometry.hpp"
#include "Content/RoomNavigation.hpp"
#include "Content/RoomNavigationCodec.hpp"
#include "Content/RoomReferences.hpp"

// Reads the navigation member of the room document strictly: unknown members,
// wrong types and unknown ids are errors naming the JSON path.
namespace VS::Content {
namespace {

namespace nav = room_navigation;
template <typename Value>
using Result = std::expected<Value, std::string>;
using Status = nav::Status;
using nav::ArrayOf;
using nav::ListOf;

constexpr std::uint64_t kU32Max = std::numeric_limits<std::uint32_t>::max();
constexpr auto kI32U32Max = static_cast<std::int64_t>(kU32Max);
constexpr std::int64_t kI32Min = std::numeric_limits<std::int32_t>::min();
constexpr std::int64_t kI32Max = std::numeric_limits<std::int32_t>::max();
constexpr std::uint64_t kU8Max = std::numeric_limits<std::uint8_t>::max();
constexpr std::size_t kTileAxes = 2;
constexpr std::size_t kPositionAxes = 3;

Result<std::int32_t> Int32Of(const JsonDocument& json,
                             const std::string& where) {
  const std::optional<std::int64_t> number = JsonWholeNumber(json);
  if (!number || *number < kI32Min || *number > kI32Max) {
    return std::unexpected(std::format(
        "{} must be a whole number from {} to {}", where, kI32Min, kI32Max));
  }
  return static_cast<std::int32_t>(*number);
}

Result<std::uint32_t> Uint32Of(const JsonDocument& json,
                               const std::string& where, std::uint64_t max) {
  if (!json.is_number_unsigned() || json.get<std::uint64_t>() > max) {
    return std::unexpected(
        std::format("{} must be a whole number from 0 to {}", where, max));
  }
  return static_cast<std::uint32_t>(json.get<std::uint64_t>());
}

Result<RoomTile> TileOf(const JsonDocument& json, const std::string& where) {
  if (!json.is_array() || json.size() != kTileAxes) {
    return std::unexpected(std::format("{} must be [x, z]", where));
  }
  auto x = Int32Of(json[0], where + "[0]");
  if (!x) return std::unexpected(x.error());
  auto z = Int32Of(json[1], where + "[1]");
  if (!z) return std::unexpected(z.error());
  return RoomTile{.x = *x, .z = *z};
}

Result<RoomTile> TileMember(const JsonMembers& members, std::string_view key) {
  auto value = members.Get(key);
  if (!value) return std::unexpected(value.error());
  return TileOf(**value, members.Where(key));
}

template <typename Enum, std::size_t kCount>
Result<Enum> NamedMember(const JsonMembers& members, std::string_view key,
                         const std::array<std::string_view, kCount>& names) {
  auto name = members.String(key);
  if (!name) return std::unexpected(name.error());
  for (std::size_t index = 0; index < kCount; ++index) {
    if (names[index] == *name) return static_cast<Enum>(index);
  }
  std::string known;
  for (const std::string_view entry : names) {
    known += known.empty() ? std::string(entry) : ", " + std::string(entry);
  }
  return std::unexpected(std::format("{} must be one of {}, not \"{}\"",
                                     members.Where(key), known, *name));
}

// `key` when present and not null.
const JsonDocument* NonNull(const JsonMembers& members, std::string_view key) {
  const JsonDocument* value = members.Find(key);
  return value == nullptr || value->is_null() ? nullptr : value;
}

Result<RoomCameraBounds> BoundsOf(const JsonDocument& json,
                                  const std::string& where) {
  const JsonMembers members(json, where);
  if (auto only = members.Only({"min", "max"}); !only) {
    return std::unexpected(only.error());
  }
  auto min = TileMember(members, "min");
  if (!min) return std::unexpected(min.error());
  auto max = TileMember(members, "max");
  if (!max) return std::unexpected(max.error());
  return RoomCameraBounds{.min = *min, .max = *max};
}

Result<std::vector<std::uint8_t>> LayerOf(const JsonMembers& members,
                                          std::string_view key,
                                          std::string_view file,
                                          const RoomCollision& extent,
                                          const ImageFileReader& read) {
  auto name = members.String(key);
  if (!name) return std::unexpected(name.error());
  if (*name != file) {
    return std::unexpected(
        std::format("{} must be \"{}\"", members.Where(key), file));
  }
  const auto png = read(*name);
  if (!png) {
    return std::unexpected(
        std::format("{}: {} is missing", members.Where(key), *name));
  }
  return nav::SamplesOfPng(*png, extent.columns, extent.rows,
                           members.Where(key));
}

Result<std::optional<RoomCollision>> CollisionOf(const JsonDocument& json,
                                                 const std::string& where,
                                                 const ImageFileReader& read) {
  if (json.is_null()) return std::optional<RoomCollision>{};
  const JsonMembers members(json, where);
  if (auto only = members.Only({"columns", "rows", "height_origin",
                                "floor_samples", "ceiling_samples"});
      !only) {
    return std::unexpected(only.error());
  }
  auto columns = members.Integer("columns", 1, kI32Max);
  if (!columns) return std::unexpected(columns.error());
  auto rows = members.Integer("rows", 1, kI32Max);
  if (!rows) return std::unexpected(rows.error());
  auto origin = members.Integer("height_origin", kI32Min, kI32Max);
  if (!origin) return std::unexpected(origin.error());
  RoomCollision collision;
  collision.columns = static_cast<std::uint32_t>(*columns);
  collision.rows = static_cast<std::uint32_t>(*rows);
  collision.height_origin = static_cast<std::int32_t>(*origin);
  auto floor = LayerOf(members, "floor_samples", kRoomCollisionFloorFile,
                       collision, read);
  if (!floor) return std::unexpected(floor.error());
  collision.floor = std::move(*floor);
  auto ceiling = LayerOf(members, "ceiling_samples", kRoomCollisionCeilingFile,
                         collision, read);
  if (!ceiling) return std::unexpected(ceiling.error());
  collision.ceiling = std::move(*ceiling);
  return std::optional<RoomCollision>{std::move(collision)};
}

// Rows of `columns` entries; only the last row may be short when `ragged`.
template <typename Value, typename Read>
Result<std::vector<Value>> RowsOf(const JsonDocument& json,
                                  const std::string& where,
                                  std::uint32_t columns, bool ragged,
                                  Read read) {
  std::vector<Value> values;
  for (std::size_t row = 0; row < json.size(); ++row) {
    const JsonDocument& entries = json[row];
    const std::string path = std::format("{}[{}]", where, row);
    const bool last = row + 1 == json.size();
    if (!entries.is_array() || entries.empty() || entries.size() > columns ||
        (entries.size() != columns && !(ragged && last))) {
      return std::unexpected(
          std::format("{} must be an array of {} entries", path, columns));
    }
    for (std::size_t column = 0; column < entries.size(); ++column) {
      auto value = read(entries[column], std::format("{}[{}]", path, column));
      if (!value) return std::unexpected(value.error());
      values.push_back(std::move(*value));
    }
  }
  return values;
}

Result<RoomAiRouteEnd> EndOf(const JsonDocument& json,
                             const std::string& where) {
  const JsonMembers members(json, where);
  if (auto only =
          members.Only({"tile", "step_kind", "step_length", "platform_gate"});
      !only) {
    return std::unexpected(only.error());
  }
  auto tile = TileMember(members, "tile");
  if (!tile) return std::unexpected(tile.error());
  auto kind = members.Unsigned("step_kind", kU32Max);
  if (!kind) return std::unexpected(kind.error());
  RoomAiRouteEnd end;
  end.tile = *tile;
  end.step_kind = static_cast<std::uint32_t>(*kind);
  if (members.Find("platform_gate") != nullptr) {
    if (members.Find("step_length") != nullptr) {
      return std::unexpected(
          std::format("{} has both step_length and platform_gate", where));
    }
    auto gate = members.Unsigned("platform_gate", kU32Max);
    if (!gate) return std::unexpected(gate.error());
    end.platform_gate = static_cast<std::uint32_t>(*gate);
    return end;
  }
  auto length = members.Integer("step_length", 1, kI32U32Max);
  if (!length) return std::unexpected(length.error());
  end.step_length = static_cast<std::uint32_t>(*length);
  return end;
}

Result<RoomAiRoute> RouteOf(const JsonDocument& json,
                            const std::string& where) {
  const JsonMembers members(json, where);
  if (auto only = members.Only({"from_area", "to_area", "ends"}); !only) {
    return std::unexpected(only.error());
  }
  auto from = members.Unsigned("from_area", kU32Max);
  if (!from) return std::unexpected(from.error());
  auto to = members.Unsigned("to_area", kU32Max);
  if (!to) return std::unexpected(to.error());
  auto ends = ArrayOf(members, "ends");
  if (!ends) return std::unexpected(ends.error());
  if ((*ends)->empty() || (*ends)->size() > 2) {
    return std::unexpected(
        std::format("{} must hold one or two ends", members.Where("ends")));
  }
  auto first = EndOf((**ends)[0], members.Where("ends") + "[0]");
  if (!first) return std::unexpected(first.error());
  RoomAiRoute route;
  route.from_area = static_cast<std::uint32_t>(*from);
  route.to_area = static_cast<std::uint32_t>(*to);
  route.first = *first;
  if ((*ends)->size() == 2) {
    auto second = EndOf((**ends)[1], members.Where("ends") + "[1]");
    if (!second) return std::unexpected(second.error());
    route.second = *second;
  }
  return route;
}

Result<RoomAiWaypointSlots> SlotsOf(const JsonDocument& json,
                                    const std::string& where) {
  if (!json.is_array()) {
    return std::unexpected(std::format("{} must be an array", where));
  }
  RoomAiWaypointSlots slots;
  for (std::size_t slot = 0; slot < json.size(); ++slot) {
    if (json[slot].is_null()) {
      slots.emplace_back();
      continue;
    }
    auto tile = TileOf(json[slot], std::format("{}[{}]", where, slot));
    if (!tile) return std::unexpected(tile.error());
    slots.emplace_back(*tile);
  }
  return slots;
}

Result<RoomAiPlatformLink> LinkOf(const JsonDocument& json,
                                  const std::string& where) {
  const JsonMembers members(json, where);
  if (auto only = members.Only({"platform", "link", "ground", "deck"}); !only) {
    return std::unexpected(only.error());
  }
  auto platform = members.Unsigned("platform", kU32Max);
  if (!platform) return std::unexpected(platform.error());
  auto link = members.Unsigned("link", 1);
  if (!link) return std::unexpected(link.error());
  auto ground = TileMember(members, "ground");
  if (!ground) return std::unexpected(ground.error());
  auto deck = TileMember(members, "deck");
  if (!deck) return std::unexpected(deck.error());
  return RoomAiPlatformLink{.platform = static_cast<std::uint32_t>(*platform),
                            .link = static_cast<std::uint32_t>(*link),
                            .ground = *ground,
                            .deck = *deck};
}

Status AiSettingsOf(const JsonMembers& members, RoomAiNavigation& ai) {
  auto non_spell = members.Boolean("allows_non_spell_actions");
  if (!non_spell) return std::unexpected(non_spell.error());
  auto delay = members.Unsigned("default_action_delay", kU32Max);
  if (!delay) return std::unexpected(delay.error());
  auto limit = members.Unsigned("engagement_limit", kU32Max);
  if (!limit) return std::unexpected(limit.error());
  auto bounds_json = members.Get("bounds");
  if (!bounds_json) return std::unexpected(bounds_json.error());
  auto bounds = BoundsOf(**bounds_json, members.Where("bounds"));
  if (!bounds) return std::unexpected(bounds.error());
  ai.allows_non_spell_actions = *non_spell;
  ai.default_action_delay = static_cast<std::uint32_t>(*delay);
  ai.engagement_limit = static_cast<std::uint32_t>(*limit);
  ai.bounds = *bounds;
  return {};
}

Status AiListsOf(const JsonMembers& members, std::uint32_t columns,
                 RoomAiNavigation& ai) {
  auto routes = ListOf<RoomAiRoute>(members, "routes", RouteOf);
  if (!routes) return std::unexpected(routes.error());
  auto patrol = ListOf<RoomAiWaypointSlots>(members, "patrol_routes", SlotsOf);
  if (!patrol) return std::unexpected(patrol.error());
  auto room_json = members.Get("room_waypoints");
  if (!room_json) return std::unexpected(room_json.error());
  auto room = SlotsOf(**room_json, members.Where("room_waypoints"));
  if (!room) return std::unexpected(room.error());
  auto links = ListOf<RoomAiPlatformLink>(members, "platform_links", LinkOf);
  if (!links) return std::unexpected(links.error());
  auto blocked_json = ArrayOf(members, "blocked_directions");
  if (!blocked_json) return std::unexpected(blocked_json.error());
  auto blocked = RowsOf<std::uint8_t>(
      **blocked_json, members.Where("blocked_directions"), columns, true,
      [](const JsonDocument& json, const std::string& where) {
        return Uint32Of(json, where, kU8Max);
      });
  if (!blocked) return std::unexpected(blocked.error());
  ai.routes = std::move(*routes);
  ai.patrol_routes = std::move(*patrol);
  ai.room_waypoints = std::move(*room);
  ai.platform_links = std::move(*links);
  ai.blocked_directions = std::move(*blocked);
  return {};
}

Result<std::optional<RoomAiNavigation>> AiOf(const JsonDocument& json,
                                             const std::string& where,
                                             std::uint32_t columns) {
  if (json.is_null()) return std::optional<RoomAiNavigation>{};
  const JsonMembers members(json, where);
  if (auto only = members.Only(
          {"allows_non_spell_actions", "default_action_delay",
           "engagement_limit", "bounds", "routes", "patrol_routes",
           "room_waypoints", "platform_links", "blocked_directions"});
      !only) {
    return std::unexpected(only.error());
  }
  RoomAiNavigation ai;
  if (auto settings = AiSettingsOf(members, ai); !settings) {
    return std::unexpected(settings.error());
  }
  if (auto lists = AiListsOf(members, columns, ai); !lists) {
    return std::unexpected(lists.error());
  }
  return std::optional<RoomAiNavigation>{std::move(ai)};
}

Result<RoomFloorTrigger> TrapOf(const JsonDocument& json,
                                const std::string& where,
                                const RoomReferences& references,
                                RoomFloorTrigger trigger) {
  constexpr std::int64_t kFirstAction = kRoomTrapActionBase;
  constexpr std::int64_t kLastAction = kFirstAction + kRoomTrapKinds - 1;
  const JsonMembers members(json, where);
  if (auto only = members.Only({"action", "ai_mark", "disabled"}); !only) {
    return std::unexpected(only.error());
  }
  auto id = members.String("action");
  if (!id) return std::unexpected(id.error());
  auto action = references.LegacyOf(kRoomActionDomain, *id);
  if (!action) {
    return std::unexpected(
        std::format("{}: {}", members.Where("action"), action.error()));
  }
  if (*action < kFirstAction || *action > kLastAction) {
    return std::unexpected(std::format(
        "{}: {} is action {}, not one of the trap actions {} to {}",
        members.Where("action"), *id, *action, kFirstAction, kLastAction));
  }
  auto mark =
      NamedMember<RoomTrapAiMark>(members, "ai_mark", nav::kTrapAiMarkNames);
  if (!mark) return std::unexpected(mark.error());
  auto disabled = members.Boolean("disabled");
  if (!disabled) return std::unexpected(disabled.error());
  trigger.trap_kind = static_cast<std::uint32_t>(*action - kFirstAction);
  trigger.ai_mark = *mark;
  trigger.disabled = *disabled;
  return trigger;
}

Result<RoomFloorTrigger> FloorOf(const JsonDocument& json,
                                 const std::string& where,
                                 const RoomReferences& references) {
  const JsonMembers members(json, where);
  if (auto only = members.Only({"tile", "layer", "trap", "save_point"});
      !only) {
    return std::unexpected(only.error());
  }
  auto tile = TileMember(members, "tile");
  if (!tile) return std::unexpected(tile.error());
  auto layer = members.Integer("layer", kI32Min, kI32Max);
  if (!layer) return std::unexpected(layer.error());
  RoomFloorTrigger trigger{.tile = *tile,
                           .layer = static_cast<std::int32_t>(*layer)};
  const JsonDocument* trap = members.Find("trap");
  if ((trap == nullptr) == (members.Find("save_point") == nullptr)) {
    return std::unexpected(
        std::format("{} must hold one of trap and save_point", where));
  }
  if (trap != nullptr) {
    return TrapOf(*trap, members.Where("trap"), references, trigger);
  }
  auto id = members.Unsigned("save_point", kU32Max);
  if (!id) return std::unexpected(id.error());
  trigger.kind = RoomFloorTriggerKind::kSavePoint;
  trigger.save_point_id = static_cast<std::uint32_t>(*id);
  return trigger;
}

Result<std::optional<std::uint32_t>> OptionalIndex(const JsonMembers& members,
                                                   std::string_view key) {
  if (auto value = members.Get(key); !value) {
    return std::unexpected(value.error());
  }
  if (NonNull(members, key) == nullptr) return std::optional<std::uint32_t>{};
  auto index = members.Unsigned(key, kU32Max);
  if (!index) return std::unexpected(index.error());
  return std::optional<std::uint32_t>(static_cast<std::uint32_t>(*index));
}

Result<std::int64_t> ItemOf(const JsonMembers& members,
                            const RoomReferences& references) {
  if (auto value = members.Get("item"); !value) {
    return std::unexpected(value.error());
  }
  if (NonNull(members, "item") == nullptr) return 0;
  auto id = members.String("item");
  if (!id) return std::unexpected(id.error());
  auto legacy = references.LegacyOf(kRoomItemDomain, *id);
  if (!legacy) {
    return std::unexpected(
        std::format("{}: {}", members.Where("item"), legacy.error()));
  }
  return *legacy;
}

Status LockFlagsOf(const JsonMembers& members, RoomLockTrigger& lock) {
  auto companion = NamedMember<RoomDoorCompanion>(members, "companion",
                                                  nav::kCompanionNames);
  if (!companion) return std::unexpected(companion.error());
  auto kind = NamedMember<RoomLockKind>(members, "lock", nav::kLockKindNames);
  if (!kind) return std::unexpected(kind.error());
  auto effect = members.Unsigned("open_effect", kU32Max);
  if (!effect) return std::unexpected(effect.error());
  auto enabled = members.Boolean("enabled");
  if (!enabled) return std::unexpected(enabled.error());
  lock.companion = *companion;
  lock.lock = *kind;
  lock.open_effect = static_cast<std::uint32_t>(*effect);
  lock.enabled = *enabled;
  return {};
}

Result<RoomLockTrigger> LockOf(const JsonDocument& json,
                               const std::string& where,
                               const RoomReferences& references) {
  const JsonMembers members(json, where);
  if (auto only = members.Only({"tile", "layer", "companion", "lock", "item",
                                "open_effect", "linked_lock", "enabled"});
      !only) {
    return std::unexpected(only.error());
  }
  auto tile = TileMember(members, "tile");
  if (!tile) return std::unexpected(tile.error());
  auto layer = members.Integer("layer", kI32Min, kI32Max);
  if (!layer) return std::unexpected(layer.error());
  RoomLockTrigger lock;
  lock.tile = *tile;
  lock.layer = static_cast<std::int32_t>(*layer);
  if (auto flags = LockFlagsOf(members, lock); !flags) {
    return std::unexpected(flags.error());
  }
  auto item = ItemOf(members, references);
  if (!item) return std::unexpected(item.error());
  auto link = OptionalIndex(members, "linked_lock");
  if (!link) return std::unexpected(link.error());
  lock.item = *item;
  lock.linked_lock = *link;
  return lock;
}

Result<RoomViewOcclusion> ViewOf(const JsonDocument& json,
                                 const std::string& where) {
  const JsonMembers members(json, where);
  if (auto only = members.Only(
          {"tile", "layer", "camera_yaw", "camera", "hide_groups"});
      !only) {
    return std::unexpected(only.error());
  }
  auto tile = TileMember(members, "tile");
  if (!tile) return std::unexpected(tile.error());
  auto layer = members.Unsigned("layer", kU32Max);
  if (!layer) return std::unexpected(layer.error());
  auto yaw = members.Get("camera_yaw");
  if (!yaw) return std::unexpected(yaw.error());
  auto eighth = RoomCameraEighthOf(**yaw, members.Where("camera_yaw"));
  if (!eighth) return std::unexpected(eighth.error());
  auto camera = NamedMember<std::size_t>(members, "camera", nav::kCameraNames);
  if (!camera) return std::unexpected(camera.error());
  auto groups = ListOf<std::uint32_t>(
      members, "hide_groups",
      [](const JsonDocument& value, const std::string& path) {
        return Uint32Of(value, path, kU32Max);
      });
  if (!groups) return std::unexpected(groups.error());
  return RoomViewOcclusion{.tile = *tile,
                           .layer = static_cast<std::uint32_t>(*layer),
                           .facing = nav::HalfTurnEighth(*eighth),
                           .far_camera = *camera != 0,
                           .hide_groups = std::move(*groups)};
}

Result<std::int32_t> FixedOf(const JsonDocument& json,
                             const std::string& where) {
  const double scaled =
      json.is_number() ? json.get<double>() * nav::kFixedOne : 0.5;
  if (!json.is_number() || scaled != std::floor(scaled) ||
      scaled < static_cast<double>(kI32Min) ||
      scaled > static_cast<double>(kI32Max)) {
    return std::unexpected(std::format(
        "{} must be a world-unit position in whole 1/4096 steps", where));
  }
  return static_cast<std::int32_t>(scaled);
}

Result<RoomPlatformWaypoint> WaypointOf(const JsonDocument& json,
                                        const std::string& where) {
  const JsonMembers members(json, where);
  if (auto only = members.Only({"position", "wait_ticks"}); !only) {
    return std::unexpected(only.error());
  }
  auto position = members.Get("position");
  if (!position) return std::unexpected(position.error());
  const std::string path = members.Where("position");
  if (!(*position)->is_array() || (*position)->size() != kPositionAxes) {
    return std::unexpected(std::format("{} must be [x, y, z]", path));
  }
  std::array<std::int32_t, kPositionAxes> axes{};
  for (std::size_t axis = 0; axis < kPositionAxes; ++axis) {
    auto value = FixedOf((**position)[axis], std::format("{}[{}]", path, axis));
    if (!value) return std::unexpected(value.error());
    axes[axis] = *value;
  }
  auto wait = members.Integer("wait_ticks", kI32Min, kI32Max);
  if (!wait) return std::unexpected(wait.error());
  return RoomPlatformWaypoint{.x = axes[0],
                              .y = axes[1],
                              .z = axes[2],
                              .wait_ticks = static_cast<std::int32_t>(*wait)};
}

Status PlatformFlagsOf(const JsonMembers& members,
                       RoomMovingPlatform& platform) {
  auto rider = members.Boolean("needs_rider");
  if (!rider) return std::unexpected(rider.error());
  auto hidden = members.Boolean("hidden");
  if (!hidden) return std::unexpected(hidden.error());
  auto tint = members.Boolean("freeze_tint");
  if (!tint) return std::unexpected(tint.error());
  auto dock = members.Unsigned("dock_waypoint", kU32Max);
  if (!dock) return std::unexpected(dock.error());
  auto group = OptionalIndex(members, "group");
  if (!group) return std::unexpected(group.error());
  auto deck = members.Get("deck_cell");
  if (!deck) return std::unexpected(deck.error());
  auto cell = nav::CellOf(**deck, members.Where("deck_cell"));
  if (!cell) return std::unexpected(cell.error());
  platform.group = *group;
  platform.needs_rider = *rider;
  platform.hidden = *hidden;
  platform.freeze_tint = *tint;
  platform.dock_waypoint = static_cast<std::uint32_t>(*dock);
  platform.deck_cell = *cell;
  return {};
}

Result<RoomMovingPlatform> PlatformOf(const JsonDocument& json,
                                      const std::string& where) {
  const JsonMembers members(json, where);
  if (auto only = members.Only({"group", "needs_rider", "hidden", "freeze_tint",
                                "dock_waypoint", "waypoints", "travel_ticks",
                                "deck_cell"});
      !only) {
    return std::unexpected(only.error());
  }
  RoomMovingPlatform platform;
  if (auto flags = PlatformFlagsOf(members, platform); !flags) {
    return std::unexpected(flags.error());
  }
  auto waypoints =
      ListOf<RoomPlatformWaypoint>(members, "waypoints", WaypointOf);
  if (!waypoints) return std::unexpected(waypoints.error());
  auto ticks = ListOf<std::int32_t>(members, "travel_ticks", Int32Of);
  if (!ticks) return std::unexpected(ticks.error());
  platform.waypoints = std::move(*waypoints);
  platform.travel_ticks = std::move(*ticks);
  return platform;
}

Result<std::vector<RoomTileCell>> TilesOf(
    const JsonMembers& members, const std::optional<RoomCollision>& collision) {
  auto rows = ArrayOf(members, "tiles");
  if (!rows) return std::unexpected(rows.error());
  const std::uint32_t expected_rows = collision ? collision->rows : 0;
  if ((*rows)->size() != expected_rows) {
    return std::unexpected(std::format("{} must hold {} rows",
                                       members.Where("tiles"), expected_rows));
  }
  return RowsOf<RoomTileCell>(**rows, members.Where("tiles"),
                              collision ? collision->columns : 0, false,
                              nav::CellOf);
}

Status SectionsOf(const JsonMembers& members, const RoomReferences& references,
                  RoomNavigation& navigation) {
  const std::uint32_t columns =
      navigation.collision ? navigation.collision->columns : 0;
  auto ai_json = members.Get("ai");
  if (!ai_json) return std::unexpected(ai_json.error());
  auto ai = AiOf(**ai_json, members.Where("ai"), columns);
  if (!ai) return std::unexpected(ai.error());
  auto floor = ListOf<RoomFloorTrigger>(
      members, "floor_triggers",
      [&](const JsonDocument& json, const std::string& where) {
        return FloorOf(json, where, references);
      });
  if (!floor) return std::unexpected(floor.error());
  auto locks = ListOf<RoomLockTrigger>(
      members, "locks",
      [&](const JsonDocument& json, const std::string& where) {
        return LockOf(json, where, references);
      });
  if (!locks) return std::unexpected(locks.error());
  auto views = ListOf<RoomViewOcclusion>(members, "view_occlusion", ViewOf);
  if (!views) return std::unexpected(views.error());
  auto platforms = ListOf<RoomMovingPlatform>(members, "platforms", PlatformOf);
  if (!platforms) return std::unexpected(platforms.error());
  navigation.ai = std::move(*ai);
  navigation.floor_triggers = std::move(*floor);
  navigation.lock_triggers = std::move(*locks);
  navigation.view_occlusion = std::move(*views);
  navigation.platforms = std::move(*platforms);
  return {};
}

Result<std::optional<RoomCameraBounds>> CameraBoundsOf(
    const JsonMembers& members) {
  auto json = members.Get("camera_bounds");
  if (!json) return std::unexpected(json.error());
  if ((*json)->is_null()) return std::optional<RoomCameraBounds>{};
  auto bounds = BoundsOf(**json, members.Where("camera_bounds"));
  if (!bounds) return std::unexpected(bounds.error());
  return std::optional<RoomCameraBounds>{*bounds};
}

}  // namespace

namespace room_navigation {

std::expected<const JsonDocument*, std::string> ArrayOf(
    const JsonMembers& members, std::string_view key) {
  auto value = members.Get(key);
  if (!value) return std::unexpected(value.error());
  if (!(*value)->is_array()) {
    return std::unexpected(
        std::format("{} must be an array", members.Where(key)));
  }
  return *value;
}

Result<RoomTileCell> CellOf(const JsonDocument& json,
                            const std::string& where) {
  const JsonMembers members(json, where);
  if (auto only = members.Only(
          {"surface_kind", "slope", "blocks_sphere", "passability",
           "event_trigger", "door", "room_trigger", "pit", "occludes_view",
           "sphere_floor", "no_gimmick", "ai_area", "ai_no_walk",
           "ai_no_flight", "ai_target_exposed", "ai_flight_detour_stop",
           "ai_walk_detour_stop"});
      !only) {
    return std::unexpected(only.error());
  }
  RoomTileCell cell;
  for (auto [key, field] : {std::pair{"surface_kind", &cell.surface_kind},
                            std::pair{"ai_area", &cell.ai_area}}) {
    if (members.Find(key) == nullptr) continue;
    auto value = members.Unsigned(key, kU32Max);
    if (!value) return std::unexpected(value.error());
    *field = static_cast<std::uint32_t>(*value);
  }
  for (auto [key, field] :
       {std::pair{"slope", &cell.slope},
        std::pair{"blocks_sphere", &cell.blocks_sphere},
        std::pair{"event_trigger", &cell.event_trigger},
        std::pair{"door", &cell.door},
        std::pair{"room_trigger", &cell.room_trigger},
        std::pair{"pit", &cell.pit},
        std::pair{"occludes_view", &cell.occludes_view},
        std::pair{"sphere_floor", &cell.sphere_floor},
        std::pair{"no_gimmick", &cell.no_gimmick},
        std::pair{"ai_no_walk", &cell.ai_no_walk},
        std::pair{"ai_no_flight", &cell.ai_no_flight},
        std::pair{"ai_target_exposed", &cell.ai_target_exposed},
        std::pair{"ai_flight_detour_stop", &cell.ai_flight_detour_stop},
        std::pair{"ai_walk_detour_stop", &cell.ai_walk_detour_stop}}) {
    if (members.Find(key) == nullptr) continue;
    auto value = members.Boolean(key);
    if (!value) return std::unexpected(value.error());
    *field = *value;
  }
  if (members.Find("passability") != nullptr) {
    auto passability =
        NamedMember<RoomPassability>(members, "passability", kPassabilityNames);
    if (!passability) return std::unexpected(passability.error());
    cell.passability = *passability;
  }
  return cell;
}

}  // namespace room_navigation

std::expected<RoomNavigation, std::string> RoomNavigationOf(
    const JsonDocument& json, const RoomReferences& references,
    const ImageFileReader& read, std::size_t geometry_groups,
    std::string_view where) {
  const JsonMembers members(json, std::string(where));
  if (auto only = members.Only({"collision", "tiles", "camera_bounds", "ai",
                                "floor_triggers", "locks", "view_occlusion",
                                "platforms"});
      !only) {
    return std::unexpected(only.error());
  }
  RoomNavigation navigation;
  auto collision_json = members.Get("collision");
  if (!collision_json) return std::unexpected(collision_json.error());
  auto collision =
      CollisionOf(**collision_json, members.Where("collision"), read);
  if (!collision) return std::unexpected(collision.error());
  navigation.collision = std::move(*collision);
  auto tiles = TilesOf(members, navigation.collision);
  if (!tiles) return std::unexpected(tiles.error());
  navigation.tiles = std::move(*tiles);
  auto bounds = CameraBoundsOf(members);
  if (!bounds) return std::unexpected(bounds.error());
  navigation.camera_bounds = *bounds;
  if (auto sections = SectionsOf(members, references, navigation); !sections) {
    return std::unexpected(sections.error());
  }
  if (auto valid = ValidateRoomNavigation(navigation, geometry_groups);
      !valid) {
    return std::unexpected(valid.error());
  }
  return navigation;
}

}  // namespace VS::Content
