// Semantic shared animation set ids (AnimationSetNaming.hpp).
#include "Extract/AnimationSetNaming.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/AnimationSet.hpp"
#include "Content/AnimationSetRequests.hpp"
#include "Content/DataStore.hpp"
#include "Content/EsqFile.hpp"
#include "Content/EtmFile.hpp"
#include "Content/EventScript.hpp"
#include "Content/ImageFiles.hpp"
#include "Content/JsonText.hpp"
#include "Content/MpdFile.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomGameplayFormat.hpp"
#include "Content/TextFile.hpp"
#include "Content/ZoneTables.hpp"
#include "Extract/ConverterBatch.hpp"
#include "Extract/EsqConversion.hpp"
#include "Extract/EtmConversion.hpp"
#include "Extract/RoomNaming.hpp"
#include "Extract/ShpModelConversion.hpp"
#include "Extract/WorkshopAuthoring.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {

namespace fs = std::filesystem;
namespace room_gameplay = Content::room_gameplay;
using Content::DataStore;

template <typename T>
using Result = std::expected<T, std::string>;

constexpr std::string_view kRawForm = "raw";
constexpr std::string_view kUntitled = "untitled-";
constexpr std::string_view kJsonSuffix = ".json";
constexpr std::string_view kEventDirectory = "EVENT/";
constexpr std::string_view kEventExtension = ".EVT";
constexpr std::string_view kSetStemPrefix = "E";
constexpr int kHexBase = 16;

// ScriptLoadObjectModel: a model number halfword and a selector byte whose
// bits 2-3 pick the load (ScriptActorCommands.cpp: 0 a set, 1 a set and its
// effect textures, 2 the effect textures alone).
constexpr std::uint8_t kLoadObjectModel = 0x3A;
constexpr std::size_t kLoadObjectModelBytes = 4;
constexpr std::size_t kModelAt = 1;
constexpr std::size_t kSelectorAt = 3;
constexpr unsigned kObjectModeShift = 2;
constexpr unsigned kObjectModeMask = 3;
constexpr unsigned kLoadModel = 0;
constexpr unsigned kLoadModelWithTextures = 1;

// Scene-only rooms have no area-map title. Name their shared sets by the
// artwork, actors or transition in the importing script, not the ESQ number.
struct SceneRoom {
  std::string_view room;
  std::string_view role;
};
constexpr auto kSceneRooms = std::to_array<SceneRoom>({
    {"MAP/MAP004.MPD", "Scene Character Models Credit"},
    {"MAP/MAP007.MPD", "Scene Producer Director Credit"},
    {"MAP/MAP023.MPD", "Scene Cellar Briefing"},
    {"MAP/MAP062.MPD", "Scene Secondary Residence Dawn"},
    {"MAP/MAP102.MPD", "Scene Battle Mode Entry"},
    {"MAP/MAP103.MPD", "Scene Hardin Past Entry"},
    {"MAP/MAP104.MPD", "Scene Dark Coast Transition"},
    {"MAP/MAP131.MPD", "Scene Joshua Transition"},
    {"MAP/MAP132.MPD", "Scene Three Sliding Actors"},
    {"MAP/MAP133.MPD", "Scene Neesa And Tieger"},
    {"MAP/MAP134.MPD", "Scene Camera Shake Pair"},
    {"MAP/MAP135.MPD", "Scene Dragon And Dullahan"},
    {"MAP/MAP136.MPD", "Scene Low Sun Transition"},
    {"MAP/MAP137.MPD", "Scene City Low Sun"},
    {"MAP/MAP138.MPD", "Scene Secondary Residence One Week Later"},
    {"MAP/MAP172.MPD", "Scene Cathedral Report"},
    {"MAP/MAP178.MPD", "Scene Wanderer Caption"},
    {"MAP/MAP211.MPD", "Scene Cathedral Report"},
    {"MAP/MAP213.MPD", "Scene Headquarters Night"},
    {"MAP/MAP214.MPD", "Scene Player Companion Dialog"},
    {"MAP/MAP218.MPD", "Scene Pursuit"},
    {"MAP/MAP413.MPD", "Scene Blood Sin Theft Entry"},
    {"MAP/MAP414.MPD", "Scene Heart Seer Entry"},
    {"MAP/MAP415.MPD", "Scene Family Farewell Entry"},
});
// CommandLoadNextEvent: the signed event id halfword (ScriptControl.cpp).
constexpr std::uint8_t kLoadNextEvent = 0xF7;
constexpr std::size_t kLoadNextEventBytes = 3;
constexpr std::size_t kEventAt = 1;
constexpr std::size_t kHalfBytes = 2;

// The event number EVENT/NNNN.EVT holds, or nothing.
std::optional<std::uint32_t> EventNumberOf(std::string_view path) {
  if (!path.starts_with(kEventDirectory) || !path.ends_with(kEventExtension)) {
    return std::nullopt;
  }
  const std::string_view digits =
      path.substr(kEventDirectory.size(), path.size() - kEventDirectory.size() -
                                              kEventExtension.size());
  std::uint32_t number = 0;
  const auto [end, error] =
      std::from_chars(digits.data(), digits.data() + digits.size(), number);
  if (digits.empty() || error != std::errc() ||
      end != digits.data() + digits.size()) {
    return std::nullopt;
  }
  return number;
}

// untitled-090 for OBJ/E05A.ESQ (the number the game requests it by);
// another stem's slug after untitled-.
Result<std::string> UntitledSlug(std::string_view path) {
  const auto stem = DiscStemOf(path, Content::kEsqExtension);
  if (!stem) {
    return std::unexpected(
        std::format("'{}' is not an ESQ animation set", path));
  }
  if (stem->starts_with(kSetStemPrefix) &&
      stem->size() > kSetStemPrefix.size()) {
    const std::string_view digits =
        std::string_view(*stem).substr(kSetStemPrefix.size());
    std::uint32_t number = 0;
    const auto [end, error] = std::from_chars(
        digits.data(), digits.data() + digits.size(), number, kHexBase);
    if (error == std::errc() && end == digits.data() + digits.size()) {
      return std::format("{}{:03}", kUntitled, number);
    }
  }
  auto slug = SemanticSlug(*stem);
  if (!slug) return std::unexpected(std::format("{}: {}", path, slug.error()));
  return std::string(kUntitled) + *slug;
}

// Every event file reachable from `events` through 0xF7 chains, with `start`.
std::set<std::uint32_t> ReachedEvents(
    std::span<const std::uint32_t> start,
    const std::map<std::uint32_t, ScriptSetRequests>& events) {
  std::set<std::uint32_t> reached;
  std::vector<std::uint32_t> pending(start.begin(), start.end());
  while (!pending.empty()) {
    const std::uint32_t event = pending.back();
    pending.pop_back();
    if (!reached.insert(event).second) continue;
    const auto found = events.find(event);
    if (found == events.end()) continue;
    pending.insert(pending.end(), found->second.events.begin(),
                   found->second.events.end());
  }
  return reached;
}

// The set numbers a room loads: its own scripts' and those of every event
// file its triggers and scripts reach.
std::set<std::uint32_t> RoomSets(
    const RoomScripts& room,
    const std::map<std::uint32_t, ScriptSetRequests>& events) {
  std::set<std::uint32_t> sets(room.requests.sets.begin(),
                               room.requests.sets.end());
  std::vector<std::uint32_t> start = room.events;
  start.insert(start.end(), room.requests.events.begin(),
               room.requests.events.end());
  for (const std::uint32_t event : ReachedEvents(start, events)) {
    const auto found = events.find(event);
    if (found == events.end()) continue;
    sets.insert(found->second.sets.begin(), found->second.sets.end());
  }
  return sets;
}

// A room file's scripts, still to be walked.
struct RoomCode {
  std::string room;
  std::vector<std::vector<std::byte>> scripts;
  std::vector<std::uint32_t> events;
};

Result<RoomCode> RoomCodeOf(const SourceFile& source) {
  const auto fail = [&](const std::string& error) {
    return std::unexpected(std::format("{}: {}", source.path, error));
  };
  auto file = Content::DecodeMpdFile(source.bytes);
  if (!file) return fail(file.error());
  RoomCode code{.room = source.path, .scripts = {}, .events = {}};
  auto entry = room_gameplay::DecodeEntryScript(file->entry_script);
  if (!entry) return fail(entry.error());
  std::vector<const Content::EventScript*> scripts;
  if (*entry) scripts.push_back(&**entry);
  auto doors = room_gameplay::DecodeDoorScripts(file->door_scripts);
  if (!doors) return fail(doors.error());
  for (const auto& door : *doors) {
    if (door) scripts.push_back(&*door);
  }
  for (const Content::EventScript* script : scripts) {
    auto bytes = Content::EncodeEventCode(script->instructions, source.path);
    if (!bytes) return fail(bytes.error());
    code.scripts.push_back(std::move(*bytes));
  }
  auto triggers = room_gameplay::DecodeTriggers(file->triggers);
  if (!triggers) return fail(triggers.error());
  for (const Content::RoomTrigger& trigger : *triggers) {
    if (trigger.run == Content::RoomTriggerRun::kEventFile) {
      code.events.push_back(trigger.target);
    }
  }
  return code;
}

// An event file's script code, or nothing when it holds none (all zero).
Result<std::optional<std::vector<std::byte>>> EventCodeOf(
    const SourceFile& source) {
  if (std::ranges::all_of(
          source.bytes, [](std::byte value) { return value == std::byte{}; })) {
    return std::nullopt;
  }
  auto script = room_gameplay::DecodeEventScript(source.bytes, source.path);
  if (!script) {
    return std::unexpected(std::format("{}: {}", source.path, script.error()));
  }
  auto bytes = Content::EncodeEventCode(script->instructions, source.path);
  if (!bytes) return std::unexpected(bytes.error());
  return std::move(*bytes);
}

// BATTLE.PRG's instruction lengths.
Result<std::vector<std::uint8_t>> ScriptLengthsOf(const SourceFile& program) {
  if (program.bytes.size() < kScriptLengthsAt + kScriptOpcodeCount) {
    return std::unexpected(std::format(
        "{} is too short for its script instruction lengths", program.path));
  }
  std::vector<std::uint8_t> lengths;
  lengths.reserve(kScriptOpcodeCount);
  for (std::size_t opcode = 0; opcode < kScriptOpcodeCount; ++opcode) {
    lengths.push_back(std::to_integer<std::uint8_t>(
        program.bytes[kScriptLengthsAt + opcode]));
  }
  return lengths;
}

// Each event file's script code with its path, by event number.
using EventCode =
    // NOLINTNEXTLINE(whitespace/indent_namespace): wrapped type alias.
    std::map<std::uint32_t, std::pair<std::string, std::vector<std::byte>>>;

Result<std::vector<RoomCode>> ReadRoomCode(const fs::path& root,
                                           std::span<const std::string> rooms) {
  std::vector<RoomCode> room_code;
  for (const std::string& path : rooms) {
    auto source = ReadSource(root, path);
    if (!source) return std::unexpected(source.error());
    auto code = RoomCodeOf(*source);
    if (!code) return std::unexpected(code.error());
    room_code.push_back(std::move(*code));
  }
  return room_code;
}

Result<EventCode> ReadEventCode(
    const fs::path& root,
    std::span<const std::pair<std::uint32_t, std::string>> event_files) {
  EventCode event_code;
  for (const auto& [number, path] : event_files) {
    auto source = ReadSource(root, path);
    if (!source) return std::unexpected(source.error());
    auto code = EventCodeOf(*source);
    if (!code) return std::unexpected(code.error());
    if (*code) event_code.try_emplace(number, path, std::move(**code));
  }
  return event_code;
}

// The set loads and event chains of every room's scripts.
Result<std::vector<RoomScripts>> ScanRoomScripts(
    std::vector<RoomCode>& room_code, std::span<const std::uint8_t> lengths) {
  std::vector<RoomScripts> room_scripts;
  for (RoomCode& room : room_code) {
    RoomScripts scripts{.room = std::move(room.room),
                        .requests = {},
                        .events = std::move(room.events)};
    for (std::size_t index = 0; index < room.scripts.size(); ++index) {
      auto requests = ScanScriptSetRequests(
          room.scripts[index], lengths,
          std::format("{} script {}", scripts.room, index));
      if (!requests) return std::unexpected(requests.error());
      std::ranges::copy(requests->sets,
                        std::back_inserter(scripts.requests.sets));
      std::ranges::copy(requests->events,
                        std::back_inserter(scripts.requests.events));
    }
    room_scripts.push_back(std::move(scripts));
  }
  return room_scripts;
}

Result<std::map<std::uint32_t, ScriptSetRequests>> ScanEventScripts(
    const EventCode& event_code, std::span<const std::uint8_t> lengths) {
  std::map<std::uint32_t, ScriptSetRequests> events;
  for (const auto& [number, code] : event_code) {
    auto requests = ScanScriptSetRequests(code.second, lengths, code.first);
    if (!requests) return std::unexpected(requests.error());
    events.emplace(number, std::move(*requests));
  }
  return events;
}

}  // namespace

Result<ScriptSetRequests> ScanScriptSetRequests(
    std::span<const std::byte> code, std::span<const std::uint8_t> lengths,
    std::string_view where) {
  if (lengths.size() != kScriptOpcodeCount) {
    return std::unexpected(std::format("{}: {} instruction lengths, not {}",
                                       where, lengths.size(),
                                       kScriptOpcodeCount));
  }
  ScriptSetRequests requests;
  std::size_t at = 0;
  while (at < code.size()) {
    const auto opcode = std::to_integer<std::uint8_t>(code[at]);
    const std::size_t length = lengths[opcode];
    if (length == 0) {
      return std::unexpected(std::format(
          "{}: opcode 0x{:02X} at byte {} has no instruction length", where,
          opcode, at));
    }
    if (length > code.size() - at) {
      return std::unexpected(std::format(
          "{}: the {}-byte instruction 0x{:02X} at byte {} runs past the "
          "{}-byte script",
          where, length, opcode, at, code.size()));
    }
    const auto instruction = code.subspan(at, length);
    if (opcode == kLoadObjectModel) {
      if (length < kLoadObjectModelBytes) {
        return std::unexpected(std::format(
            "{}: opcode 0x{:02X} takes {} bytes, fewer than its operands",
            where, opcode, length));
      }
      const unsigned selector =
          std::to_integer<unsigned>(instruction[kSelectorAt]);
      const unsigned mode = (selector >> kObjectModeShift) & kObjectModeMask;
      if (mode == kLoadModel || mode == kLoadModelWithTextures) {
        requests.sets.push_back(
            source_bytes::Read(instruction, kModelAt, kHalfBytes));
      }
    } else if (opcode == kLoadNextEvent) {
      if (length < kLoadNextEventBytes) {
        return std::unexpected(std::format(
            "{}: opcode 0x{:02X} takes {} bytes, fewer than its operands",
            where, opcode, length));
      }
      const auto event = static_cast<std::int16_t>(static_cast<std::uint16_t>(
          source_bytes::Read(instruction, kEventAt, kHalfBytes)));
      if (event >= 0) {
        requests.events.push_back(static_cast<std::uint32_t>(event));
      }
    }
    at += length;
  }
  return requests;
}

Result<AnimationSetIdentities> NameAnimationSets(
    std::span<const std::string> sets,
    const std::map<std::uint32_t, std::string>& set_files,
    std::span<const RoomScripts> rooms,
    const std::map<std::uint32_t, ScriptSetRequests>& events,
    const RoomIdentities& room_names) {
  std::vector<const RoomScripts*> ordered;
  for (const RoomScripts& room : rooms) ordered.push_back(&room);
  std::ranges::sort(ordered, {}, &RoomScripts::room);
  std::map<std::string_view, std::string_view> named;
  for (const RoomScripts* room : ordered) {
    const auto name = room_names.find(room->room);
    if (name == room_names.end() || name->second.display_name.empty()) {
      continue;
    }
    for (const std::uint32_t number : RoomSets(*room, events)) {
      const auto file = set_files.find(number);
      if (file != set_files.end()) {
        named.try_emplace(file->second, name->second.display_name);
      }
    }
  }
  std::map<std::string_view, std::string> scenes;
  for (const auto& event : Content::EventIdentities()) {
    const auto script = events.find(event.number);
    if (script == events.end() || event.id.starts_with("event.debug-")) {
      continue;
    }
    for (const auto number : script->second.sets) {
      const auto file = set_files.find(number);
      if (file == set_files.end()) continue;
      auto name =
          std::string(event.id.substr(std::string_view("event.").size()));
      std::ranges::replace(name, '-', ' ');
      scenes.try_emplace(file->second, "Scene " + name);
    }
  }
  for (const auto& [path, name] : scenes) named.try_emplace(path, name);
  for (const RoomScripts* room : ordered) {
    // A missing room registration is not an inspected, untitled scene.
    if (!room_names.contains(room->room)) continue;
    const auto scene =
        std::ranges::find(kSceneRooms, room->room, &SceneRoom::room);
    if (scene == kSceneRooms.end()) continue;
    for (const auto number : room->requests.sets) {
      const auto file = set_files.find(number);
      if (file != set_files.end()) named.try_emplace(file->second, scene->role);
    }
  }
  return NamePaths(sets, named, kAnimationSetIdPrefix, UntitledSlug);
}

Result<AnimationSetIdentities> ReadAnimationSetIdentities(
    const fs::path& root, std::span<const DataStore::Entry> entries) {
  std::vector<std::string> sets;
  std::vector<std::string> rooms;
  std::vector<std::pair<std::uint32_t, std::string>> event_files;
  bool program_listed = false;
  for (const DataStore::Entry& entry : entries) {
    if (entry.form != kRawForm) continue;
    if (entry.path.ends_with(Content::kEsqExtension)) {
      sets.push_back(entry.path);
    } else if (entry.path.ends_with(Content::kRoomExtension)) {
      rooms.push_back(entry.path);
    } else if (const auto event = EventNumberOf(entry.path)) {
      event_files.emplace_back(*event, entry.path);
    } else if (entry.path == kBattleProgramPath) {
      program_listed = true;
    }
  }
  if (sets.empty() || !program_listed) {
    return NameAnimationSets(sets, {}, {}, {}, {});
  }
  auto program = ReadSource(root, kBattleProgramPath);
  if (!program) return std::unexpected(program.error());
  auto set_files = SharedSetFiles(*program, entries);
  if (!set_files) return std::unexpected(set_files.error());
  auto room_code = ReadRoomCode(root, rooms);
  if (!room_code) return std::unexpected(room_code.error());
  auto event_code = ReadEventCode(root, event_files);
  if (!event_code) return std::unexpected(event_code.error());
  const bool scripted =
      !event_code->empty() ||
      std::ranges::any_of(*room_code, [](const RoomCode& room) {
        return !room.scripts.empty();
      });
  std::vector<std::uint8_t> lengths;
  if (scripted) {
    auto read = ScriptLengthsOf(*program);
    if (!read) return std::unexpected(read.error());
    lengths = std::move(*read);
  }
  auto room_scripts = ScanRoomScripts(*room_code, lengths);
  if (!room_scripts) return std::unexpected(room_scripts.error());
  auto events = ScanEventScripts(*event_code, lengths);
  if (!events) return std::unexpected(events.error());
  auto names = ReadRoomIdentities(root, entries);
  if (!names) return std::unexpected(names.error());
  return NameAnimationSets(sets, *set_files, *room_scripts, *events, *names);
}

std::string AnimationSetFileName(std::string_view id) {
  if (id.starts_with(kAnimationSetIdPrefix)) {
    id.remove_prefix(kAnimationSetIdPrefix.size());
  }
  return std::format("{}{}", id, kJsonSuffix);
}

namespace {
using Output = Content::ConversionOutput;
using Changes = std::map<std::string, std::string, std::less<>>;
using Json = Content::JsonDocument;
using Bytes = std::vector<std::byte>;
using Pending = std::map<std::string, Bytes>;
constexpr std::string_view kOldSet = "animation-set.untitled-";
constexpr std::string_view kOldTexture = "actor-texture.untitled-";

bool NeedsSceneName(const Output& output) {
  if (!output.alias_of.empty()) return false;
  return (output.converter == Content::kEsqAnimationSetConverterName &&
          output.id.starts_with(kOldSet)) ||
         (output.converter == Content::kEtmTextureConverterName &&
          output.id.starts_with(kOldTexture));
}

Result<void> PlanSceneNames(const Content::ConversionManifest& manifest,
                            const AnimationSetIdentities& names,
                            Changes& changes) {
  for (const auto& output : manifest.outputs) {
    if (!NeedsSceneName(output)) continue;
    const bool sheet = output.id.starts_with(kOldTexture);
    std::string_view source = output.source;
    if (sheet) {
      const auto set = SheetSetOf(output);
      if (!set) return std::unexpected(set.error());
      source = *set;
    }
    const auto found = names.find(source);
    if (found == names.end() ||
        !found->second.id.starts_with("animation-set.scene-")) {
      continue;
    }
    const auto previous = UntitledSlug(source);
    if (!previous || !output.id.ends_with("." + *previous)) {
      return std::unexpected(output.id + ": set source does not match its ID");
    }
    auto id = found->second.id;
    if (sheet) {
      auto texture = ActorTextureId(id);
      if (!texture) return std::unexpected(texture.error());
      id = std::move(*texture);
    }
    if (manifest.Find(id)) {
      return std::unexpected(id + ": identity already registered");
    }
    changes.emplace(output.id, std::move(id));
  }
  return {};
}

Bytes AsBytes(const std::string& text) {
  const auto bytes = std::as_bytes(std::span(text));
  return {bytes.begin(), bytes.end()};
}

Result<void> MoveSceneResource(const fs::path& root, Output& output,
                               const std::string& id, Pending& pending) {
  const bool sheet = output.id.starts_with(kOldTexture);
  const auto prefix = [&](const std::string& key) {
    if (!sheet) {
      return std::format("{}/{}", Content::kAnimationSetDirectory,
                         AnimationSetFileName(key));
    }
    return std::format("{}/{}/", Content::kActorTextureDirectory,
                       key.substr(key.find('.') + 1));
  };
  const auto before = prefix(output.id);
  const auto after = prefix(id);
  for (auto& file : output.files) {
    if (sheet ? !file.starts_with(before) : file != before) {
      return std::unexpected(output.id + ": unexpected file " + file);
    }
    auto bytes = ReadFileBytes(root / Platform::Utf8Path(file));
    if (!bytes) return std::unexpected(bytes.error());
    const auto target = after + file.substr(before.size());
    if (fs::exists(root / Platform::Utf8Path(target)) ||
        pending.contains(target)) {
      return std::unexpected(target +
                             ": refusing to replace existing artwork or set");
    }
    if (sheet && file.ends_with(Content::kImageSidecarSuffix)) {
      auto doc = Content::ParseJsonText(*bytes, file);
      if (!doc) return std::unexpected(doc.error());
      const auto previous = Content::JsonMembers(*doc, file).String("id");
      auto model = std::string_view(file).substr(before.size());
      model.remove_suffix(Content::kImageSidecarSuffix.size());
      if (!previous || *previous != ActorTextureRegionId(output.id, model)) {
        return std::unexpected(file + ": mismatched region identity");
      }
      doc->at("id") = ActorTextureRegionId(id, model);
      *bytes = AsBytes(Content::FormatJsonText(*doc) + "\n");
    }
    pending.emplace(target, std::move(*bytes));
    file = target;
  }
  output.id = id;
  return {};
}

Result<void> StageSceneRequests(const fs::path& root, const Changes& changes,
                                Pending& pending) {
  const auto path = Content::kAnimationSetRequestsPath;
  auto text = Content::ReadTextFile(root / Platform::Utf8Path(path));
  if (!text) return std::unexpected(text.error());
  bool changed = false;
  for (const auto column : {"animation_set", "effect_texture"}) {
    auto renamed = RenameRequestIds(*text, column, changes);
    if (!renamed) return std::unexpected(renamed.error());
    if (*renamed) {
      *text = std::move(**renamed);
      changed = true;
    }
  }
  if (auto read = Content::ParseAnimationSetRequests(*text); !read) {
    return std::unexpected(read.error());
  }
  if (changed) pending.emplace(path, AsBytes(*text));
  return {};
}

void NameScriptSets(Json& script, const Changes& changes) {
  if (script.is_null() || !script.contains("instructions")) return;
  for (auto& op : script.at("instructions")) {
    if (!op.contains("op") || op.at("op") != "load_object_model") continue;
    auto model = op.find("model");
    if (model == op.end() || !model->is_string()) continue;
    const auto found = changes.find(model->get<std::string>());
    if (found != changes.end()) *model = found->second;
  }
}

Result<void> StageScenePrograms(const fs::path& root, const Output& output,
                                const Changes& changes, Pending& pending) {
  const bool room = output.converter == Content::kRoomConverterName;
  std::string path;
  if (room) {
    const auto directory = Content::RoomDirectoryOf(output.id);
    if (!directory) return std::unexpected(directory.error());
    path = std::format("{}/{}", *directory, Content::kRoomFile);
  } else {
    if (!output.id.starts_with("events.")) {
      return std::unexpected(output.id + ": invalid event registration");
    }
    path = Content::EventPath(
        output.id.substr(Content::kEventScriptDirectory.size() + 1));
  }
  if (!std::ranges::contains(output.files, path)) {
    return std::unexpected(output.id + ": missing script ownership for " +
                           path);
  }
  auto bytes = ReadFileBytes(root / Platform::Utf8Path(path));
  if (!bytes) return std::unexpected(bytes.error());
  auto json = Content::ParseJsonText(*bytes, path);
  if (!json) return std::unexpected(json.error());
  auto id = Content::JsonMembers(*json, path).String("id");
  if (!id || (room ? *id : Content::EventOutputId(*id)) != output.id) {
    return std::unexpected(path + ": mismatched script identity");
  }
  const auto before = *json;
  if (room) {
    if (!json->contains("gameplay") ||
        !json->at("gameplay").contains("entry_script") ||
        !json->at("gameplay").contains("door_scripts") ||
        !json->at("gameplay").at("door_scripts").is_array()) {
      return std::unexpected(path + ": missing room programs");
    }
    auto& gameplay = json->at("gameplay");
    NameScriptSets(gameplay.at("entry_script"), changes);
    for (auto& script : gameplay.at("door_scripts")) {
      NameScriptSets(script, changes);
    }
  } else {
    if (!json->contains("script")) {
      return std::unexpected(path + ": missing script");
    }
    NameScriptSets(json->at("script"), changes);
  }
  if (*json != before) {
    pending.emplace(path, AsBytes(Content::FormatJsonText(*json) + "\n"));
  }
  return {};
}

Result<void> StageSceneOutput(const fs::path& root, const Output& previous,
                              const Changes& changes, ConverterBatch& batch,
                              Pending& pending) {
  auto output = previous;
  if (!output.alias_of.empty()) {
    if (auto target = changes.find(output.alias_of); target != changes.end()) {
      output.alias_of = target->second;
      output.note = "Compatibility alias of " + target->second;
    }
  } else if (auto name = changes.find(output.id); name != changes.end()) {
    if (auto moved = MoveSceneResource(root, output, name->second, pending);
        !moved) {
      return moved;
    }
    batch.outputs.push_back(AliasOutputOf(output, previous.id));
  } else if (output.id == Content::kAnimationSetRequestsOutputId) {
    if (!std::ranges::contains(output.files,
                               Content::kAnimationSetRequestsPath)) {
      return std::unexpected(output.id + ": missing request table ownership");
    }
    if (auto table = StageSceneRequests(root, changes, pending); !table) {
      return table;
    }
  } else if (output.converter == Content::kEventScriptConverter.name ||
             output.converter == Content::kRoomConverterName) {
    if (auto scripts = StageScenePrograms(root, output, changes, pending);
        !scripts) {
      return scripts;
    }
  }
  batch.outputs.push_back(std::move(output));
  return {};
}

Result<void> StageSceneBatch(const fs::path& root,
                             const Content::ConversionManifest& manifest,
                             const Changes& changes, ConverterBatch& batch,
                             Pending& pending) {
  for (const auto& output : manifest.outputs) {
    if (output.converter != batch.name) continue;
    const auto size = pending.size();
    if (auto staged = StageSceneOutput(root, output, changes, batch, pending);
        !staged) {
      return staged;
    }
    if (pending.size() == size) continue;
    auto owned = output;
    if (changes.contains(output.id)) {
      const auto& target = batch.outputs.back();
      if (auto valid = CheckAuthoringOwnership(manifest, root, target, false);
          !valid) {
        return valid;
      }
    } else {
      std::erase_if(owned.files,
                    [&](const auto& file) { return !pending.contains(file); });
    }
    if (auto valid = CheckAuthoringOwnership(manifest, root, owned, false);
        !valid) {
      return valid;
    }
  }
  return {};
}
}  // namespace

Result<std::vector<std::string>> SceneSetAliases(std::string_view set_path,
                                                 std::string_view id,
                                                 std::string legacy) {
  std::vector<std::string> aliases;
  aliases.push_back(std::move(legacy));
  const auto dot = id.find('.');
  if (dot != std::string_view::npos &&
      id.substr(dot + 1).starts_with("scene-")) {
    const auto old = UntitledSlug(set_path);
    if (!old) return std::unexpected(old.error());
    aliases.push_back(std::string(id.substr(0, dot + 1)) + *old);
  }
  return aliases;
}

Result<std::size_t> UpgradeSceneSetIds(const fs::path& root) {
  const auto previous = Content::LoadConversionManifest(root);
  if (!previous) return std::unexpected(previous.error());
  if (!*previous ||
      !std::ranges::any_of((**previous).outputs, NeedsSceneName)) {
    return 0;
  }
  const auto& manifest = **previous;
  const auto entries = DataStore::LoadManifest(root);
  if (!entries) return std::unexpected(entries.error());
  const auto names = ReadAnimationSetIdentities(root, *entries);
  if (!names) return std::unexpected(names.error());
  Changes changes;
  if (auto plan = PlanSceneNames(manifest, *names, changes); !plan) {
    return std::unexpected(plan.error());
  }
  if (changes.empty()) return 0;
  Pending pending;
  std::vector<ConverterBatch> batches;
  for (const auto converter :
       {Content::kEsqAnimationSetConverterName,
        Content::kEtmTextureConverterName,
        Content::kAnimationSetRequestsConverter.name,
        Content::kEventScriptConverter.name, Content::kRoomConverterName}) {
    const auto version = manifest.converters.find(converter);
    if (version == manifest.converters.end()) continue;
    auto& batch = batches.emplace_back(
        StartBatch(manifest, converter, version->second, false));
    if (auto staged = StageSceneBatch(root, manifest, changes, batch, pending);
        !staged) {
      return std::unexpected(staged.error());
    }
  }
  std::vector<OutputBytes> files;
  for (const auto& [file, bytes] : pending) files.push_back({file, bytes});
  auto published = PublishPreparedBatches(root, manifest, batches, files);
  if (!published) return std::unexpected(published.error());
  return files.size() + 1;
}

}  // namespace VS::Extract
