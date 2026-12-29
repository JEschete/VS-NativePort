#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/ActionCatalog.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/EventScript.hpp"
#include "Content/JsonText.hpp"
#include "Content/RoomReferences.hpp"
#include "Content/SequenceNames.hpp"
#include "Content/SplashImages.hpp"
#include "Content/ZoneTables.hpp"

namespace VS::Content {
namespace {

using Json = JsonDocument;
using NameIndex = std::map<std::string, std::int32_t, std::less<>>;

constexpr std::string_view kLabelPrefix = "label-";
constexpr std::uint64_t kByteMaximum = 255;
constexpr std::size_t kFaceCorners = 4;
constexpr std::size_t kVertexCoordinates = 2;
constexpr std::size_t kStepValues = 2;
constexpr auto kFrameStyleFirst{
    static_cast<std::size_t>(kEventFrameStyleFirst),
};
// A destination zone of 0: the room changes within the current zone.
constexpr std::string_view kCurrentZone = "current";

bool IsBranch(EventArgumentKind kind) {
  return kind == EventArgumentKind::kBranch ||
         kind == EventArgumentKind::kBranchBack;
}

// The reference domain an argument kind names; empty for other kinds.
std::string_view DomainOf(EventArgumentKind kind) {
  switch (kind) {
    case EventArgumentKind::kZone:
    case EventArgumentKind::kDestinationZone:
      return kZoneDomain;
    case EventArgumentKind::kRoom:
      return kRoomZoneRoomDomain;
    case EventArgumentKind::kItem:
      return kRoomItemDomain;
    case EventArgumentKind::kAnimationSetRequest:
      return kAnimationSetDomain;
    case EventArgumentKind::kMusic:
      return kMusicDomain;
    case EventArgumentKind::kSoundBank:
      return kSoundBankDomain;
    case EventArgumentKind::kSplashImage:
      return kSplashImageDomain;
    case EventArgumentKind::kEffect:
      return kEffectDomain;
    default:
      return {};
  }
}

// The zone an instruction's room argument counts its slot in: the zone
// argument, none for the current zone. Both opcodes with a room argument
// have a zone argument.
std::optional<std::uint32_t> InstructionZone(
    const EventOpcodeSpec& spec, std::span<const std::int32_t> arguments) {
  for (std::size_t slot = 0; slot < spec.arguments.size(); ++slot) {
    const EventArgumentKind kind = spec.arguments[slot].kind;
    const std::int32_t value = arguments[slot];
    if ((kind == EventArgumentKind::kZone && value >= 0) ||
        (kind == EventArgumentKind::kDestinationZone && value > 0)) {
      return static_cast<std::uint32_t>(value);
    }
  }
  return std::nullopt;
}

// The schema's description of a catalog argument named by id.
std::string IdDescription(EventArgumentKind kind, std::string_view domain) {
  if (kind == EventArgumentKind::kDestinationZone) {
    return std::format("\"{}\" or a {} id", kCurrentZone, domain);
  }
  if (kind == EventArgumentKind::kRoom) {
    return std::format(
        "a room id of the zone argument's zone; for \"{}\", of the zone "
        "of the room whose script it is",
        kCurrentZone);
  }
  return std::format("{} {} id",
                     kind == EventArgumentKind::kEffect ? "an" : "a", domain);
}

// The id `references` binds to a catalog argument's number, else none.
std::optional<std::string> ReferenceId(const EventArgumentSpec& argument,
                                       std::int32_t value,
                                       const RoomReferences* references,
                                       std::optional<std::uint32_t> zone) {
  if (references == nullptr) return std::nullopt;
  std::int64_t key = value;
  std::string_view domain = DomainOf(argument.kind);
  if (argument.kind == EventArgumentKind::kRoom) {
    if (value < 0 || value > kRoomSlotLimit) return std::nullopt;
    if (zone) {
      key = RoomZoneRoomKey(*zone, static_cast<std::uint32_t>(value));
    } else {
      // The current zone: a room script's own (kHomeZoneRoomDomain).
      domain = kHomeZoneRoomDomain;
    }
  }
  auto id = references->IdOf(domain, key);
  if (!id) return std::nullopt;
  return *std::move(id);
}

// The names branches use: each instruction's label, or a new one for a
// target without.
std::vector<std::string> LabelNames(const EventScript& script) {
  const std::size_t count = script.instructions.size();
  std::vector<bool> targeted(count);
  std::set<std::string, std::less<>> used;
  for (const EventInstruction& instruction : script.instructions) {
    if (!instruction.label.empty()) used.insert(instruction.label);
    const EventOpcodeSpec* spec = FindEventOpcode(instruction.opcode);
    if (spec == nullptr) continue;
    for (std::size_t slot = 0; slot < spec->arguments.size(); ++slot) {
      const std::int32_t value = instruction.arguments.at(slot);
      if (IsBranch(spec->arguments[slot].kind) && value >= 0 &&
          std::cmp_less(value, count)) {
        targeted[static_cast<std::size_t>(value)] = true;
      }
    }
  }
  std::vector<std::string> names;
  std::size_t next = 0;
  for (std::size_t index = 0; index < count; ++index) {
    std::string name = script.instructions[index].label;
    while (name.empty() && targeted[index]) {
      name = std::format("{}{}", kLabelPrefix, next++);
      if (!used.insert(name).second) name.clear();
    }
    names.push_back(std::move(name));
  }
  return names;
}

struct JsonContext {
  const EventScript& script;
  std::span<const std::string> labels;
  const RoomReferences* references = nullptr;
  const ActionCatalog* actions = nullptr;
};

Json ArgumentJson(const EventArgumentSpec& argument, std::int32_t value,
                  const JsonContext& context,
                  std::optional<std::uint32_t> zone) {
  const EventScript& script = context.script;
  const std::span<const std::string> labels = context.labels;
  if (argument.kind == EventArgumentKind::kDestinationZone && value == 0) {
    return kCurrentZone;
  }
  if (!DomainOf(argument.kind).empty()) {
    if (auto id = ReferenceId(argument, value, context.references, zone)) {
      return *std::move(id);
    }
    return value;
  }
  switch (argument.kind) {
    case EventArgumentKind::kBranch:
    case EventArgumentKind::kBranchBack:
      if (value >= 0 && std::cmp_less(value, labels.size())) {
        return labels[static_cast<std::size_t>(value)];
      }
      break;
    case EventArgumentKind::kText:
      if (value >= 0 && std::cmp_less(value, script.text.size())) {
        return script.text[static_cast<std::size_t>(value)].id;
      }
      break;
    case EventArgumentKind::kEventFile:
      if (value >= 0) return EventId(static_cast<std::uint32_t>(value));
      break;
    case EventArgumentKind::kBoolean:
      return value != 0;
    case EventArgumentKind::kEnum:
      for (const EventEnumValue& named : argument.values) {
        if (named.value == value) return std::string(named.name);
      }
      break;
    case EventArgumentKind::kAction:
      if (context.actions != nullptr && value >= 0) {
        const auto* rule = context.actions->RuleByRuntimeIndex(value);
        if (rule != nullptr) {
          if (const auto legacy = context.actions->LegacyId(rule->id)) {
            return *legacy;
          }
          return rule->id;
        }
      }
      break;
    default:
      break;
  }
  return value;
}

Json InstructionJson(const EventInstruction& instruction,
                     std::string_view label, const JsonContext& context) {
  Json json = Json::object();
  if (!label.empty()) json["label"] = label;
  const EventOpcodeSpec* spec = FindEventOpcode(instruction.opcode);
  if (spec == nullptr) {
    json["op"] = instruction.opcode;
    return json;
  }
  json["op"] = spec->name;
  const std::optional<std::uint32_t> zone =
      InstructionZone(*spec, instruction.arguments);
  for (std::size_t slot = 0; slot < spec->arguments.size(); ++slot) {
    EventArgumentSpec argument = spec->arguments[slot];
    if (spec->name == "run_special_operation" && slot == 1 &&
        instruction.arguments[0] != kUnlockActionOperation) {
      argument.kind = EventArgumentKind::kUnsigned;
    }
    json[std::string(argument.name)] =
        ArgumentJson(argument, instruction.arguments.at(slot), context, zone);
  }
  return json;
}

template <std::size_t N>
Json ByteListJson(std::span<const std::array<std::uint8_t, N>> list) {
  Json json = Json::array();
  for (const auto& entry : list) {
    Json values = Json::array();
    for (const std::uint8_t value : entry) values.push_back(value);
    json.push_back(std::move(values));
  }
  return json;
}

Json FrameJson(const EventFrameShape& shape) {
  Json json = Json::object();
  json["base_vertices"] = shape.base_vertices;
  json["vertices"] =
      ByteListJson<kVertexCoordinates>(std::span(shape.vertices));
  json["faces"] = ByteListJson<kFaceCorners>(std::span(shape.faces));
  if (!shape.parts.empty()) {
    Json parts = Json::array();
    for (const EventFramePart& part : shape.parts) {
      parts.push_back(
          {{"start_edge", part.start_edge},
           {"resume_edge", part.resume_edge},
           {"vertex_count", part.vertex_count},
           {"faces", ByteListJson<kFaceCorners>(std::span(part.faces))}});
    }
    json["parts"] = std::move(parts);
  }
  return json;
}

Json EnvelopeJson(const EventVibrationEnvelope& envelope) {
  Json steps = Json::array();
  for (const EventVibrationStep& step : envelope.steps) {
    steps.push_back(Json::array({step.frames, step.level}));
  }
  return {{"steps", std::move(steps)}, {"end_level", envelope.end_level}};
}

// --- Reading

std::expected<std::uint8_t, std::string> ByteOf(const Json& json,
                                                std::string_view where) {
  const std::optional<std::int64_t> value = JsonWholeNumber(json);
  if (!value || *value < 0 || std::cmp_greater(*value, kByteMaximum)) {
    return std::unexpected(
        std::format("{} must be a whole number from 0 to 255", where));
  }
  return static_cast<std::uint8_t>(*value);
}

template <std::size_t N>
std::expected<std::vector<std::array<std::uint8_t, N>>, std::string> ByteListOf(
    const JsonMembers& members, std::string_view key, bool required) {
  const Json* list = members.Find(key);
  std::vector<std::array<std::uint8_t, N>> result;
  if (list == nullptr) {
    if (!required) return result;
    return std::unexpected(std::format("{} is missing", members.Where(key)));
  }
  if (!list->is_array()) {
    return std::unexpected(
        std::format("{} must be an array", members.Where(key)));
  }
  for (std::size_t index = 0; index < list->size(); ++index) {
    const Json& entry = (*list)[index];
    const std::string where = std::format("{}[{}]", members.Where(key), index);
    if (!entry.is_array() || entry.size() != N) {
      return std::unexpected(
          std::format("{} must be an array of {} numbers", where, N));
    }
    std::array<std::uint8_t, N> values{};
    for (std::size_t at = 0; at < N; ++at) {
      auto value = ByteOf(entry[at], std::format("{}[{}]", where, at));
      if (!value) return std::unexpected(value.error());
      values.at(at) = *value;
    }
    result.push_back(values);
  }
  return result;
}

std::expected<std::uint8_t, std::string> ByteMember(const JsonMembers& members,
                                                    std::string_view key) {
  auto value = members.Unsigned(key, kByteMaximum);
  if (!value) return std::unexpected(value.error());
  return static_cast<std::uint8_t>(*value);
}

std::expected<EventFramePart, std::string> FramePartOf(const Json& json,
                                                       std::string where) {
  const JsonMembers members(json, std::move(where));
  if (auto only =
          members.Only({"start_edge", "resume_edge", "vertex_count", "faces"});
      !only) {
    return std::unexpected(only.error());
  }
  EventFramePart part;
  auto start = ByteMember(members, "start_edge");
  if (!start) return std::unexpected(start.error());
  auto resume = ByteMember(members, "resume_edge");
  if (!resume) return std::unexpected(resume.error());
  auto vertices = ByteMember(members, "vertex_count");
  if (!vertices) return std::unexpected(vertices.error());
  auto faces = ByteListOf<kFaceCorners>(members, "faces", true);
  if (!faces) return std::unexpected(faces.error());
  part.start_edge = *start;
  part.resume_edge = *resume;
  part.vertex_count = *vertices;
  part.faces = std::move(*faces);
  return part;
}

std::expected<EventFrameShape, std::string> FrameOf(const Json& json,
                                                    std::string where) {
  const JsonMembers members(json, std::move(where));
  if (auto only = members.Only({"base_vertices", "vertices", "faces", "parts"});
      !only) {
    return std::unexpected(only.error());
  }
  EventFrameShape shape;
  auto base = ByteMember(members, "base_vertices");
  if (!base) return std::unexpected(base.error());
  shape.base_vertices = *base;
  auto vertices = ByteListOf<kVertexCoordinates>(members, "vertices", true);
  if (!vertices) return std::unexpected(vertices.error());
  shape.vertices = std::move(*vertices);
  auto faces = ByteListOf<kFaceCorners>(members, "faces", true);
  if (!faces) return std::unexpected(faces.error());
  shape.faces = std::move(*faces);
  if (const Json* parts = members.Find("parts"); parts != nullptr) {
    if (!parts->is_array()) {
      return std::unexpected(
          std::format("{} must be an array", members.Where("parts")));
    }
    for (std::size_t index = 0; index < parts->size(); ++index) {
      auto part =
          FramePartOf((*parts)[index],
                      std::format("{}[{}]", members.Where("parts"), index));
      if (!part) return std::unexpected(part.error());
      shape.parts.push_back(std::move(*part));
    }
  }
  return shape;
}

std::expected<EventVibrationEnvelope, std::string> EnvelopeOf(
    const JsonMembers& vibration, std::string_view key) {
  auto json = vibration.Get(key);
  if (!json) return std::unexpected(json.error());
  const JsonMembers members(**json, vibration.Where(key));
  if (auto only = members.Only({"steps", "end_level"}); !only) {
    return std::unexpected(only.error());
  }
  auto steps = ByteListOf<kStepValues>(members, "steps", true);
  if (!steps) return std::unexpected(steps.error());
  auto end = ByteMember(members, "end_level");
  if (!end) return std::unexpected(end.error());
  EventVibrationEnvelope envelope;
  for (const auto& step : *steps) {
    envelope.steps.push_back({.frames = step[0], .level = step[1]});
  }
  envelope.end_level = *end;
  return envelope;
}

std::expected<EventVibration, std::string> VibrationOf(const Json& json,
                                                       std::string where) {
  const JsonMembers members(json, std::move(where));
  if (auto only = members.Only({"small_motor", "large_motor"}); !only) {
    return std::unexpected(only.error());
  }
  auto small = EnvelopeOf(members, "small_motor");
  if (!small) return std::unexpected(small.error());
  auto large = EnvelopeOf(members, "large_motor");
  if (!large) return std::unexpected(large.error());
  return EventVibration{.small_motor = std::move(*small),
                        .large_motor = std::move(*large)};
}

// The members of the object `key` of `members` named by the numbers from
// `first` to `end`, each read by `read`.
template <typename Value, typename Read>
std::expected<void, std::string> NumberedOf(
    const JsonMembers& members, std::string_view key, std::size_t first,
    std::span<std::optional<Value>> into, Read read) {
  const Json* table = members.Find(key);
  if (table == nullptr) return {};
  const JsonMembers entries(*table, members.Where(key));
  std::vector<std::string> names;
  for (std::size_t index = 0; index < into.size(); ++index) {
    names.push_back(std::to_string(first + index));
  }
  const std::vector<std::string_view> keys(names.begin(), names.end());
  if (auto only = entries.Only(keys); !only) {
    return std::unexpected(only.error());
  }
  for (std::size_t index = 0; index < into.size(); ++index) {
    const Json* entry = entries.Find(names[index]);
    if (entry == nullptr) continue;
    auto value = read(*entry, entries.Where(names[index]));
    if (!value) return std::unexpected(value.error());
    into[index] = std::move(*value);
  }
  return {};
}

std::expected<std::vector<EventLine>, std::string> TextOf(
    const JsonMembers& members) {
  std::vector<EventLine> text;
  const Json* list = members.Find("text");
  if (list == nullptr) return text;
  if (!list->is_array()) {
    return std::unexpected(
        std::format("{} must be an array", members.Where("text")));
  }
  for (std::size_t index = 0; index < list->size(); ++index) {
    const JsonMembers line((*list)[index],
                           std::format("{}[{}]", members.Where("text"), index));
    if (auto only = line.Only({"id", "markup"}); !only) {
      return std::unexpected(only.error());
    }
    auto id = line.String("id");
    if (!id) return std::unexpected(id.error());
    if (id->starts_with("text.event.")) {
      if (!IsContentId(*id) || line.Find("markup")) {
        return std::unexpected(
            std::format("{}: invalid shared dialog reference '{}'",
                        members.Where("text"), *id));
      }
      text.push_back({.id = std::move(*id), .markup = {}});
      continue;
    }
    auto markup = line.String("markup");
    if (!markup) return std::unexpected(markup.error());
    text.push_back({.id = std::move(*id), .markup = std::move(*markup)});
  }
  return text;
}

struct Names {
  NameIndex labels;
  NameIndex lines;
  const RoomReferences* references = nullptr;
  const ActionCatalog* actions = nullptr;
};

std::expected<std::int32_t, std::string> NamedOf(const JsonMembers& members,
                                                 std::string_view key,
                                                 const NameIndex& names,
                                                 std::string_view what) {
  auto name = members.String(key);
  if (!name) return std::unexpected(name.error());
  const auto found = names.find(*name);
  if (found == names.end()) {
    return std::unexpected(
        std::format("{} names no {} '{}'", members.Where(key), what, *name));
  }
  return found->second;
}

// A catalog argument named by id: its number, a room's slot in `zone`.
std::expected<std::int32_t, std::string> ReferenceOf(
    const JsonMembers& members, const EventArgumentSpec& argument,
    std::string_view id, const RoomReferences* references,
    std::optional<std::uint32_t> zone) {
  const std::string where = members.Where(argument.name);
  if (argument.kind == EventArgumentKind::kDestinationZone &&
      id == kCurrentZone) {
    return 0;
  }
  const std::string_view domain = DomainOf(argument.kind);
  if (references == nullptr) {
    return std::unexpected(
        std::format("{} names {} '{}', but no {} ids are loaded", where, domain,
                    id, domain));
  }
  const bool home_room = argument.kind == EventArgumentKind::kRoom && !zone;
  const std::string canonical = domain == kSplashImageDomain
                                    ? CanonicalSplashImageId(id)
                                    : std::string(id);
  auto legacy =
      references->LegacyOf(home_room ? kHomeZoneRoomDomain : domain, canonical);
  constexpr std::string_view kSuffix = ".dat";
  if (!legacy && (domain == kMusicDomain || domain == kSoundBankDomain) &&
      id.ends_with(kSuffix)) {
    const auto source = DiscPathOfFileId(
        "asset", id.substr(0, id.size() - kSuffix.size()), ".DAT");
    if (source) {
      const auto cue = ImportedAudioId(*source);
      if (!cue.empty()) {
        legacy = references->LegacyOf(domain, std::format("asset.{}", cue));
      }
    }
  }
  if (!legacy && home_room) {
    return std::unexpected(std::format(
        "{} names room '{}', but the zone is the current zone and the "
        "script's own zone holds no such room; name the zone or give the "
        "room slot",
        where, id));
  }
  if (!legacy) {
    return std::unexpected(std::format("{}: {}", where, legacy.error()));
  }
  std::int64_t number = *legacy;
  if (argument.kind == EventArgumentKind::kRoom && zone) {
    const auto room_zone = static_cast<std::uint32_t>(number >> kRoomZoneShift);
    if (room_zone != *zone) {
      return std::unexpected(
          std::format("{} names room '{}' of zone {}, not of zone {}", where,
                      id, room_zone, *zone));
    }
    number &= kRoomSlotLimit;
  } else if (argument.kind == EventArgumentKind::kDestinationZone &&
             number == 0) {
    return std::unexpected(std::format(
        "{} names zone '{}', whose number 0 means the current zone here", where,
        id));
  }
  if (number < argument.Minimum() || number > argument.Maximum()) {
    return std::unexpected(
        std::format("{} names '{}', whose number {} is outside {} to {}", where,
                    id, number, argument.Minimum(), argument.Maximum()));
  }
  return static_cast<std::int32_t>(number);
}

std::expected<std::int32_t, std::string> ArgumentOf(
    const JsonMembers& members, const EventArgumentSpec& argument,
    const Names& names, std::optional<std::uint32_t> zone) {
  const std::string_view key = argument.name;
  if (!DomainOf(argument.kind).empty()) {
    if (const Json* value = members.Find(key);
        value != nullptr && value->is_string()) {
      return ReferenceOf(members, argument,
                         value->get_ref<const std::string&>(), names.references,
                         zone);
    }
  }
  switch (argument.kind) {
    case EventArgumentKind::kBranch:
    case EventArgumentKind::kBranchBack:
      return NamedOf(members, key, names.labels, "label");
    case EventArgumentKind::kText:
      return NamedOf(members, key, names.lines, "dialog line");
    case EventArgumentKind::kEventFile: {
      auto id = members.String(key);
      if (!id) return std::unexpected(id.error());
      const std::optional<std::uint32_t> number = EventNumber(*id);
      if (!number || *number > std::numeric_limits<std::int32_t>::max()) {
        return std::unexpected(
            std::format("{} must be an event id (scene role or event-NNNN)",
                        members.Where(key)));
      }
      return static_cast<std::int32_t>(*number);
    }
    case EventArgumentKind::kBoolean: {
      auto value = members.Boolean(key);
      if (!value) return std::unexpected(value.error());
      return *value ? 1 : 0;
    }
    case EventArgumentKind::kEnum:
      if (const Json* value = members.Find(key);
          value != nullptr && value->is_string()) {
        const auto& name = value->get_ref<const std::string&>();
        for (const EventEnumValue& named : argument.values) {
          if (named.name == name) return named.value;
        }
        return std::unexpected(std::format("{} has no value named '{}'",
                                           members.Where(key), name));
      }
      break;
    case EventArgumentKind::kAction:
      if (const Json* value = members.Find(key);
          value != nullptr && value->is_string()) {
        if (names.actions == nullptr) {
          return std::unexpected(std::format(
              "{} names an action identity, but no action catalog is loaded",
              members.Where(key)));
        }
        const auto runtime_index =
            names.actions->RuntimeIndex(value->get_ref<const std::string&>());
        if (!runtime_index) {
          return std::unexpected(std::format(
              "{} names an action that is not in the action catalog",
              members.Where(key)));
        }
        return static_cast<std::int32_t>(*runtime_index);
      }
      break;
    default:
      break;
  }
  auto value = members.Integer(key, argument.Minimum(), argument.Maximum());
  if (!value) return std::unexpected(value.error());
  if (argument.kind == EventArgumentKind::kAction) {
    if (names.actions == nullptr) {
      return std::unexpected(std::format(
          "{} maps an original action number, but no action catalog is loaded",
          members.Where(key)));
    }
    const auto* rule = names.actions->Rule(static_cast<int>(*value));
    if (rule == nullptr) {
      return std::unexpected(std::format(
          "{} names original action number {} absent from the action catalog",
          members.Where(key), *value));
    }
    const auto runtime_index = names.actions->RuntimeIndex(rule->id);
    if (!runtime_index) {
      return std::unexpected(std::format(
          "{} maps original action number {} to an unrepresentable runtime "
          "index",
          members.Where(key), *value));
    }
    return static_cast<std::int32_t>(*runtime_index);
  }
  return static_cast<std::int32_t>(*value);
}

std::expected<EventInstruction, std::string> InstructionOf(
    const JsonMembers& members, const Names& names) {
  auto op = members.String("op");
  if (!op) return std::unexpected(op.error());
  const EventOpcodeSpec* spec = FindEventOpcode(*op);
  if (spec == nullptr) {
    return std::unexpected(
        std::format("{} '{}' is not an operation", members.Where("op"), *op));
  }
  std::vector<std::string_view> keys{"label", "op"};
  for (const EventArgumentSpec& argument : spec->arguments) {
    keys.push_back(argument.name);
  }
  if (auto only = members.Only(keys); !only) {
    return std::unexpected(only.error());
  }
  EventInstruction instruction;
  instruction.opcode = spec->code;
  if (members.Find("label") != nullptr) {
    auto label = members.String("label");
    if (!label) return std::unexpected(label.error());
    instruction.label = std::move(*label);
  }
  for (std::size_t slot = 0; slot < spec->arguments.size(); ++slot) {
    EventArgumentSpec argument = spec->arguments[slot];
    if (spec->name == "run_special_operation" && slot == 1 &&
        instruction.arguments[0] != kUnlockActionOperation) {
      const Json* value = members.Find(argument.name);
      if (value != nullptr && value->is_string()) {
        return std::unexpected(
            std::format("{} may name an action only for unlock_action",
                        members.Where(argument.name)));
      }
      argument.kind = EventArgumentKind::kUnsigned;
    }
    // Zone arguments precede the room arguments that count slots in them.
    auto value = ArgumentOf(members, argument, names,
                            InstructionZone(*spec, instruction.arguments));
    if (!value) return std::unexpected(value.error());
    instruction.arguments.at(slot) = *value;
  }
  return instruction;
}

std::expected<std::vector<EventInstruction>, std::string> InstructionsOf(
    const JsonMembers& members, std::span<const EventLine> text,
    const RoomReferences* references, const ActionCatalog* actions) {
  auto list = members.Get("instructions");
  if (!list) return std::unexpected(list.error());
  if (!(*list)->is_array()) {
    return std::unexpected(
        std::format("{} must be an array", members.Where("instructions")));
  }
  Names names;
  names.references = references;
  names.actions = actions;
  for (std::size_t index = 0; index < text.size(); ++index) {
    names.lines.emplace(text[index].id, static_cast<std::int32_t>(index));
  }
  const auto where = [&](std::size_t index) {
    return std::format("{}[{}]", members.Where("instructions"), index);
  };
  for (std::size_t index = 0; index < (*list)->size(); ++index) {
    const Json& item = (**list)[index];
    if (!item.is_object() || !item.contains("label")) continue;
    const Json& label = item["label"];
    if (!label.is_string() || label.get_ref<const std::string&>().empty() ||
        !names.labels
             .emplace(label.get<std::string>(),
                      static_cast<std::int32_t>(index))
             .second) {
      return std::unexpected(
          std::format("{}.label must be a unique name", where(index)));
    }
  }
  std::vector<EventInstruction> instructions;
  for (std::size_t index = 0; index < (*list)->size(); ++index) {
    auto instruction =
        InstructionOf(JsonMembers((**list)[index], where(index)), names);
    if (!instruction) return std::unexpected(instruction.error());
    instructions.push_back(std::move(*instruction));
  }
  return instructions;
}

}  // namespace

JsonDocument EventScriptJson(const EventScript& script,
                             const RoomReferences* references,
                             const ActionCatalog* actions) {
  Json json = Json::object();
  const std::vector<std::string> labels = LabelNames(script);
  const JsonContext context{.script = script,
                            .labels = labels,
                            .references = references,
                            .actions = actions};
  Json instructions = Json::array();
  for (std::size_t index = 0; index < script.instructions.size(); ++index) {
    instructions.push_back(
        InstructionJson(script.instructions[index], labels[index], context));
  }
  json["instructions"] = std::move(instructions);
  if (!script.text.empty()) {
    Json text = Json::array();
    for (const EventLine& line : script.text) {
      Json entry = {{"id", line.id}};
      if (!line.Shared()) entry["markup"] = line.markup;
      text.push_back(std::move(entry));
    }
    json["text"] = std::move(text);
  }
  Json styles = Json::object();
  for (std::size_t style = 0; style < kEventFrameStyles; ++style) {
    if (const auto& shape = script.frame_styles.at(style); shape) {
      styles[std::to_string(kFrameStyleFirst + style)] = FrameJson(*shape);
    }
  }
  if (!styles.empty()) json["frame_styles"] = std::move(styles);
  Json vibrations = Json::object();
  for (std::size_t slot = 0; slot < kEventVibrationPatterns; ++slot) {
    if (const auto& vibration = script.vibrations.at(slot); vibration) {
      vibrations[std::to_string(slot)] = {
          {"small_motor", EnvelopeJson(vibration->small_motor)},
          {"large_motor", EnvelopeJson(vibration->large_motor)}};
    }
  }
  if (!vibrations.empty()) json["vibrations"] = std::move(vibrations);
  return json;
}

std::expected<EventScript, std::string> EventScriptOf(
    const JsonDocument& json, std::string_view where,
    const RoomReferences* references, const ActionCatalog* actions) {
  const JsonMembers members(json, std::string(where));
  if (auto only =
          members.Only({"instructions", "text", "frame_styles", "vibrations"});
      !only) {
    return std::unexpected(only.error());
  }
  EventScript script;
  auto text = TextOf(members);
  if (!text) return std::unexpected(text.error());
  script.text = std::move(*text);
  if (auto styles =
          NumberedOf<EventFrameShape>(members, "frame_styles", kFrameStyleFirst,
                                      std::span(script.frame_styles), FrameOf);
      !styles) {
    return std::unexpected(styles.error());
  }
  if (auto vibrations = NumberedOf<EventVibration>(
          members, "vibrations", 0, std::span(script.vibrations), VibrationOf);
      !vibrations) {
    return std::unexpected(vibrations.error());
  }
  auto instructions = InstructionsOf(members, script.text, references, actions);
  if (!instructions) return std::unexpected(instructions.error());
  script.instructions = std::move(*instructions);
  if (auto valid = ValidateEventScript(script, where); !valid) {
    return std::unexpected(valid.error());
  }
  return script;
}

std::string FormatEventDocument(const EventDocument& document,
                                const RoomReferences* references,
                                const ActionCatalog* actions) {
  Json json = Json::object();
  json["schema"] = kEventScriptSchema;
  json["schema_version"] = kEventScriptSchemaVersion;
  json["id"] = document.id;
  if (document.origin) {
    json["source"] = document.origin->source;
    json["source_sha256"] = document.origin->source_sha256;
  }
  json["script"] = EventScriptJson(document.script, references, actions);
  return FormatJsonText(json) + "\n";
}

std::expected<EventDocument, std::string> ParseEventDocument(
    std::span<const std::byte> text, std::string_view where,
    const RoomReferences* references, const ActionCatalog* actions) {
  auto json = ParseJsonText(text, where);
  if (!json) return std::unexpected(json.error());
  const JsonMembers members(*json, std::string(where));
  if (auto only = members.Only({"schema", "schema_version", "id", "source",
                                "source_sha256", "script"});
      !only) {
    return std::unexpected(only.error());
  }
  EventDocument document;
  if (members.Find("source") != nullptr ||
      members.Find("source_sha256") != nullptr) {
    auto origin = JsonSourceOf(members, where, kEventScriptSchema,
                               kEventScriptSchemaVersion);
    if (!origin) return std::unexpected(origin.error());
    document.origin = std::move(*origin);
  } else if (auto checked = CheckJsonSchema(members, where, kEventScriptSchema,
                                            kEventScriptSchemaVersion);
             !checked) {
    return std::unexpected(checked.error());
  }
  auto id = members.String("id");
  if (!id) return std::unexpected(id.error());
  if (!IsContentId(*id)) {
    return std::unexpected(
        std::format("{} must be lowercase letters, digits, '.', '_' or '-'",
                    members.Where("id")));
  }
  const auto number = EventNumber(*id);
  document.id = number ? EventId(*number) : std::move(*id);
  auto script = members.Get("script");
  if (!script) return std::unexpected(script.error());
  auto parsed =
      EventScriptOf(**script, members.Where("script"), references, actions);
  if (!parsed) return std::unexpected(parsed.error());
  document.script = std::move(*parsed);
  return document;
}

JsonDocument EventScriptImportJson(const EventScriptImport& import) {
  Json patches = Json::array();
  for (const EventBytePatch& patch : import.patches) {
    patches.push_back(Json::array({patch.offset, patch.bits}));
  }
  Json result = {{"bytes", import.bytes}, {"patches", std::move(patches)}};
  if (!import.dialog.empty()) {
    auto& operations = result["dialog"] = Json::array();
    for (const auto& patch : import.dialog) {
      operations.push_back({{"id", patch.id},
                            {"markup_byte", patch.offset},
                            {"original", patch.original},
                            {"native", patch.native}});
    }
  }
  return result;
}

std::expected<EventScriptImport, std::string> EventScriptImportOf(
    const JsonDocument& json, std::string_view where) {
  const JsonMembers members(json, std::string(where));
  if (auto only = members.Only({"bytes", "patches", "dialog"}); !only) {
    return std::unexpected(only.error());
  }
  EventScriptImport import;
  auto bytes =
      members.Unsigned("bytes", std::numeric_limits<std::uint32_t>::max());
  if (!bytes) return std::unexpected(bytes.error());
  import.bytes = static_cast<std::uint32_t>(*bytes);
  auto patches = members.Get("patches");
  if (!patches) return std::unexpected(patches.error());
  if (!(*patches)->is_array()) {
    return std::unexpected(
        std::format("{} must be an array", members.Where("patches")));
  }
  for (std::size_t index = 0; index < (*patches)->size(); ++index) {
    const Json& entry = (**patches)[index];
    const std::string at =
        std::format("{}[{}]", members.Where("patches"), index);
    const auto error = std::format(
        "{} must be [offset, bits] within the original's bytes", at);
    if (!entry.is_array() || entry.size() != 2) {
      return std::unexpected(error);
    }
    const std::optional<std::int64_t> offset = JsonWholeNumber(entry[0]);
    auto bits = ByteOf(entry[1], at);
    if (!offset || *offset < 0 || *offset >= import.bytes || !bits ||
        *bits == 0) {
      return std::unexpected(error);
    }
    import.patches.push_back(
        {.offset = static_cast<std::uint32_t>(*offset), .bits = *bits});
  }
  if (const auto* dialog = members.Find("dialog")) {
    if (!dialog->is_array()) {
      return std::unexpected(members.Where("dialog") + " must be an array");
    }
    for (const auto& entry : *dialog) {
      const JsonMembers patch(entry, members.Where("dialog"));
      auto id = patch.String("id");
      auto offset = patch.Unsigned("markup_byte",
                                   std::numeric_limits<std::uint32_t>::max());
      auto original = patch.String("original");
      auto native = patch.String("native");
      if (!patch.Only({"id", "markup_byte", "original", "native"}) || !id ||
          !id->starts_with("text.event.") || !offset || !original || !native ||
          !(original->starts_with("{code:") ||
            original->starts_with("{glyph:") ||
            original->starts_with("{decimal:arg=")) ||
          original->find('}') != original->size() - 1) {
        return std::unexpected(members.Where("dialog") +
                               ": invalid original dialog operand");
      }
      import.dialog.push_back({std::move(*id),
                               static_cast<std::size_t>(*offset),
                               std::move(*original), std::move(*native)});
    }
  }
  return import;
}

std::string FormatEventImport(std::string_view id,
                              const EventScriptImport& import) {
  Json json = Json::object();
  json["schema"] = kEventImportSchema;
  json["schema_version"] = kEventImportSchemaVersion;
  json["id"] = EventStorageKey(id);
  json["import"] = EventScriptImportJson(import);
  return FormatJsonText(json) + "\n";
}

std::expected<EventScriptImport, std::string> ParseEventImport(
    std::span<const std::byte> text, std::string_view id,
    std::string_view where) {
  auto json = ParseJsonText(text, where);
  if (!json) return std::unexpected(json.error());
  const JsonMembers members(*json, std::string(where));
  if (auto only = members.Only({"schema", "schema_version", "id", "import"});
      !only) {
    return std::unexpected(only.error());
  }
  if (auto checked = CheckJsonSchema(members, where, kEventImportSchema,
                                     kEventImportSchemaVersion);
      !checked) {
    return std::unexpected(checked.error());
  }
  auto named = members.String("id");
  if (!named) return std::unexpected(named.error());
  if (*named != EventStorageKey(id)) {
    return std::unexpected(std::format("{} is '{}'; expected '{}'",
                                       members.Where("id"), *named, id));
  }
  auto import = members.Get("import");
  if (!import) return std::unexpected(import.error());
  return EventScriptImportOf(**import, members.Where("import"));
}

// --- Schema

namespace {

Json ArgumentSchema(const EventOpcodeSpec& opcode,
                    const EventArgumentSpec& argument) {
  Json schema = Json::object();
  switch (argument.kind) {
    case EventArgumentKind::kBranch:
    case EventArgumentKind::kBranchBack:
      schema["$ref"] = "#/$defs/label";
      break;
    case EventArgumentKind::kText:
      schema["$ref"] = "#/$defs/line_id";
      break;
    case EventArgumentKind::kEventFile:
      schema["$ref"] = "#/$defs/event_id";
      break;
    case EventArgumentKind::kBoolean:
      schema["type"] = "boolean";
      break;
    case EventArgumentKind::kAction:
      schema["anyOf"] = Json::array(
          {{{"type", "string"}, {"pattern", "^action\\.[a-z0-9._-]+$"}},
           {{"type", "integer"},
            {"minimum", 0},
            {"maximum", opcode.name == "run_special_operation" &&
                                argument.name == "argument"
                            ? std::numeric_limits<std::uint16_t>::max()
                            : argument.Maximum()}}});
      break;
    default: {
      const Json number = {{"type", "integer"},
                           {"minimum", argument.Minimum()},
                           {"maximum", argument.Maximum()}};
      if (const std::string_view domain = DomainOf(argument.kind);
          !domain.empty()) {
        const Json id = {{"type", "string"},
                         {"minLength", 1},
                         {"description", IdDescription(argument.kind, domain)}};
        schema["anyOf"] = Json::array({id, number});
      } else if (argument.kind == EventArgumentKind::kEnum &&
                 !argument.values.empty()) {
        Json names = Json::array();
        for (const EventEnumValue& named : argument.values) {
          names.push_back(named.name);
        }
        schema["anyOf"] = Json::array({{{"enum", std::move(names)}}, number});
      } else {
        schema = number;
      }
      break;
    }
  }
  std::string description(argument.role);
  if (!argument.unit.empty()) {
    description += std::format(" ({})", argument.unit);
  }
  if (!description.empty()) schema["description"] = std::move(description);
  return schema;
}

Json InstructionSchema() {
  Json names = Json::array();
  Json cases = Json::array();
  for (const EventOpcodeSpec& spec : EventOpcodes()) {
    if (spec.length == 0) continue;
    names.push_back(spec.name);
    Json properties = Json::object();
    properties["label"] = {{"$ref", "#/$defs/label"}};
    properties["op"] = {{"const", spec.name}};
    properties[std::string(kDisplayName)] = {{"type", "string"}};
    Json required = Json::array({"op"});
    for (const EventArgumentSpec& argument : spec.arguments) {
      properties[std::string(argument.name)] = ArgumentSchema(spec, argument);
      required.push_back(argument.name);
    }
    Json then = {{"description", spec.summary},
                 {"properties", std::move(properties)},
                 {"required", std::move(required)},
                 {"additionalProperties", false}};
    if (spec.name == "run_special_operation") {
      const Json unlock_operation = {
          {"enum", Json::array({"unlock_action", kUnlockActionOperation})}};
      const Json operation_selector = {
          {"properties", {{"operation", unlock_operation}}}};
      const Json argument_limit = {
          {"type", "integer"},
          {"minimum", 0},
          {"maximum", spec.arguments.back().Maximum()}};
      Json unlock_action_constraint = Json::object();
      unlock_action_constraint["if"] = operation_selector;
      unlock_action_constraint["else"] = {
          {"properties", {{"argument", argument_limit}}}};
      then["allOf"] = Json::array({std::move(unlock_action_constraint)});
    }
    cases.push_back({{"if", {{"properties", {{"op", {{"const", spec.name}}}}}}},
                     {"then", std::move(then)}});
  }
  return {{"type", "object"},
          {"required", Json::array({"op"})},
          {"properties", {{"op", {{"enum", std::move(names)}}}}},
          {"allOf", std::move(cases)}};
}

Json ByteListSchema(std::size_t count) {
  return {{"type", "array"},
          {"items",
           {{"type", "array"},
            {"minItems", count},
            {"maxItems", count},
            {"items", {{"$ref", "#/$defs/byte"}}}}}};
}

Json FrameSchema() {
  Json part = {
      {"type", "object"},
      {"additionalProperties", false},
      {"required", {"start_edge", "resume_edge", "vertex_count", "faces"}},
      {"properties",
       {{"start_edge", {{"$ref", "#/$defs/byte"}}},
        {"resume_edge", {{"$ref", "#/$defs/byte"}}},
        {"vertex_count", {{"$ref", "#/$defs/byte"}}},
        {"faces", ByteListSchema(kFaceCorners)}}}};
  return {{"type", "object"},
          {"additionalProperties", false},
          {"required", {"base_vertices", "vertices", "faces"}},
          {"properties",
           {{"base_vertices", {{"$ref", "#/$defs/byte"}}},
            {"vertices", ByteListSchema(kVertexCoordinates)},
            {"faces", ByteListSchema(kFaceCorners)},
            {"parts", {{"type", "array"}, {"items", std::move(part)}}}}}};
}

Json VibrationSchema() {
  const Json envelope = {{"type", "object"},
                         {"additionalProperties", false},
                         {"required", {"steps", "end_level"}},
                         {"properties",
                          {{"steps", ByteListSchema(kStepValues)},
                           {"end_level", {{"$ref", "#/$defs/byte"}}}}}};
  return {
      {"type", "object"},
      {"additionalProperties", false},
      {"required", {"small_motor", "large_motor"}},
      {"properties", {{"small_motor", envelope}, {"large_motor", envelope}}}};
}

Json NumberedSchema(std::size_t first, std::size_t count,
                    std::string_view reference) {
  Json properties = Json::object();
  for (std::size_t index = 0; index < count; ++index) {
    properties[std::to_string(first + index)] = {{"$ref", reference}};
  }
  return {{"type", "object"},
          {"additionalProperties", false},
          {"properties", std::move(properties)}};
}

Json ScriptSchema() {
  const Json shared = {{"type", "string"},
                       {"pattern", "^text[.]event[.][a-z0-9._-]+$"}};
  const Json line = {
      {"type", "object"},
      {"additionalProperties", false},
      {"required", {"id"}},
      {"properties",
       {{"id", {{"$ref", "#/$defs/line_id"}}},
        {"markup",
         {{"type", "string"},
          {"description", "Inline room or authored script markup"}}}}},
      {"if", {{"properties", {{"id", shared}}}}},
      {"then", {{"not", {{"required", {"markup"}}}}}},
      {"else", {{"required", {"markup"}}}}};
  return {{"type", "object"},
          {"additionalProperties", false},
          {"required", {"instructions"}},
          {"properties",
           {{"instructions",
             {{"type", "array"},
              {"minItems", 1},
              {"items", {{"$ref", "#/$defs/instruction"}}}}},
            {"text", {{"type", "array"}, {"items", line}}},
            {"frame_styles", NumberedSchema(kFrameStyleFirst, kEventFrameStyles,
                                            "#/$defs/frame_shape")},
            {"vibrations", NumberedSchema(0, kEventVibrationPatterns,
                                          "#/$defs/vibration")}}}};
}

}  // namespace

std::string FormatEventScriptSchema() {
  Json defs = Json::object();
  defs["byte"] = {
      {"type", "integer"}, {"minimum", 0}, {"maximum", kByteMaximum}};
  defs["label"] = {{"type", "string"}, {"minLength", 1}};
  defs["line_id"] = {{"type", "string"}, {"minLength", 1}};
  Json scenes = Json::array();
  for (const auto& entry : EventIdentities()) scenes.push_back(entry.id);
  defs["event_id"] = {
      {"type", "string"},
      {"oneOf", Json::array({Json{{"enum", std::move(scenes)}},
                             Json{{"pattern", "^event-[0-9]{4,}$"}}})},
      {"description", "Stable scene role or original event slot spelling."}};
  defs["frame_shape"] = FrameSchema();
  defs["vibration"] = VibrationSchema();
  defs["instruction"] = InstructionSchema();
  defs["event_script"] = ScriptSchema();
  Json schema = Json::object();
  schema["$schema"] = "https://json-schema.org/draft/2020-12/schema";
  schema["$id"] = kEventScriptSchemaId;
  schema["title"] = "Event script";
  schema["description"] =
      "A cutscene or room script the event VM runs: instructions with named "
      "operations and arguments, labels for branch targets, dialog by shared "
      "text ID or inline script markup, and the text box frame shapes and "
      "vibration patterns the "
      "script uses. The last instruction ends the event.";
  schema["type"] = "object";
  schema["additionalProperties"] = false;
  schema["required"] = {"schema", "schema_version", "id", "script"};
  schema["dependentRequired"] = {{"source", {"source_sha256"}},
                                 {"source_sha256", {"source"}}};
  schema["properties"] = {
      {"schema", {{"const", kEventScriptSchema}}},
      {"schema_version", {{"const", kEventScriptSchemaVersion}}},
      {"id", {{"type", "string"}, {"pattern", "^[a-z0-9._-]+$"}}},
      {"source", {{"type", "string"}}},
      {"source_sha256", {{"type", "string"}, {"pattern", "^[0-9a-f]{64}$"}}},
      {"script", {{"$ref", "#/$defs/event_script"}}},
      {std::string(kDisplayName), {{"type", "string"}}}};
  schema["$defs"] = std::move(defs);
  return FormatJsonText(schema) + "\n";
}

}  // namespace VS::Content
