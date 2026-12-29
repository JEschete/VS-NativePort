#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/EmbeddedAudio.hpp"
#include "Content/EventScript.hpp"
#include "Content/JsonText.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomGameplayFormat.hpp"
#include "Content/RoomGameplayJsonFormat.hpp"
#include "Content/RoomReferences.hpp"

// The minimap, sound effect, trigger and event script members of the JSON
// form.
namespace VS::Content::room_gameplay_json {
namespace {
using room_gameplay::TriggerField;
using room_gameplay::TriggerFieldKind;
using room_gameplay::TriggerFields;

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

constexpr std::array<std::string_view, 6> kTests{
    "less-or-equal", "greater-or-equal", "equal", "not-equal",
    "less",          "greater",
};
struct Disposition {
  int value;
  std::string_view name;
};
constexpr auto kKinds = std::to_array<Disposition>({
    {1, "leader"},
    {2, "neutral"},
    {4, "hostile"},
    {8, "peaceful"},
    {16, "auxiliary"},
});
constexpr int kFirstSlot = 0x1000;
constexpr int kLastSlot = kFirstSlot + 31;
constexpr int kLastFlag = 1023;
constexpr int kLastTest = 15;

JsonDocument FieldJson(TriggerFieldKind kind, int value,
                       const RoomReferences& references) {
  if (kind == TriggerFieldKind::kActor) {
    if (value < kFirstSlot) return {{"model", value}};
    if (value <= kLastSlot) return {{"slot", value - kFirstSlot}};
    return {{"reference", value}};
  }
  if (kind == TriggerFieldKind::kTest && std::cmp_less(value, kTests.size())) {
    return kTests.at(static_cast<std::size_t>(value));
  }
  if (kind == TriggerFieldKind::kDisposition) {
    const auto named = std::ranges::find(kKinds, value, &Disposition::value);
    if (named != kKinds.end()) return named->name;
  }
  if (kind == TriggerFieldKind::kItem && value >= 0) {
    return RefJson(references, kRoomItemDomain, value);
  }
  return value;
}

int ActorOf(JsonErrors& errors, const JsonDocument& json,
            const std::string& at) {
  if (json.contains("slot")) {
    JsonFields slot(errors, json, at, {"slot"});
    return kFirstSlot + slot.Integer("slot", 0, kLastSlot - kFirstSlot);
  }
  if (json.contains("model")) {
    JsonFields model(errors, json, at, {"model"});
    return model.Integer("model", 0, kFirstSlot - 1);
  }
  JsonFields other(errors, json, at, {"reference"});
  return other.Integer("reference", kLastSlot + 1, UINT16_MAX);
}

int ReadField(JsonFields& fields, const TriggerField& field,
              const RoomReferences& references) {
  const auto key = field.name;
  const auto& raw = fields.Member(key);
  const auto at = fields.Where(key);
  switch (field.kind) {
    case TriggerFieldKind::kActor:
      return ActorOf(fields.Errors(), raw, at);
    case TriggerFieldKind::kTest:
      return raw.is_string() ? static_cast<int>(fields.Name(key, kTests))
                             : fields.Integer(key, kTests.size(), kLastTest);
    case TriggerFieldKind::kFlag:
      return fields.Integer(key, 0, kLastFlag);
    case TriggerFieldKind::kItem:
      if (raw.is_string()) {
        const auto number = RefOf(fields.Errors(), raw, references,
                                  kRoomItemDomain, at, INT16_MAX);
        if (!std::in_range<std::int16_t>(number)) {
          fields.Errors().Fail(at + ": item outside the inventory query range");
          return 0;
        }
        return static_cast<int>(number);
      }
      return fields.Integer(key, INT16_MIN, INT16_MAX);
    case TriggerFieldKind::kStoreFlag:
      return fields.Integer(key, INT16_MIN, INT16_MAX);
    case TriggerFieldKind::kDisposition: {
      if (raw.is_string()) {
        const auto named =
            std::ranges::find(kKinds, fields.String(key), &Disposition::name);
        if (named != kKinds.end()) return named->value;
      } else {
        const auto number = fields.Integer(key, 0, kByteMax);
        if (std::ranges::find(kKinds, number, &Disposition::value) ==
            kKinds.end()) {
          return number;
        }
      }
      fields.Errors().Fail(at + ": expected a named actor disposition");
      return 0;
    }
    case TriggerFieldKind::kByte:
      return fields.Integer(key, 0, kByteMax);
  }
  throw std::logic_error("unknown trigger argument kind");
}

JsonDocument TriggerJson(const RoomTrigger& trigger,
                         const RoomReferences& references) {
  JsonDocument when = JsonDocument::array();
  for (const RoomTriggerCondition& condition : trigger.conditions) {
    const bool known =
        condition.type >= 1 && condition.type <= kTriggerConditionTypes;
    when.push_back(
        {{"condition",
          known ? JsonDocument(std::string(kConditions.at(condition.type - 1)))
                : JsonDocument(condition.type)},
         {"not", condition.negated},
         {"operands", TriggerArgumentsJson(condition, references)}});
  }
  const bool door = trigger.run == RoomTriggerRun::kDoorScript;
  JsonDocument target = trigger.target;
  if (!door) {
    const auto id = EventId(trigger.target);
    if (id.starts_with("event.")) target = id;
  }
  return {{"on", FlagsJson(trigger.requests, kRequests)},
          {"run", {{door ? "door_script" : "event", target}}},
          {"when", when}};
}

RoomTriggerCondition ConditionOf(JsonErrors& errors, const JsonDocument& json,
                                 const RoomReferences& references,
                                 const std::string& where) {
  JsonFields fields(errors, json, where, {"condition", "not", "operands"});
  RoomTriggerCondition condition;
  condition.type =
      static_cast<std::uint32_t>(fields.Name("condition", kConditions)) + 1;
  condition.negated = fields.Boolean("not");
  const std::string at = fields.Where("operands");
  const auto& raw = fields.Member("operands");
  if (errors.Failed()) return condition;
  if (raw.is_array()) {
    const auto count = room_gameplay::TriggerOperandBytes(condition.type);
    if (count != raw.size()) {
      errors.Fail(std::format("{}: condition type {} takes {} operands, not {}",
                              at, condition.type, count, raw.size()));
      return condition;
    }
    std::vector<std::byte> bytes;
    for (const auto& byte : raw) {
      bytes.push_back(static_cast<std::byte>(
          UnsignedOf(errors, byte, At(at, bytes.size()), kByteMax)));
    }
    condition.arguments =
        room_gameplay::DecodeTriggerArguments(condition.type, bytes);
    return condition;
  }
  const auto spec = TriggerFields(condition.type);
  std::vector<std::string_view> names;
  for (const auto& field : spec) names.push_back(field.name);
  JsonFields arguments(errors, raw, at, names);
  TriggerArguments values;
  for (const auto& field : spec) {
    values.*field.member = ReadField(arguments, field, references);
  }
  condition.arguments = values;
  return condition;
}

RoomTrigger TriggerOf(JsonErrors& errors, const JsonDocument& json,
                      const RoomReferences& references,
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
  if (!door && target.Member("event").is_string()) {
    const auto number = EventNumber(target.String("event"));
    if (!number) {
      errors.Fail(target.Where("event") + ": unknown event id");
      return trigger;
    }
    trigger.target = *number;
  } else {
    trigger.target = target.Unsigned(door ? "door_script" : "event", kWordMax);
  }
  const std::string when_at = fields.Where("when");
  const auto when = ArrayOf(errors, fields.Member("when"), when_at);
  for (std::size_t index = 0; index < when.size() && !errors.Failed();
       ++index) {
    trigger.conditions.push_back(
        ConditionOf(errors, when[index], references, At(when_at, index)));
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
  for (const auto& effect : effects) json.push_back(effect.id);
  return json;
}

std::vector<RoomSoundEffect> SoundOf(JsonErrors& errors,
                                     const JsonDocument& json,
                                     const std::string& where,
                                     const ImageFileReader& read) {
  std::vector<RoomSoundEffect> effects;
  const auto array = ArrayOf(errors, json, where);
  for (std::size_t index = 0; index < array.size() && !errors.Failed();
       ++index) {
    if (!array[index].is_string()) {
      errors.Fail(At(where, index) + ": expected a sound sequence id");
      break;
    }
    if (!read) {
      errors.Fail(At(where, index) + ": missing room sound reader");
      break;
    }
    auto effect = ReadEmbeddedAudio(read, array[index].get<std::string>());
    if (!effect) {
      errors.Fail(At(where, index) + ": " + effect.error());
      break;
    }
    effects.push_back(*std::move(effect));
  }
  return effects;
}

JsonDocument TriggerArgumentsJson(const RoomTriggerCondition& condition,
                                  const RoomReferences& references) {
  if (!condition.arguments || !room_gameplay::ValidTriggerArguments(
                                  condition.type, *condition.arguments)) {
    throw std::invalid_argument("invalid trigger arguments");
  }
  JsonDocument json = JsonDocument::object();
  for (const auto& field : TriggerFields(condition.type)) {
    json[field.name] =
        FieldJson(field.kind, (*condition.arguments).*field.member, references);
  }
  return json;
}

JsonDocument TriggersJson(std::span<const RoomTrigger> triggers,
                          const RoomReferences& references) {
  JsonDocument json = JsonDocument::array();
  for (const RoomTrigger& trigger : triggers) {
    json.push_back(TriggerJson(trigger, references));
  }
  return json;
}

std::vector<RoomTrigger> TriggersOf(JsonErrors& errors,
                                    const JsonDocument& json,
                                    const RoomReferences& references,
                                    const std::string& where) {
  std::vector<RoomTrigger> triggers;
  const auto array = ArrayOf(errors, json, where);
  for (std::size_t index = 0; index < array.size() && !errors.Failed();
       ++index) {
    triggers.push_back(
        TriggerOf(errors, array[index], references, At(where, index)));
  }
  return triggers;
}

JsonDocument ScriptJson(const std::optional<RoomEventScript>& script,
                        const RoomReferences& references) {
  if (!script) return nullptr;
  return EventScriptJson(*script, &references);
}

std::optional<RoomEventScript> ScriptOf(JsonErrors& errors,
                                        const JsonDocument& json,
                                        const RoomReferences& references,
                                        const std::string& where) {
  if (json.is_null() || errors.Failed()) return std::nullopt;
  auto script = EventScriptOf(json, where, &references);
  if (!script) {
    errors.Fail(std::move(script.error()));
    return std::nullopt;
  }
  return std::move(*script);
}

}  // namespace VS::Content::room_gameplay_json
