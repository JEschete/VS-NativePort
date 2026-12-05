#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/JsonText.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomGameplayFormat.hpp"
#include "Content/RoomGameplayJsonFormat.hpp"
#include "Content/RoomReferences.hpp"

// The minimap, sound effect, trigger and event script members of the JSON
// form.
namespace VS::Content::room_gameplay_json {
namespace {

constexpr std::int64_t kByteMax = 0xFF;
constexpr std::int64_t kWordMax = 0xFFFFFFFF;
constexpr std::int64_t kSignedWordMin = -0x80000000LL;
constexpr std::int64_t kSignedWordMax = 0x7FFFFFFF;
// A minimap record's map number 0 is slot -1.
constexpr std::int32_t kFirstMinimapSlot = -1;
constexpr std::size_t kVertexAxes = 3;  // x, y and z

constexpr std::array<std::string_view, 5> kDoorStates{
    "hidden-1", "hidden-2", "special", "hidden-8", "entered",
};
constexpr std::array<std::string_view, 6> kRequests{
    "room-entry",  "player-tile", "interaction",
    "actor-state", "scene-timer", "field-frame",
};
// RoomTriggers.cpp Condition 1-16.
constexpr std::array<std::string_view, kTriggerConditionTypes> kConditions{
    "player-tile",     "player-rectangle",  "flag-immediate",
    "actor-presence",  "disposition-count", "actor-pair",
    "actor-hp",        "context-tile",      "player-state",
    "inventory-count", "gimmick-position",  "gimmick-height",
    "actor-tile",      "actor-rectangle",   "flag-pair",
    "actor-retention",
};

template <std::size_t kCount>
JsonDocument TuplesJson(
    std::span<const std::array<std::uint32_t, kCount>> rows) {
  JsonDocument json = JsonDocument::array();
  for (const auto& row : rows) json.push_back(row);
  return json;
}

template <std::size_t kCount>
std::vector<std::array<std::uint32_t, kCount>> TuplesOf(
    JsonErrors& errors, const JsonDocument& json, const std::string& where) {
  std::vector<std::array<std::uint32_t, kCount>> rows;
  const auto array = ArrayOf(errors, json, where);
  for (std::size_t index = 0; index < array.size() && !errors.Failed();
       ++index) {
    const std::string at = At(where, index);
    const auto row = ArrayOf(errors, array[index], at);
    if (!errors.Failed() && row.size() != kCount) {
      errors.Fail(std::format("{} must hold {} indices", at, kCount));
    }
    std::array<std::uint32_t, kCount> values{};
    for (std::size_t each = 0; each < row.size() && !errors.Failed(); ++each) {
      values.at(each) = UnsignedOf(errors, row[each], At(at, each), kWordMax);
    }
    rows.push_back(values);
  }
  return rows;
}

JsonDocument MinimapDoorJson(const RoomMinimapDoor& door) {
  return {{"vertex", door.vertex},
          {"links_to",
           door.links_to ? JsonDocument(*door.links_to) : JsonDocument()},
          {"state", FlagsJson(door.state, kDoorStates)},
          {"gate", door.gate}};
}

RoomMinimapDoor MinimapDoorOf(JsonErrors& errors, const JsonDocument& json,
                              const std::string& where) {
  JsonFields fields(errors, json, where,
                    {"vertex", "links_to", "state", "gate"});
  RoomMinimapDoor door;
  door.vertex = fields.Unsigned("vertex", kWordMax);
  if (!fields.IsNull("links_to")) {
    door.links_to = fields.Unsigned("links_to", kWordMax);
  }
  door.state = FlagsOf(errors, fields.Member("state"), fields.Where("state"),
                       kDoorStates);
  door.gate = fields.Unsigned("gate", kWordMax);
  return door;
}

JsonDocument MinimapRoomJson(const RoomMinimapRoom& room,
                             const RoomReferences& references) {
  JsonDocument vertices = JsonDocument::array();
  for (const RoomMinimapVertex& vertex : room.vertices) {
    vertices.push_back(JsonDocument::array({vertex.x, vertex.y, vertex.z}));
  }
  JsonDocument doors = JsonDocument::array();
  for (const RoomMinimapDoor& door : room.doors) {
    doors.push_back(MinimapDoorJson(door));
  }
  return {
      {"room", RoomRefJson(references, room.zone, room.slot)},
      {"vertices", vertices},
      {"triangles", TuplesJson<kRoomMinimapTriangleCorners>(room.triangles)},
      {"quads", TuplesJson<kRoomMinimapQuadCorners>(room.quads)},
      {"bright_lines", TuplesJson<2>(room.bright_lines)},
      {"dim_lines", TuplesJson<2>(room.dim_lines)},
      {"doors", doors}};
}

RoomMinimapRoom MinimapRoomOf(JsonErrors& errors, const JsonDocument& json,
                              const RoomReferences& references,
                              const std::string& where) {
  JsonFields fields(errors, json, where,
                    {"room", "vertices", "triangles", "quads", "bright_lines",
                     "dim_lines", "doors"});
  RoomMinimapRoom room;
  const RoomRef ref = RoomRefOf(errors, fields.Member("room"), references,
                                fields.Where("room"), kFirstMinimapSlot);
  room.zone = ref.zone;
  room.slot = ref.slot;
  const std::string vertices_at = fields.Where("vertices");
  const auto vertices = ArrayOf(errors, fields.Member("vertices"), vertices_at);
  for (std::size_t index = 0; index < vertices.size() && !errors.Failed();
       ++index) {
    const std::string at = At(vertices_at, index);
    const auto xyz = ArrayOf(errors, vertices[index], at);
    if (!errors.Failed() && xyz.size() != kVertexAxes) {
      errors.Fail(std::format("{} must hold x, y and z", at));
    }
    if (errors.Failed()) break;
    room.vertices.push_back({.x = IntegerOf(errors, xyz[0], At(at, 0),
                                            kSignedWordMin, kSignedWordMax),
                             .y = IntegerOf(errors, xyz[1], At(at, 1),
                                            kSignedWordMin, kSignedWordMax),
                             .z = IntegerOf(errors, xyz[2], At(at, 2),
                                            kSignedWordMin, kSignedWordMax)});
  }
  room.triangles = TuplesOf<kRoomMinimapTriangleCorners>(
      errors, fields.Member("triangles"), fields.Where("triangles"));
  room.quads = TuplesOf<kRoomMinimapQuadCorners>(errors, fields.Member("quads"),
                                                 fields.Where("quads"));
  room.bright_lines = TuplesOf<2>(errors, fields.Member("bright_lines"),
                                  fields.Where("bright_lines"));
  room.dim_lines = TuplesOf<2>(errors, fields.Member("dim_lines"),
                               fields.Where("dim_lines"));
  const std::string doors_at = fields.Where("doors");
  const auto doors = ArrayOf(errors, fields.Member("doors"), doors_at);
  for (std::size_t index = 0; index < doors.size() && !errors.Failed();
       ++index) {
    room.doors.push_back(
        MinimapDoorOf(errors, doors[index], At(doors_at, index)));
  }
  return room;
}

JsonDocument TriggerJson(const RoomTrigger& trigger) {
  JsonDocument when = JsonDocument::array();
  for (const RoomTriggerCondition& condition : trigger.conditions) {
    const bool known =
        condition.type >= 1 && condition.type <= kTriggerConditionTypes;
    when.push_back(
        {{"condition",
          known ? JsonDocument(std::string(kConditions.at(condition.type - 1)))
                : JsonDocument(condition.type)},
         {"not", condition.negated},
         {"operands", condition.operands}});
  }
  const bool door = trigger.run == RoomTriggerRun::kDoorScript;
  return {{"on", FlagsJson(trigger.requests, kRequests)},
          {"run", {{door ? "door_script" : "event", trigger.target}}},
          {"when", when}};
}

RoomTriggerCondition ConditionOf(JsonErrors& errors, const JsonDocument& json,
                                 const std::string& where) {
  JsonFields fields(errors, json, where, {"condition", "not", "operands"});
  RoomTriggerCondition condition;
  condition.type =
      static_cast<std::uint32_t>(fields.Name("condition", kConditions)) + 1;
  condition.negated = fields.Boolean("not");
  const std::string at = fields.Where("operands");
  const auto operands = ArrayOf(errors, fields.Member("operands"), at);
  for (std::size_t index = 0; index < operands.size() && !errors.Failed();
       ++index) {
    condition.operands.push_back(static_cast<std::uint8_t>(
        UnsignedOf(errors, operands[index], At(at, index), kByteMax)));
  }
  return condition;
}

RoomTrigger TriggerOf(JsonErrors& errors, const JsonDocument& json,
                      const std::string& where) {
  JsonFields fields(errors, json, where, {"on", "run", "when"});
  RoomTrigger trigger;
  trigger.requests =
      FlagsOf(errors, fields.Member("on"), fields.Where("on"), kRequests);
  const JsonDocument& run = fields.Member("run");
  const std::string run_at = fields.Where("run");
  const bool door = run.is_object() && run.contains("door_script");
  JsonFields target(errors, run, run_at, {door ? "door_script" : "event"});
  trigger.run = door ? RoomTriggerRun::kDoorScript : RoomTriggerRun::kEventFile;
  trigger.target = target.Unsigned(door ? "door_script" : "event", kWordMax);
  const std::string when_at = fields.Where("when");
  const auto when = ArrayOf(errors, fields.Member("when"), when_at);
  for (std::size_t index = 0; index < when.size() && !errors.Failed();
       ++index) {
    trigger.conditions.push_back(
        ConditionOf(errors, when[index], At(when_at, index)));
  }
  return trigger;
}

}  // namespace

JsonDocument MinimapJson(std::span<const RoomMinimapRoom> rooms,
                         const RoomReferences& references) {
  JsonDocument json = JsonDocument::array();
  for (const RoomMinimapRoom& room : rooms) {
    json.push_back(MinimapRoomJson(room, references));
  }
  return json;
}

std::vector<RoomMinimapRoom> MinimapOf(JsonErrors& errors,
                                       const JsonDocument& json,
                                       const RoomReferences& references,
                                       const std::string& where) {
  std::vector<RoomMinimapRoom> rooms;
  const auto array = ArrayOf(errors, json, where);
  for (std::size_t index = 0; index < array.size() && !errors.Failed();
       ++index) {
    rooms.push_back(
        MinimapRoomOf(errors, array[index], references, At(where, index)));
  }
  return rooms;
}

JsonDocument SoundJson(std::span<const RoomSoundEffect> effects) {
  JsonDocument json = JsonDocument::array();
  for (const RoomSoundEffect& effect : effects) {
    json.push_back({{"sample_bank", effect.sample_bank},
                    {"entries", effect.entries},
                    {"programs", room_gameplay::HexOf(effect.programs)}});
  }
  return json;
}

std::vector<RoomSoundEffect> SoundOf(JsonErrors& errors,
                                     const JsonDocument& json,
                                     const std::string& where) {
  std::vector<RoomSoundEffect> effects;
  const auto array = ArrayOf(errors, json, where);
  for (std::size_t index = 0; index < array.size() && !errors.Failed();
       ++index) {
    JsonFields fields(errors, array[index], At(where, index),
                      {"sample_bank", "entries", "programs"});
    RoomSoundEffect effect;
    effect.sample_bank = fields.Unsigned("sample_bank", kWordMax);
    effect.entries = fields.Unsigned("entries", kWordMax);
    effect.programs = fields.Hex("programs");
    effects.push_back(std::move(effect));
  }
  return effects;
}

JsonDocument TriggersJson(std::span<const RoomTrigger> triggers) {
  JsonDocument json = JsonDocument::array();
  for (const RoomTrigger& trigger : triggers) {
    json.push_back(TriggerJson(trigger));
  }
  return json;
}

std::vector<RoomTrigger> TriggersOf(JsonErrors& errors,
                                    const JsonDocument& json,
                                    const std::string& where) {
  std::vector<RoomTrigger> triggers;
  const auto array = ArrayOf(errors, json, where);
  for (std::size_t index = 0; index < array.size() && !errors.Failed();
       ++index) {
    triggers.push_back(TriggerOf(errors, array[index], At(where, index)));
  }
  return triggers;
}

JsonDocument ScriptJson(const std::optional<RoomEventScript>& script) {
  if (!script) return nullptr;
  return {{"code", room_gameplay::HexOf(script->code)},
          {"dialog_strings", room_gameplay::HexOf(script->dialog_strings)},
          {"frame_styles", room_gameplay::HexOf(script->frame_styles)},
          {"vibrations", room_gameplay::HexOf(script->vibrations)}};
}

std::optional<RoomEventScript> ScriptOf(JsonErrors& errors,
                                        const JsonDocument& json,
                                        const std::string& where) {
  if (json.is_null() || errors.Failed()) return std::nullopt;
  JsonFields fields(errors, json, where,
                    {"code", "dialog_strings", "frame_styles", "vibrations"});
  RoomEventScript script;
  script.code = fields.Hex("code");
  script.dialog_strings = fields.Hex("dialog_strings");
  script.frame_styles = fields.Hex("frame_styles");
  script.vibrations = fields.Hex("vibrations");
  return script;
}

}  // namespace VS::Content::room_gameplay_json
