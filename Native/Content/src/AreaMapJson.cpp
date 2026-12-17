#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/AreaMap.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/EventScript.hpp"
#include "Content/JsonText.hpp"
#include "Content/RoomGameplayJsonFormat.hpp"
#include "Content/RoomReferences.hpp"

// The area map document (areas/<slug>.json), its import record and schema.
namespace VS::Content {
namespace {

using Json = JsonDocument;
using room_gameplay_json::ArrayOf;
using room_gameplay_json::At;
using room_gameplay_json::FlagsJson;
using room_gameplay_json::FlagsOf;
using room_gameplay_json::IntegerOf;
using room_gameplay_json::JsonErrors;
using room_gameplay_json::JsonFields;
using room_gameplay_json::RoomRef;
using room_gameplay_json::RoomRefJson;
using room_gameplay_json::RoomRefOf;
using room_gameplay_json::TuplesJson;
using room_gameplay_json::TuplesOf;

constexpr std::int64_t kByteMax = std::numeric_limits<std::uint8_t>::max();
constexpr std::int64_t kWordMax = std::numeric_limits<std::uint32_t>::max();
// The map view projects 16-bit coordinates.
using MapCoordinate = std::numeric_limits<std::int16_t>;
constexpr std::int64_t kSignedWordMin = MapCoordinate::min();
constexpr std::int64_t kSignedWordMax = MapCoordinate::max();
constexpr std::size_t kVertexAxes = 3;
constexpr std::array<std::string_view, 9> kRoomKeys{
    "room",  "name",     "next",      "vertices", "triangles",
    "quads", "outlines", "dim_edges", "markers",
};

Json MarkerJson(const AreaMapMarker& marker) {
  return {{"vertex", marker.vertex},
          {"kinds", FlagsJson(marker.kinds, kAreaMapMarkerKindNames)},
          {"leads_to", marker.leads_to ? Json(*marker.leads_to) : Json()},
          {"door_state", marker.door_state}};
}

AreaMapMarker MarkerOf(JsonErrors& errors, const Json& json,
                       const std::string& where) {
  JsonFields fields(errors, json, where,
                    {"vertex", "kinds", "leads_to", "door_state"});
  AreaMapMarker marker;
  marker.vertex = fields.Unsigned("vertex", kWordMax);
  marker.kinds = static_cast<std::uint8_t>(
      FlagsOf(errors, fields.Member("kinds"), fields.Where("kinds"),
              kAreaMapMarkerKindNames));
  if (!fields.IsNull("leads_to")) marker.leads_to = fields.String("leads_to");
  marker.door_state =
      static_cast<std::uint8_t>(fields.Unsigned("door_state", kByteMax));
  return marker;
}

Json RoomJson(const AreaMap& area, const AreaMapRoom& room,
              const RoomReferences& references) {
  Json vertices = Json::array();
  for (const AreaMapVertex& vertex : room.vertices) {
    vertices.push_back(Json::array({vertex.x, vertex.y, vertex.z}));
  }
  Json markers = Json::array();
  for (const AreaMapMarker& marker : room.markers) {
    markers.push_back(MarkerJson(marker));
  }
  Json next;
  if (room.next) {
    const AreaMapRoom& shown = area.rooms.at(*room.next);
    next = RoomRefJson(references, shown.zone,
                       static_cast<std::int32_t>(shown.slot));
  }
  return {{"room", RoomRefJson(references, room.zone,
                               static_cast<std::int32_t>(room.slot))},
          {"name", room.name ? Json(*room.name) : Json()},
          {"next", std::move(next)},
          {"vertices", std::move(vertices)},
          {"triangles", TuplesJson<kAreaMapTriangleCorners>(room.triangles)},
          {"quads", TuplesJson<kAreaMapQuadCorners>(room.quads)},
          {"outlines", TuplesJson<2>(room.outlines)},
          {"dim_edges", TuplesJson<2>(room.dim_edges)},
          {"markers", std::move(markers)}};
}

std::vector<AreaMapVertex> VerticesOf(JsonErrors& errors, const Json& json,
                                      const std::string& where) {
  std::vector<AreaMapVertex> vertices;
  const auto array = ArrayOf(errors, json, where);
  for (std::size_t index = 0; index < array.size() && !errors.Failed();
       ++index) {
    const std::string at = At(where, index);
    const auto xyz = ArrayOf(errors, array[index], at);
    if (!errors.Failed() && xyz.size() != kVertexAxes) {
      errors.Fail(std::format("{} must hold x, y and z", at));
    }
    if (errors.Failed()) break;
    vertices.push_back({.x = IntegerOf(errors, xyz[0], At(at, 0),
                                       kSignedWordMin, kSignedWordMax),
                        .y = IntegerOf(errors, xyz[1], At(at, 1),
                                       kSignedWordMin, kSignedWordMax),
                        .z = IntegerOf(errors, xyz[2], At(at, 2),
                                       kSignedWordMin, kSignedWordMax)});
  }
  return vertices;
}

// A room, and the room its "next" names (none for null).
struct ParsedRoom {
  AreaMapRoom room;
  std::optional<RoomRef> next;
};

ParsedRoom RoomOf(JsonErrors& errors, const Json& json,
                  const RoomReferences& references, const std::string& where) {
  JsonFields fields(errors, json, where, kRoomKeys);
  ParsedRoom parsed;
  AreaMapRoom& room = parsed.room;
  const RoomRef ref = RoomRefOf(errors, fields.Member("room"), references,
                                fields.Where("room"), 0);
  room.zone = ref.zone;
  room.slot = static_cast<std::uint32_t>(ref.slot);
  if (!fields.IsNull("name")) room.name = fields.String("name");
  if (!fields.IsNull("next")) {
    parsed.next = RoomRefOf(errors, fields.Member("next"), references,
                            fields.Where("next"), 0);
  }
  room.vertices =
      VerticesOf(errors, fields.Member("vertices"), fields.Where("vertices"));
  room.triangles = TuplesOf<kAreaMapTriangleCorners>(
      errors, fields.Member("triangles"), fields.Where("triangles"));
  room.quads = TuplesOf<kAreaMapQuadCorners>(errors, fields.Member("quads"),
                                             fields.Where("quads"));
  room.outlines =
      TuplesOf<2>(errors, fields.Member("outlines"), fields.Where("outlines"));
  room.dim_edges = TuplesOf<2>(errors, fields.Member("dim_edges"),
                               fields.Where("dim_edges"));
  const std::string markers_at = fields.Where("markers");
  const auto markers = ArrayOf(errors, fields.Member("markers"), markers_at);
  for (std::size_t index = 0; index < markers.size() && !errors.Failed();
       ++index) {
    room.markers.push_back(
        MarkerOf(errors, markers[index], At(markers_at, index)));
  }
  return parsed;
}

// The rooms of `json`, each next resolved to the index of the room it names.
std::expected<std::vector<AreaMapRoom>, std::string> RoomsOf(
    const Json& json, const RoomReferences& references,
    const std::string& where) {
  JsonErrors errors;
  std::vector<ParsedRoom> parsed;
  const auto array = ArrayOf(errors, json, where);
  for (std::size_t index = 0; index < array.size() && !errors.Failed();
       ++index) {
    parsed.push_back(
        RoomOf(errors, array[index], references, At(where, index)));
  }
  if (errors.Failed()) return std::unexpected(errors.Error());
  std::map<std::pair<std::uint32_t, std::int32_t>, std::uint32_t> indices;
  for (std::size_t index = 0; index < parsed.size(); ++index) {
    const AreaMapRoom& room = parsed[index].room;
    indices.try_emplace({room.zone, static_cast<std::int32_t>(room.slot)},
                        static_cast<std::uint32_t>(index));
  }
  std::vector<AreaMapRoom> rooms;
  for (std::size_t index = 0; index < parsed.size(); ++index) {
    ParsedRoom& room = parsed[index];
    if (room.next) {
      const auto found = indices.find({room.next->zone, room.next->slot});
      if (found == indices.end()) {
        return std::unexpected(
            std::format("{}.next names zone {} slot {}, not a room of the area",
                        At(where, index), room.next->zone, room.next->slot));
      }
      room.room.next = found->second;
    }
    rooms.push_back(std::move(room.room));
  }
  return rooms;
}

Json IndexRowsSchema(std::size_t count) {
  return {{"type", "array"},
          {"items",
           {{"type", "array"},
            {"minItems", count},
            {"maxItems", count},
            {"items", {{"$ref", "#/$defs/index"}}}}}};
}

Json RoomRefSchema(std::string_view description) {
  const Json legacy = {{"type", "object"},
                       {"additionalProperties", false},
                       {"required", {"zone", "slot"}},
                       {"properties",
                        {{"zone", {{"type", "integer"}, {"minimum", 0}}},
                         {"slot", {{"type", "integer"}, {"minimum", 0}}}}}};
  return {
      {"description", description},
      {"anyOf", Json::array({{{"type", "string"}, {"minLength", 1}}, legacy})}};
}

Json MarkerSchema() {
  Json kinds = Json::array();
  for (const std::string_view kind : kAreaMapMarkerKindNames) {
    kinds.push_back(kind);
  }
  return {
      {"type", "object"},
      {"additionalProperties", false},
      {"required", {"vertex", "kinds", "leads_to", "door_state"}},
      {"properties",
       {{"vertex", {{"$ref", "#/$defs/index"}}},
        {"kinds",
         {{"description",
           "ashley: Ashley's spot in the room the player is in; save: a save "
           "point; exit: a way to another area, labelled with its name; "
           "workshop: a workshop (also a save point and a chest); chest: a "
           "chest"},
          {"type", "array"},
          {"uniqueItems", true},
          {"items", Json::object({{"enum", std::move(kinds)}})}}},
        {"leads_to",
         {{"description",
           "the area an exit leads to (area.<slug>), or null for none"},
          {"anyOf", Json::array({{{"type", "string"},
                                  {"pattern", "^area\\.[a-z0-9._-]+$"}},
                                 Json::object({{"type", "null"}})})}}},
        {"door_state",
         {{"description",
           "the door state whose lock icon replaces the marker while that "
           "door is locked; 0 for none"},
          {"type", "integer"},
          {"minimum", 0},
          {"maximum", kByteMax}}}}}};
}

Json RoomSchema() {
  Json required = Json::array();
  for (const std::string_view key : kRoomKeys) required.push_back(key);
  return {
      {"type", "object"},
      {"additionalProperties", false},
      {"required", std::move(required)},
      {"properties",
       {{"room", RoomRefSchema("the room this plan shows: its id, or the zone "
                               "and slot of a room without one")},
        {"name",
         {{"description",
           "the room's name as game text markup, or null for none"},
          {"type", Json::array({"string", "null"})}}},
        {"next",
         {{"description",
           "the room the map's NEXT command shows after this one; null in "
           "an area without names"},
          {"anyOf", Json::array({RoomRefSchema("a room of this area"),
                                 Json::object({{"type", "null"}})})}}},
        {"vertices",
         {{"description",
           "[x, y, z] plan points in map units, which the map view projects "
           "as 16-bit values"},
          {"type", "array"},
          {"items",
           {{"type", "array"},
            {"minItems", kVertexAxes},
            {"maxItems", kVertexAxes},
            {"items",
             {{"type", "integer"},
              {"minimum", kSignedWordMin},
              {"maximum", kSignedWordMax}}}}}}},
        {"triangles", IndexRowsSchema(kAreaMapTriangleCorners)},
        {"quads", IndexRowsSchema(kAreaMapQuadCorners)},
        {"outlines", IndexRowsSchema(2)},
        {"dim_edges", IndexRowsSchema(2)},
        {"markers",
         {{"type", "array"}, {"items", {{"$ref", "#/$defs/marker"}}}}}}}};
}

}  // namespace

std::string FormatAreaMapDocument(const AreaMap& area,
                                  const RoomReferences& references) {
  Json json = Json::object();
  json["schema"] = kAreaMapSchema;
  json["schema_version"] = kAreaMapSchemaVersion;
  json["id"] = area.id;
  if (area.origin) {
    json["source"] = area.origin->source;
    json["source_sha256"] = area.origin->source_sha256;
  }
  json["scene"] = area.scene;
  json["name"] = area.name;
  json["placeholder"] = area.placeholder;
  Json rooms = Json::array();
  for (const AreaMapRoom& room : area.rooms) {
    rooms.push_back(RoomJson(area, room, references));
  }
  json["rooms"] = std::move(rooms);
  return FormatJsonText(json) + "\n";
}

std::expected<AreaMap, std::string> ParseAreaMapDocument(
    std::span<const std::byte> text, std::string_view where,
    const RoomReferences& references) {
  auto json = ParseJsonText(text, where);
  if (!json) return std::unexpected(json.error());
  const JsonMembers members(*json, std::string(where));
  if (auto only = members.Only({"schema", "schema_version", "id", "source",
                                "source_sha256", "scene", "name", "placeholder",
                                "rooms"});
      !only) {
    return std::unexpected(only.error());
  }
  AreaMap area;
  if (members.Find("source") != nullptr ||
      members.Find("source_sha256") != nullptr) {
    auto origin =
        JsonSourceOf(members, where, kAreaMapSchema, kAreaMapSchemaVersion);
    if (!origin) return std::unexpected(origin.error());
    area.origin = *std::move(origin);
  } else if (auto checked = CheckJsonSchema(members, where, kAreaMapSchema,
                                            kAreaMapSchemaVersion);
             !checked) {
    return std::unexpected(checked.error());
  }
  auto id = members.String("id");
  if (!id) return std::unexpected(id.error());
  area.id = *std::move(id);
  auto scene = members.Unsigned("scene", kWordMax);
  if (!scene) return std::unexpected(scene.error());
  area.scene = static_cast<std::uint32_t>(*scene);
  auto name = members.String("name");
  if (!name) return std::unexpected(name.error());
  area.name = *std::move(name);
  auto placeholder = members.Boolean("placeholder");
  if (!placeholder) return std::unexpected(placeholder.error());
  area.placeholder = *placeholder;
  auto rooms_json = members.Get("rooms");
  if (!rooms_json) return std::unexpected(rooms_json.error());
  auto rooms = RoomsOf(**rooms_json, references, members.Where("rooms"));
  if (!rooms) return std::unexpected(rooms.error());
  area.rooms = *std::move(rooms);
  if (auto valid = ValidateAreaMap(area, where); !valid) {
    return std::unexpected(valid.error());
  }
  return area;
}

std::string FormatAreaMapImport(std::string_view id,
                                const EventScriptImport& import) {
  Json json = Json::object();
  json["schema"] = kAreaMapImportSchema;
  json["schema_version"] = kAreaMapImportSchemaVersion;
  json["id"] = id;
  json["import"] = EventScriptImportJson(import);
  return FormatJsonText(json) + "\n";
}

std::expected<EventScriptImport, std::string> ParseAreaMapImport(
    std::span<const std::byte> text, std::string_view id,
    std::string_view where) {
  auto json = ParseJsonText(text, where);
  if (!json) return std::unexpected(json.error());
  const JsonMembers members(*json, std::string(where));
  if (auto only = members.Only({"schema", "schema_version", "id", "import"});
      !only) {
    return std::unexpected(only.error());
  }
  if (auto checked = CheckJsonSchema(members, where, kAreaMapImportSchema,
                                     kAreaMapImportSchemaVersion);
      !checked) {
    return std::unexpected(checked.error());
  }
  auto named = members.String("id");
  if (!named) return std::unexpected(named.error());
  if (*named != id) {
    return std::unexpected(std::format("{} is '{}'; expected '{}'",
                                       members.Where("id"), *named, id));
  }
  auto import = members.Get("import");
  if (!import) return std::unexpected(import.error());
  return EventScriptImportOf(**import, members.Where("import"));
}

std::string FormatAreaMapSchema() {
  Json defs = Json::object();
  defs["index"] = {{"type", "integer"}, {"minimum", 0}};
  defs["marker"] = MarkerSchema();
  defs["room"] = RoomSchema();
  Json schema = Json::object();
  schema["$schema"] = "https://json-schema.org/draft/2020-12/schema";
  schema["$id"] = kAreaMapSchemaId;
  schema["title"] = "Area map";
  schema["description"] =
      "The map terminal's plans for one area: each room's name, its plan as "
      "vertices with filled triangles and quads, outline and dim edges, and "
      "markers for Ashley, save points, exits, workshops, chests and locked "
      "doors. NEXT steps through the rooms in their next order. Triangles, "
      "quads, edges and markers name vertices by their index in the room's "
      "vertices.";
  schema["type"] = "object";
  schema["additionalProperties"] = false;
  schema["required"] = {"schema", "schema_version", "id",   "scene",
                        "name",   "placeholder",    "rooms"};
  schema["dependentRequired"] = {{"source", {"source_sha256"}},
                                 {"source_sha256", {"source"}}};
  schema["properties"] = {
      {"schema", {{"const", kAreaMapSchema}}},
      {"schema_version", {{"const", kAreaMapSchemaVersion}}},
      {"id", {{"type", "string"}, {"pattern", "^area\\.[a-z0-9._-]+$"}}},
      {"source", {{"type", "string"}}},
      {"source_sha256", {{"type", "string"}, {"pattern", "^[0-9a-f]{64}$"}}},
      {"scene",
       {{"description",
         "the area's number: its place in the map terminal's area list and "
         "in save state"},
        {"type", "integer"},
        {"minimum", 0}}},
      {"name",
       {{"description", "the area's display name"}, {"type", "string"}}},
      {"placeholder",
       {{"description", "content the game never shows"}, {"type", "boolean"}}},
      {"rooms",
       {{"type", "array"},
        {"minItems", 1},
        {"items", {{"$ref", "#/$defs/room"}}}}},
      {"display_name", {{"type", "string"}}}};
  schema["$defs"] = std::move(defs);
  return FormatJsonText(schema) + "\n";
}

}  // namespace VS::Content
