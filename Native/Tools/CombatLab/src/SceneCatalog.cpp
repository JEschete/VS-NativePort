#include "CombatLab/SceneCatalog.hpp"

#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "CombatLab/DoorTests.hpp"
#include "Content/ConversionManifest.hpp"
#include "Content/ConvertedRooms.hpp"
#include "Content/DataStore.hpp"
#include "Content/EventScript.hpp"
#include "Content/EventScriptLoading.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomGameplay.hpp"
#include "Content/RoomGameplayJsonFormat.hpp"
#include "Event/ScriptControlOpcodes.hpp"
#include "Event/ScriptVm.hpp"
#include "Event/ScriptVmLive.hpp"

namespace VS::combat_lab {
namespace {
namespace event = VS::Event;

// How the production handler of an opcode moves the script cursor.
enum class SceneFlow {
  kRefused,
  kNext,
  kBranch,
  kJump,
  kLoop,
  kThread,
  kReturn,
  kFinish,
  kSpecial,
};

event::ScriptOpcode HandlerOf(std::uint8_t opcode) {
  return event::RegisteredScriptOpcodes(event::ScriptDispatch::kNormal)[opcode];
}

SceneFlow FlowOf(event::ScriptOpcode handler) {
  if (handler == nullptr || handler == event::ScriptReportInvalidOpcode) {
    return SceneFlow::kRefused;
  }
  if (handler == event::ScriptBranchOnFlagImmediate ||
      handler == event::ScriptBranchOnFlagPair ||
      handler == event::ScriptBranchOnCachedFlag ||
      handler == event::ScriptEndCutsceneAndJump) {
    return SceneFlow::kBranch;
  }
  if (handler == event::ScriptJumpForward) return SceneFlow::kJump;
  if (handler == event::ScriptLoopBackward) return SceneFlow::kLoop;
  if (handler == event::CommandStartScriptContext) return SceneFlow::kThread;
  if (handler == event::ScriptReturnToSavedAddress) return SceneFlow::kReturn;
  if (handler == event::CommandFinishEvent ||
      handler == event::CommandStopScriptContext) {
    return SceneFlow::kFinish;
  }
  if (handler == event::CommandSpecialOperation) return SceneFlow::kSpecial;
  return SceneFlow::kNext;
}

std::string Where(std::size_t index, const Content::EventOpcodeSpec& spec) {
  return std::format("instruction {} ({})", index, spec.name);
}

// The value of `spec`'s argument `name` in `instruction`.
std::int32_t ArgumentOf(const Content::EventOpcodeSpec& spec,
                        const Content::EventInstruction& instruction,
                        std::size_t index, std::string_view name) {
  const auto argument = Content::EventArgumentIndex(spec, name);
  if (!argument) {
    throw std::runtime_error(
        std::format("{} has no argument {}", Where(index, spec), name));
  }
  return instruction.arguments.at(*argument);
}

// The instruction `spec`'s branch argument leads to.
std::size_t BranchTargetOf(const Content::EventOpcodeSpec& spec,
                           const Content::EventInstruction& instruction,
                           std::size_t index, std::size_t instructions) {
  for (std::size_t slot = 0; slot < spec.arguments.size(); ++slot) {
    const auto kind = spec.arguments[slot].kind;
    if (kind != Content::EventArgumentKind::kBranch &&
        kind != Content::EventArgumentKind::kBranchBack) {
      continue;
    }
    const std::int32_t target = instruction.arguments.at(slot);
    if (target < 0 || std::cmp_greater_equal(target, instructions)) {
      throw std::runtime_error(
          std::format("{} {} leads to instruction {}, outside the program",
                      Where(index, spec), spec.arguments[slot].name, target));
    }
    return static_cast<std::size_t>(target);
  }
  throw std::runtime_error(
      std::format("{} has no branch argument", Where(index, spec)));
}

nlohmann::json DescribeRoomChange(const Content::EventOpcodeSpec& spec,
                                  const Content::EventInstruction& instruction,
                                  std::size_t index) {
  const auto argument = [&](std::string_view name) {
    return ArgumentOf(spec, instruction, index, name);
  };
  const std::int32_t zone = argument("zone");
  return {{"destination",
           {{"zone", zone},
            {"room", argument("room")},
            {"zone_mode", zone == 0 ? "current" : "explicit"}}},
          {"entry",
           {{"x", argument("tile_x")},
            {"z", argument("tile_z")},
            {"surface", argument("surface")},
            {"facing", argument("facing")},
            {"entry_step", argument("entry_step") != 0},
            {"walks_in", argument("walks_in") != 0}}},
          {"keep_event", argument("keep_event") != 0},
          {"zone_music_switch", argument("zone_music_switch") != 0},
          {"transition",
           {{"effect", argument("effect")}, {"speed", argument("speed")}}}};
}

nlohmann::json DescribeInstruction(const Content::EventOpcodeSpec& spec,
                                   const Content::EventInstruction& instruction,
                                   std::size_t index,
                                   event::ScriptOpcode handler) {
  auto arguments = nlohmann::json::object();
  for (std::size_t slot = 0; slot < spec.arguments.size(); ++slot) {
    arguments[std::string(spec.arguments[slot].name)] =
        instruction.arguments.at(slot);
  }
  nlohmann::json command = {{"index", index},
                            {"op", spec.name},
                            {"opcode", spec.code},
                            {"arguments", std::move(arguments)}};
  if (!instruction.label.empty()) command["label"] = instruction.label;
  if (handler == event::CommandLoadNextEvent) {
    command["operation"] = "load_next_event";
    command["event_id"] = ArgumentOf(spec, instruction, index, "event");
  } else if (handler == event::ScriptChangeRoomOpcode) {
    command["operation"] = "change_room";
    command.update(DescribeRoomChange(spec, instruction, index));
  }
  return command;
}

std::string_view EdgeKind(SceneFlow flow) {
  switch (flow) {
    case SceneFlow::kLoop:
      return "loop";
    case SceneFlow::kThread:
      return "parent_thread";
    default:
      return "branch";
  }
}

nlohmann::json DescribeScript(const Content::EventScript& script,
                              std::size_t& errors) {
  try {
    return DescribeSceneScript(script);
  } catch (const std::runtime_error& error) {
    ++errors;
    return {{"status", "invalid"}, {"error", error.what()}};
  }
}

nlohmann::json DescribeTriggers(
    std::span<const Content::RoomTrigger> triggers) {
  auto result = nlohmann::json::array();
  for (std::size_t index = 0; index < triggers.size(); ++index) {
    const auto& trigger = triggers[index];
    const bool door = trigger.run == Content::RoomTriggerRun::kDoorScript;
    nlohmann::json described = {{"index", index},
                                {"requests", trigger.requests},
                                {"run", door ? "door_script" : "event_file"},
                                {"target", trigger.target},
                                {"conditions", nlohmann::json::array()}};
    if (!door) described["event"] = Content::EventId(trigger.target);
    for (const auto& condition : trigger.conditions) {
      described["conditions"].push_back(
          {{"type", condition.type},
           {"negated", condition.negated},
           {"operands",
            Content::room_gameplay_json::TriggerArgumentsJson(condition, {})}});
    }
    result.push_back(std::move(described));
  }
  return result;
}

nlohmann::json DescribeRoomScripts(const Content::RoomGameplay& gameplay,
                                   std::size_t& errors) {
  nlohmann::json room = {{"triggers", DescribeTriggers(gameplay.triggers)},
                         {"scripts", nlohmann::json::array()}};
  if (gameplay.entry_script) {
    auto script = DescribeScript(*gameplay.entry_script, errors);
    script["source"] = "room_entry";
    room["scripts"].push_back(std::move(script));
  }
  for (std::size_t selector = 0; selector < gameplay.door_scripts.size();
       ++selector) {
    const auto& door = gameplay.door_scripts[selector];
    if (!door) continue;
    auto script = DescribeScript(*door, errors);
    script["source"] = "door_script";
    script["selector"] = selector;
    room["scripts"].push_back(std::move(script));
  }
  return room;
}

nlohmann::json DescribeRoomContext(int zone, const Game::EncounterRoom& room) {
  nlohmann::json context{{"zone", zone}, {"room", room.index}};
  const auto start = FindRoomFixtureStart(room, room.entrance);
  if (!start) {
    context["unavailable"] = room.unavailable_reason.empty()
                                 ? "no supported non-door fixture tile"
                                 : room.unavailable_reason;
    return context;
  }
  context["supported_start"] = {{"x", start->x},
                                {"z", start->z},
                                {"facing", start->facing},
                                {"surface", start->surface}};
  context["fixture_scope"] =
      "original supported non-door tile; story prerequisites not granted";
  auto alternatives = nlohmann::json::array();
  for (const int z : {0, room.depth - 1}) {
    for (const int x : {0, room.width - 1}) {
      const auto corner = FindRoomFixtureStart(room, {x, z, 0, 0});
      if (corner) {
        alternatives.push_back({{"x", corner->x},
                                {"z", corner->z},
                                {"facing", corner->facing},
                                {"surface", corner->surface}});
      }
    }
  }
  context["supported_alternatives"] = std::move(alternatives);
  auto supported = nlohmann::json::array();
  for (int z = 0; z < room.depth; ++z) {
    for (int x = 0; x < room.width; ++x) {
      if (IsRoomFixtureTile(room, x, z)) {
        supported.push_back({{"x", x}, {"z", z}});
      }
    }
  }
  context["supported_tiles"] = std::move(supported);
  return context;
}

nlohmann::json UnverifiedAsset(std::string_view asset, std::string_view kind) {
  return {{"asset", asset},
          {"kind", kind},
          {"playback", "unverified"},
          {"preconditions", "not_established"}};
}

std::size_t ErrorsOf(const nlohmann::json& assets) {
  std::size_t errors = 0;
  for (const auto& asset : assets) {
    errors += asset.value("errors", std::size_t{0});
  }
  return errors;
}
}  // namespace

nlohmann::json DescribeSceneScript(const Content::EventScript& script) {
  const auto& instructions = script.instructions;
  if (instructions.empty()) return {{"status", "empty"}, {"instructions", 0}};
  auto commands = nlohmann::json::array();
  auto edges = nlohmann::json::array();
  auto unresolved = nlohmann::json::array();
  std::set<std::size_t> pending{0};
  std::set<std::size_t> visited;
  while (!pending.empty()) {
    const std::size_t index = *pending.begin();
    pending.erase(pending.begin());
    if (!visited.insert(index).second) continue;
    const auto& instruction = instructions[index];
    const auto handler = HandlerOf(instruction.opcode);
    const auto flow = FlowOf(handler);
    const auto* spec = Content::FindEventOpcode(instruction.opcode);
    if (spec == nullptr || flow == SceneFlow::kRefused) {
      throw std::runtime_error(
          std::format("instruction {}: the VM refuses opcode {:02X}", index,
                      instruction.opcode));
    }
    commands.push_back(DescribeInstruction(*spec, instruction, index, handler));
    const auto link = [&](std::size_t target, std::string_view kind) {
      edges.push_back({{"from", index}, {"to", target}, {"kind", kind}});
      pending.insert(target);
    };
    if (flow == SceneFlow::kReturn) {
      unresolved.push_back({{"index", index}, {"kind", "saved_return_cursor"}});
      continue;
    }
    if (flow == SceneFlow::kFinish) continue;
    if (flow == SceneFlow::kSpecial) {
      unresolved.push_back(
          {{"index", index}, {"kind", "special_operation_preconditions"}});
    }
    if (flow == SceneFlow::kBranch || flow == SceneFlow::kJump ||
        flow == SceneFlow::kLoop || flow == SceneFlow::kThread) {
      link(BranchTargetOf(*spec, instruction, index, instructions.size()),
           EdgeKind(flow));
      if (flow == SceneFlow::kJump) continue;
    }
    if (index + 1 >= instructions.size()) {
      throw std::runtime_error(
          std::format("{} runs past the program's end", Where(index, *spec)));
    }
    link(index + 1, flow == SceneFlow::kThread ? "child_thread" : "next");
  }
  return {{"status", "indexed"},
          {"instructions", instructions.size()},
          {"text_lines", script.text.size()},
          {"commands", std::move(commands)},
          {"edges", std::move(edges)},
          {"unresolved", std::move(unresolved)},
          {"playback", "unverified"},
          {"preconditions", "not_established"}};
}

nlohmann::json ReadSceneEvents(const Content::DataStore& store) {
  auto assets = nlohmann::json::array();
  const auto* manifest = store.Conversions();
  if (manifest == nullptr) return assets;
  for (const auto& output : manifest->outputs) {
    if (output.converter != Content::kEventScriptConverter.name) continue;
    const std::string id =
        output.id.substr(Content::kEventScriptDirectory.size() + 1);
    const auto number = Content::EventNumber(id);
    if (!number) continue;
    auto asset = UnverifiedAsset(Content::EventId(*number), "external_event");
    asset["event_id"] = *number;
    asset["source"] = output.source;
    std::size_t errors = 0;
    const auto script = Content::LoadEventScript(store, id);
    if (script) {
      asset["definition"] = DescribeScript(**script, errors);
    } else {
      ++errors;
      asset["definition"] = {{"status", "invalid"}, {"error", script.error()}};
    }
    asset["errors"] = errors;
    assets.push_back(std::move(asset));
  }
  return assets;
}

nlohmann::json ReadSceneRooms(const Content::DataStore& store,
                              const std::vector<Game::EncounterZone>& catalog) {
  std::map<std::string, nlohmann::json, std::less<>> contexts;
  for (const auto& zone : catalog) {
    for (const auto& room : zone.rooms) {
      if (room.asset.empty()) continue;
      auto& rooms = contexts[room.asset];
      if (rooms.is_null()) rooms = nlohmann::json::array();
      rooms.push_back(DescribeRoomContext(zone.id, room));
    }
  }
  auto assets = nlohmann::json::array();
  const auto* manifest = store.Conversions();
  if (manifest == nullptr) return assets;
  auto reader = Content::RoomRecordsReader::Open(store);
  if (!reader) throw std::runtime_error(reader.error());
  for (const auto& output : manifest->outputs) {
    if (output.converter != Content::kRoomConverterName ||
        !output.alias_of.empty()) {
      continue;
    }
    auto asset = UnverifiedAsset(output.id, "room_events");
    asset["source"] = output.source;
    const auto found = contexts.find(output.source);
    asset["rooms"] =
        found == contexts.end() ? nlohmann::json::array() : found->second;
    std::size_t errors = 0;
    const auto records = reader->Load(output.id);
    if (records) {
      asset["zone"] = records->zone;
      asset["definition"] = DescribeRoomScripts(records->gameplay, errors);
    } else {
      ++errors;
      asset["definition"] = {{"status", "invalid"}, {"error", records.error()}};
    }
    asset["errors"] = errors;
    assets.push_back(std::move(asset));
  }
  return assets;
}

nlohmann::json ReadSceneCatalog(
    const std::vector<Game::EncounterZone>& catalog) {
  const auto* store = Content::DataStore::Get();
  if (store == nullptr) {
    throw std::runtime_error("scene catalog has no data store");
  }
  auto assets = ReadSceneEvents(*store);
  for (auto& room : ReadSceneRooms(*store, catalog)) {
    assets.push_back(std::move(room));
  }
  for (const auto& entry : store->Entries()) {
    const bool animation =
        entry.path.ends_with(".SEQ") || entry.path.ends_with(".ESQ");
    const bool movie = entry.path.ends_with(".STR");
    if (!animation && !movie) continue;
    auto asset =
        UnverifiedAsset(entry.path, animation ? "actor_animation" : "movie");
    asset["lba"] = entry.lba;
    asset["bytes"] = entry.size;
    assets.push_back(std::move(asset));
  }
  return {{"schema", 2},
          {"coverage", "static_scene_inventory"},
          {"data_root", store->Root().string()},
          {"errors", ErrorsOf(assets)},
          {"assets", std::move(assets)}};
}
}  // namespace VS::combat_lab
