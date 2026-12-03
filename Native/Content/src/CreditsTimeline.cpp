// The vs.credits-timeline JSON form of the staff roll's credits timeline
// (CreditsTimeline.hpp).
#include "Content/CreditsTimeline.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/JsonText.hpp"

namespace VS::Content {
namespace {
using Json = JsonDocument;
template <typename T>
using Result = std::expected<T, std::string>;

constexpr std::array<std::string_view, kCreditsEventKindCount> kEventNames{
    "wait",       "text",          "illustrations", "copyright",
    "title-logo", "fin-caption",   "ripple",        "fade-in",
    "fade-out",   "freeze-scroll", "hold",          "end",
};
constexpr std::string_view kIllustrationPrefix = "illustration-";
constexpr std::size_t kIllustrationDigits = 2;
constexpr int kDecimalBase = 10;
constexpr std::string_view kSecondFace = "second";
constexpr std::string_view kFirstFace = "first";

// UTF-8 lead and continuation bytes for code points below U+0800.
constexpr unsigned kAsciiLimit = 0x80;
constexpr unsigned kTwoByteLead = 0xC0;
constexpr unsigned kTwoByteLeadMask = 0xE0;
constexpr unsigned kContinuation = 0x80;
constexpr unsigned kContinuationMask = 0xC0;
constexpr unsigned kPayloadMask = 0x3F;
constexpr unsigned kTwoBytePayloadMask = 0x1F;
constexpr int kContinuationBits = 6;

std::optional<CreditsEventKind> KindNamed(std::string_view name) {
  const auto found = std::ranges::find(kEventNames, name);
  if (found == kEventNames.end()) return std::nullopt;
  return static_cast<CreditsEventKind>(
      std::distance(kEventNames.begin(), found));
}

// The JSON text of a line's codes: code N is U+00NN.
std::string Utf8Of(std::string_view codes) {
  std::string text;
  for (const char code : codes) {
    const auto value = static_cast<unsigned char>(code);
    if (value < kAsciiLimit) {
      text.push_back(code);
    } else {
      text.push_back(
          static_cast<char>(kTwoByteLead | (value >> kContinuationBits)));
      text.push_back(static_cast<char>(kContinuation | (value & kPayloadMask)));
    }
  }
  return text;
}

// A line's codes from its JSON text; nothing when a character is past U+00FF.
std::optional<std::string> CodesOf(std::string_view text) {
  std::string codes;
  for (std::size_t at = 0; at < text.size(); ++at) {
    const auto lead = static_cast<unsigned char>(text[at]);
    if (lead < kAsciiLimit) {
      codes.push_back(static_cast<char>(lead));
      continue;
    }
    if ((lead & kTwoByteLeadMask) != kTwoByteLead || at + 1 >= text.size()) {
      return std::nullopt;
    }
    const auto next = static_cast<unsigned char>(text[++at]);
    if ((next & kContinuationMask) != kContinuation) return std::nullopt;
    const unsigned value = ((lead & kTwoBytePayloadMask) << kContinuationBits) |
                           (next & kPayloadMask);
    if (value > kLastCreditsCode || value < kAsciiLimit) return std::nullopt;
    codes.push_back(static_cast<char>(value));
  }
  return codes;
}

std::size_t EncodedLength(const CreditsTextLine& line) {
  return line.text.size() + line.kern.size() +
         (line.face == CreditsFace::kSecond ? 1U : 0U) +
         (line.underline ? 1U : 0U);
}

std::expected<void, std::string> ValidateLine(const CreditsTextLine& line,
                                              std::string_view where) {
  if (line.text.empty()) {
    return std::unexpected(std::format(
        "{}: a credit line needs text; use a wait for a blank line", where));
  }
  const std::uint8_t last = line.face == CreditsFace::kSecond
                                ? kLastSecondFaceCode
                                : kLastCreditsCode;
  for (std::size_t at = 0; at < line.text.size(); ++at) {
    const auto code = static_cast<std::uint8_t>(line.text[at]);
    if (code < kFirstCreditsCode || code > last) {
      return std::unexpected(std::format(
          "{}: character {} is U+{:04X}; the {} face draws U+{:04X} to "
          "U+{:04X}",
          where, at, code,
          line.face == CreditsFace::kSecond ? kSecondFace : kFirstFace,
          kFirstCreditsCode, last));
    }
  }
  for (std::size_t index = 0; index < line.kern.size(); ++index) {
    const std::size_t position = line.kern[index];
    if (position >= line.text.size() ||
        (index > 0 && position <= line.kern[index - 1])) {
      return std::unexpected(
          std::format("{}: kern positions must increase and name one of the {} "
                      "characters; {} does not",
                      where, line.text.size(), position));
    }
  }
  if (EncodedLength(line) >= kCreditsTextBytes) {
    return std::unexpected(std::format(
        "{}: the line needs {} codes; the staff roll draws at most {}", where,
        EncodedLength(line), kCreditsTextBytes - 1));
  }
  return {};
}

std::expected<void, std::string> ValidateEvent(const CreditsEvent& event,
                                               std::string_view where) {
  switch (event.kind) {
    case CreditsEventKind::kWait:
      if (event.frames > kMaximumCreditsWaitFrames) {
        return std::unexpected(std::format("{}: a wait of {} frames is over {}",
                                           where, event.frames,
                                           kMaximumCreditsWaitFrames));
      }
      return {};
    case CreditsEventKind::kText:
      return ValidateLine(event.line, where);
    case CreditsEventKind::kHold:
      if (event.illustration >= kCreditsIllustrationCount) {
        return std::unexpected(std::format("{}: there is no illustration {}",
                                           where, event.illustration + 1));
      }
      if (event.frames == 0 || event.frames > kMaximumCreditsHoldFrames) {
        return std::unexpected(
            std::format("{}: a hold of {} frames is outside 1 to {}", where,
                        event.frames, kMaximumCreditsHoldFrames));
      }
      return {};
    default:
      return {};
  }
}

Json LineJson(const CreditsTextLine& line) {
  Json json = Json::object();
  json["event"] = CreditsEventName(CreditsEventKind::kText);
  json["text"] = Utf8Of(line.text);
  if (line.face == CreditsFace::kSecond) json["face"] = kSecondFace;
  if (line.underline) json["underline"] = true;
  if (!line.kern.empty()) json["kern"] = line.kern;
  return json;
}

Json EventJson(const CreditsEvent& event) {
  if (event.kind == CreditsEventKind::kText) return LineJson(event.line);
  Json json = Json::object();
  json["event"] = CreditsEventName(event.kind);
  if (event.kind == CreditsEventKind::kHold) {
    json["illustration"] = CreditsIllustrationIdentity(event.illustration);
  }
  if (event.kind == CreditsEventKind::kWait ||
      event.kind == CreditsEventKind::kHold) {
    json["frames"] = event.frames;
  }
  return json;
}

Result<CreditsFace> FaceOf(const JsonMembers& members) {
  if (members.Find("face") == nullptr) return CreditsFace::kFirst;
  auto face = members.String("face");
  if (!face) return std::unexpected(face.error());
  if (*face == kFirstFace) return CreditsFace::kFirst;
  if (*face == kSecondFace) return CreditsFace::kSecond;
  return std::unexpected(
      std::format("{} must be \"first\" or \"second\"", members.Where("face")));
}

Result<std::vector<std::size_t>> KernOf(const JsonMembers& members) {
  const Json* list = members.Find("kern");
  if (list == nullptr) return std::vector<std::size_t>{};
  const auto where = members.Where("kern");
  if (!list->is_array()) {
    return std::unexpected(std::format("{} must be an array", where));
  }
  std::vector<std::size_t> kern;
  for (const Json& value : *list) {
    const auto position = JsonWholeNumber(value);
    if (!position || *position < 0 ||
        *position >= static_cast<std::int64_t>(kCreditsTextBytes)) {
      return std::unexpected(
          std::format("{} must hold character positions from 0 to {}", where,
                      kCreditsTextBytes - 1));
    }
    kern.push_back(static_cast<std::size_t>(*position));
  }
  return kern;
}

Result<CreditsTextLine> LineOf(const JsonMembers& members) {
  if (auto only = members.Only({"event", "text", "face", "underline", "kern"});
      !only) {
    return std::unexpected(only.error());
  }
  CreditsTextLine line;
  auto text = members.String("text");
  if (!text) return std::unexpected(text.error());
  auto codes = CodesOf(*text);
  if (!codes) {
    return std::unexpected(std::format(
        "{} holds a character past U+00FF; the credits font draws U+0020 to "
        "U+00FF",
        members.Where("text")));
  }
  line.text = std::move(*codes);
  auto face = FaceOf(members);
  if (!face) return std::unexpected(face.error());
  line.face = *face;
  if (members.Find("underline") != nullptr) {
    auto underline = members.Boolean("underline");
    if (!underline) return std::unexpected(underline.error());
    line.underline = *underline;
  }
  auto kern = KernOf(members);
  if (!kern) return std::unexpected(kern.error());
  line.kern = std::move(*kern);
  return line;
}

Result<std::size_t> IllustrationOf(const JsonMembers& members) {
  auto identity = members.String("illustration");
  if (!identity) return std::unexpected(identity.error());
  const auto index = CreditsIllustrationIndex(*identity);
  if (!index) {
    return std::unexpected(std::format(
        "{} is \"{}\"; illustrations are illustration-01 to illustration-{:02}",
        members.Where("illustration"), *identity, kCreditsIllustrationCount));
  }
  return *index;
}

Result<CreditsEvent> EventOf(const Json& json, const std::string& where) {
  const JsonMembers members(json, where);
  auto name = members.String("event");
  if (!name) return std::unexpected(name.error());
  const auto kind = KindNamed(*name);
  if (!kind) {
    return std::unexpected(std::format("{} is \"{}\", not a credits event",
                                       members.Where("event"), *name));
  }
  CreditsEvent event{.kind = *kind};
  if (*kind == CreditsEventKind::kText) {
    auto line = LineOf(members);
    if (!line) return std::unexpected(line.error());
    event.line = std::move(*line);
    return event;
  }
  const bool timed =
      *kind == CreditsEventKind::kWait || *kind == CreditsEventKind::kHold;
  const bool held = *kind == CreditsEventKind::kHold;
  auto only = held    ? members.Only({"event", "illustration", "frames"})
              : timed ? members.Only({"event", "frames"})
                      : members.Only({"event"});
  if (!only) return std::unexpected(only.error());
  if (timed) {
    auto frames = members.Unsigned("frames", UINT32_MAX);
    if (!frames) return std::unexpected(frames.error());
    event.frames = static_cast<std::uint32_t>(*frames);
  }
  if (held) {
    auto illustration = IllustrationOf(members);
    if (!illustration) return std::unexpected(illustration.error());
    event.illustration = *illustration;
  }
  return event;
}

Result<std::array<std::uint16_t, kCreditsIllustrationCount>> HoldFramesOf(
    const JsonMembers& members) {
  auto object = members.Get("hold_frames");
  if (!object) return std::unexpected(object.error());
  const auto where = members.Where("hold_frames");
  if (!(*object)->is_object() ||
      (*object)->size() != kCreditsIllustrationCount) {
    return std::unexpected(
        std::format("{} must give each of the {} illustrations a hold time",
                    where, kCreditsIllustrationCount));
  }
  const JsonMembers holds(**object, where);
  std::array<std::uint16_t, kCreditsIllustrationCount> frames{};
  for (std::size_t index = 0; index < frames.size(); ++index) {
    auto value = holds.Integer(CreditsIllustrationIdentity(index), 1,
                               kMaximumCreditsHoldFrames);
    if (!value) return std::unexpected(value.error());
    frames.at(index) = static_cast<std::uint16_t>(*value);
  }
  return frames;
}

Json SchemaEvent(std::string_view name, Json properties,
                 std::vector<std::string> required) {
  Json event = Json::object();
  event["type"] = "object";
  event["additionalProperties"] = false;
  required.insert(required.begin(), "event");
  event["required"] = required;
  Json members = Json::object();
  members["event"] = {{"const", name}};
  for (auto& [key, value] : properties.items()) members[key] = value;
  event["properties"] = std::move(members);
  return event;
}

Json IllustrationIdentitySchema() {
  return {{"type", "string"}, {"pattern", "^illustration-(0[1-9]|1[0-6])$"}};
}

Json EventsSchema() {
  const Json frames = {{"type", "integer"},
                       {"minimum", 0},
                       {"maximum", kMaximumCreditsWaitFrames}};
  const Json hold = {{"type", "integer"},
                     {"minimum", 1},
                     {"maximum", kMaximumCreditsHoldFrames}};
  Json text = Json::object();
  text["text"] = {{"type", "string"},
                  {"minLength", 1},
                  {"maxLength", kCreditsTextBytes - 1},
                  {"pattern", "^[\\u0020-\\u00ff]+$"},
                  {"description",
                   "Character U+00NN is font code NN. The first face draws "
                   "U+0020 to U+00FF, the second U+0020 to U+008F."}};
  text["face"] = {{"enum", {kFirstFace, kSecondFace}}};
  text["underline"] = {{"type", "boolean"}};
  text["kern"] = {
      {"type", "array"},
      {"description",
       "Increasing positions of characters drawn one pixel closer to the "
       "character before them."},
      {"items",
       {{"type", "integer"},
        {"minimum", 0},
        {"maximum", kCreditsTextBytes - 2}}}};
  Json kinds = Json::array();
  for (std::size_t kind = 0; kind < kEventNames.size(); ++kind) {
    const auto name = kEventNames.at(kind);
    switch (static_cast<CreditsEventKind>(kind)) {
      case CreditsEventKind::kWait:
        kinds.push_back(SchemaEvent(name, {{"frames", frames}}, {"frames"}));
        break;
      case CreditsEventKind::kText:
        kinds.push_back(SchemaEvent(name, text, {"text"}));
        break;
      case CreditsEventKind::kHold:
        kinds.push_back(SchemaEvent(
            name,
            {{"illustration", IllustrationIdentitySchema()}, {"frames", hold}},
            {"illustration", "frames"}));
        break;
      default:
        kinds.push_back(SchemaEvent(name, Json::object(), {}));
        break;
    }
  }
  return {{"type", "array"},
          {"minItems", 1},
          {"maxItems", kMaximumCreditsEvents},
          {"items", {{"oneOf", std::move(kinds)}}}};
}
}  // namespace

std::string_view CreditsEventName(CreditsEventKind kind) {
  return kEventNames.at(static_cast<std::size_t>(kind));
}

std::string CreditsIllustrationIdentity(std::size_t index) {
  return std::format("{}{:02}", kIllustrationPrefix, index + 1);
}

std::optional<std::size_t> CreditsIllustrationIndex(std::string_view identity) {
  if (!identity.starts_with(kIllustrationPrefix) ||
      identity.size() != kIllustrationPrefix.size() + kIllustrationDigits) {
    return std::nullopt;
  }
  std::size_t number = 0;
  for (const char digit : identity.substr(kIllustrationPrefix.size())) {
    if (digit < '0' || digit > '9') return std::nullopt;
    number = (number * kDecimalBase) + static_cast<std::size_t>(digit - '0');
  }
  if (number == 0 || number > kCreditsIllustrationCount) return std::nullopt;
  return number - 1;
}

std::span<const std::uint8_t> EncodeCreditsText(const CreditsTextLine& line,
                                                CreditsTextBytes& bytes) {
  const std::size_t length = EncodedLength(line);
  if (length >= bytes.size()) return {};
  std::size_t at = 0;
  bytes.at(at++) = static_cast<std::uint8_t>(length);
  if (line.face == CreditsFace::kSecond) {
    bytes.at(at++) = kCreditsSecondFaceCode;
  }
  if (line.underline) bytes.at(at++) = kCreditsUnderlineCode;
  auto kern = line.kern.begin();
  for (std::size_t index = 0; index < line.text.size(); ++index) {
    if (kern != line.kern.end() && *kern == index) {
      bytes.at(at++) = kCreditsKernCode;
      ++kern;
    }
    bytes.at(at++) = static_cast<std::uint8_t>(line.text[index]);
  }
  return std::span(bytes).first(at);
}

std::expected<void, std::string> ValidateCreditsTimeline(
    const CreditsTimeline& timeline) {
  for (std::size_t index = 0; index < timeline.hold_frames.size(); ++index) {
    if (timeline.hold_frames.at(index) == 0) {
      return std::unexpected(std::format(
          "credits timeline: {} holds for 0 frames; hold times start at 1",
          CreditsIllustrationIdentity(index)));
    }
  }
  if (timeline.events.empty() ||
      timeline.events.size() > kMaximumCreditsEvents) {
    return std::unexpected(
        std::format("credits timeline: {} events; it needs 1 to {}",
                    timeline.events.size(), kMaximumCreditsEvents));
  }
  for (std::size_t index = 0; index < timeline.events.size(); ++index) {
    const auto where = std::format("credits timeline event {}", index);
    const CreditsEvent& event = timeline.events[index];
    if (auto valid = ValidateEvent(event, where); !valid) {
      return valid;
    }
    const bool last = index + 1 == timeline.events.size();
    if ((event.kind == CreditsEventKind::kEnd) != last) {
      return std::unexpected(std::format(
          "{}: the timeline must close with exactly one end event, as its "
          "last",
          where));
    }
  }
  return {};
}

std::string FormatCreditsTimeline(const CreditsTimeline& timeline) {
  Json holds = Json::object();
  for (std::size_t index = 0; index < timeline.hold_frames.size(); ++index) {
    holds[CreditsIllustrationIdentity(index)] = timeline.hold_frames.at(index);
  }
  Json events = Json::array();
  for (const CreditsEvent& event : timeline.events) {
    events.push_back(EventJson(event));
  }
  Json json = Json::object();
  json["schema"] = kCreditsTimelineSchema;
  json["schema_version"] = kCreditsTimelineSchemaVersion;
  json["hold_frames"] = std::move(holds);
  json["events"] = std::move(events);
  return FormatJsonText(json) + "\n";
}

std::expected<CreditsTimeline, std::string> ParseCreditsTimeline(
    std::span<const std::byte> text) {
  auto json = ParseJsonText(text, kCreditsTimelinePath);
  if (!json) return std::unexpected(json.error());
  const JsonMembers members(*json, std::string(kCreditsTimelinePath));
  if (auto only =
          members.Only({"schema", "schema_version", "hold_frames", "events"});
      !only) {
    return std::unexpected(only.error());
  }
  if (auto checked =
          CheckJsonSchema(members, kCreditsTimelinePath, kCreditsTimelineSchema,
                          kCreditsTimelineSchemaVersion);
      !checked) {
    return std::unexpected(checked.error());
  }
  CreditsTimeline timeline;
  auto holds = HoldFramesOf(members);
  if (!holds) return std::unexpected(holds.error());
  timeline.hold_frames = *holds;
  auto list = members.Get("events");
  if (!list) return std::unexpected(list.error());
  if (!(*list)->is_array()) {
    return std::unexpected(
        std::format("{} must be an array", members.Where("events")));
  }
  for (std::size_t index = 0; index < (*list)->size(); ++index) {
    auto event = EventOf((**list)[index],
                         std::format("{}[{}]", members.Where("events"), index));
    if (!event) return std::unexpected(event.error());
    timeline.events.push_back(std::move(*event));
  }
  if (auto valid = ValidateCreditsTimeline(timeline); !valid) {
    return std::unexpected(valid.error());
  }
  return timeline;
}

std::string FormatCreditsTimelineSchema() {
  Json holds = Json::object();
  std::vector<std::string> names;
  for (std::size_t index = 0; index < kCreditsIllustrationCount; ++index) {
    names.push_back(CreditsIllustrationIdentity(index));
    holds[names.back()] = {{"type", "integer"},
                           {"minimum", 1},
                           {"maximum", kMaximumCreditsHoldFrames}};
  }
  Json schema = Json::object();
  schema["$schema"] = "https://json-schema.org/draft/2020-12/schema";
  schema["$id"] = kCreditsTimelineSchema;
  schema["title"] = "Staff roll credits timeline";
  schema["description"] =
      "Events run in order, one frame at a time; the last event is the only "
      "end event. A wait pauses the given frames after its frame.";
  schema["type"] = "object";
  schema["additionalProperties"] = false;
  schema["required"] = {"schema", "schema_version", "hold_frames", "events"};
  Json properties = Json::object();
  properties["schema"] = {{"const", kCreditsTimelineSchema}};
  properties["schema_version"] = {{"const", kCreditsTimelineSchemaVersion}};
  properties["hold_frames"] = {{"type", "object"},
                               {"additionalProperties", false},
                               {"required", names},
                               {"properties", std::move(holds)}};
  properties["events"] = EventsSchema();
  schema["properties"] = std::move(properties);
  return FormatJsonText(schema) + "\n";
}
}  // namespace VS::Content
