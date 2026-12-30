#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Actors/ActorRecord.hpp"
#include "Actors/ActorSpawningLive.hpp"
#include "Actors/Movement.hpp"
#include "Actors/ShpModel.hpp"
#include "Battle/AbilityState.hpp"
#include "Battle/Action.hpp"
#include "Battle/ActionCatalogLive.hpp"
#include "Battle/ActionFlow.hpp"
#include "Battle/Actor.hpp"
#include "Battle/Ai/ActorState.hpp"
#include "Battle/Ai/ActorStateStore.hpp"
#include "Battle/Ai/AiState.hpp"
#include "Battle/Damage.hpp"
#include "Battle/EncounterHooks.hpp"
#include "Boot/SessionLive.hpp"
#include "CombatLab/Trace.hpp"
#include "Content/RoomDefinition.hpp"
#include "Content/RoomNavigation.hpp"
#include "Core/RandomLive.hpp"
#include "Diagnostics/PlayerObservation.hpp"
#include "Diagnostics/SceneTrace.hpp"
#include "Effects/Instance.hpp"
#include "Effects/OutputTrace.hpp"
#include "Effects/Runtime.hpp"
#include "Event/ScriptVmLive.hpp"
#include "Event/ScriptVmLiveState.hpp"
#include "Field/ActorCollisionLive.hpp"
#include "Field/CameraLiveState.hpp"
#include "Field/Collision.hpp"
#include "Field/Gimmicks.hpp"
#include "Field/Interactions.hpp"
#include "Input/ControllerLive.hpp"
#include "Items/InventoryLive.hpp"
#include "Items/LootLiveState.hpp"
#include "Legacy/Psx.hpp"
#include "Menu/Framework/Framework.hpp"
#include "Menu/Framework/FrameworkLive.hpp"
#include "Menu/Framework/FrameworkLiveState.hpp"
#include "Menu/Framework/OwnedScreensLive.hpp"
#include "Menu/Loot/LootScreen.hpp"
#include "Menu/Magic.hpp"
#include "Menu/MenuSessionRestore.hpp"
#include "Menu/Results/ResultsScreenLive.hpp"
#include "Platform/App.hpp"
#include "State/Progress.hpp"
#include "State/ScriptFlagsLive.hpp"
#include "State/StateFlags.hpp"
#include "State/Timers.hpp"
#include "TestSupport/BattleCatalogRoot.hpp"
#include "TestSupport/Inventory.hpp"
#include "TestSupport/RoomInstances.hpp"
#include "TestSupport/ScriptSources.hpp"

using VS::Battle::ActionState;
using VS::Battle::kActionTypeAbility;
using VS::Battle::kActionTypeBaseAttack;
using VS::Battle::kActionTypeItem;
using VS::Battle::kActionTypeSpell;

namespace {
namespace event = VS::Event;

template <class T>
T& Present(std::optional<T>& value) {
  if (!value.has_value()) {
    throw std::bad_optional_access();
  }
  return value.value();
}

struct TraceScope {
  std::filesystem::path parent =
      std::filesystem::temp_directory_path() /
      ("vs-combat-trace-" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count()));
  std::filesystem::path run;
  std::filesystem::path events;
  std::filesystem::path log;
  std::vector<std::filesystem::path> files;
  std::vector<std::filesystem::path> directories;

  std::filesystem::path Write(std::string_view name,
                              const nlohmann::json& value) {
    std::filesystem::create_directories(parent);
    const auto path = parent / name;
    files.push_back(path);
    std::ofstream stream(path);
    stream << value.dump();
    stream.flush();
    if (!stream) throw std::runtime_error("cannot write test sequence fixture");
    return path;
  }

  ~TraceScope() {
    VS::Core::SetLogLevel(VS::Core::LogLevel::Info);
    VS::Core::SetLogChannels("");
    std::error_code error;
    for (const auto& path : files) std::filesystem::remove(path, error);
    for (const auto& path : directories) std::filesystem::remove(path, error);
    if (!events.empty()) std::filesystem::remove(events, error);
    if (!log.empty()) std::filesystem::remove(log, error);
    if (!run.empty()) std::filesystem::remove(run, error);
    std::filesystem::remove(parent, error);
  }
};

VS::Game::EncounterState SampleState() {
  VS::Game::EncounterState state;
  state.ready = true;
  state.rewards_available = false;
  VS::Game::EncounterActorState actor;
  actor.slot = 2;
  actor.spawn_index = 3;
  actor.hp = 0;
  actor.defeated = true;
  actor.ai_present = true;
  actor.ai_target = 0;
  actor.ai_candidates = 2;
  actor.ai_engagement_frames = 32;
  actor.ai_movement_mode = 1;
  actor.ai_destination_x = 4;
  actor.ai_destination_z = 9;
  state.actors.push_back(actor);
  state.pending_loot.push_back({2, {{0, 323, 2}, {2, 324, 1}}});
  return state;
}

nlohmann::json FlushedFrame(TraceScope& scope,
                            const VS::Game::EncounterState& state,
                            bool player_observations = false) {
  VS::combat_lab::Trace trace(
      scope.parent, "combat-lab", {},
      {.frame_logging = true, .player_observations = player_observations});
  scope.run = trace.Directory();
  scope.events = scope.run / "events.jsonl";
  scope.log = scope.run / "session.log";
  VS::Core::LogTrace("combat.test", "retained buffered diagnostic");
  trace.Frame(42, {}, state);
  REQUIRE_FALSE(trace.Failed());
  std::ifstream stream(scope.events);
  std::string line;
  nlohmann::json frame;
  while (std::getline(stream, line)) {
    const auto record = nlohmann::json::parse(line);
    if (record.at("category") == "frame") frame = record;
  }
  REQUIRE_FALSE(frame.is_null());
  std::ifstream text_log(scope.log);
  const std::string text((std::istreambuf_iterator<char>(text_log)),
                         std::istreambuf_iterator<char>());
  CHECK(text.find("retained buffered diagnostic") != std::string::npos);
  return frame;
}
void CheckSceneCommand(const nlohmann::json& record, std::uint64_t command) {
  const auto& captured = record.at("data");
  CHECK(record.at("tick") == 73);
  CHECK(captured == nlohmann::json({{"schema", 3},
                                    {"command", command},
                                    {"event", 80},
                                    {"source", 2},
                                    {"thread", 3},
                                    {"region", "door_events"},
                                    {"index", 16},
                                    {"generation", 0x100000001ULL},
                                    {"opcode", 0x10},
                                    {"op", "init_dialog_box"},
                                    {"skip_state", 0},
                                    {"arguments",
                                     {{"box", 1},
                                      {"centring_box", 2},
                                      {"box_kind", 7},
                                      {"open_style", 3},
                                      {"alignment", 1},
                                      {"frame_style", 9},
                                      {"frame_part", 4},
                                      {"x", 50},
                                      {"y", 60},
                                      {"chars_per_line", 20},
                                      {"line_count", 3},
                                      {"speaker", -2},
                                      {"speaker_animation", 5}}}}));
}

void CheckSceneRecords(const TraceScope& scope, std::uint64_t command,
                       event::ScriptLocation target) {
  std::ifstream stream(scope.events);
  std::string line;
  std::vector<nlohmann::json> records;
  while (std::getline(stream, line)) {
    const auto record = nlohmann::json::parse(line);
    if (record.at("category") == "event.command" ||
        record.at("category") == "event.result" ||
        record.at("category") == "state.flag_write") {
      records.push_back(record);
    }
  }
  REQUIRE(records.size() == 4);
  CheckSceneCommand(records[0], command);
  CHECK(records[1].at("data") ==
        nlohmann::json(
            {{"flag", 180}, {"before", 7}, {"after", 9}, {"changed", true}}));
  CHECK(records[2].at("data").at("changed") == false);
  CHECK(records[3].at("data") ==
        nlohmann::json({{"schema", 3},
                        {"command", command},
                        {"flow", "jump_to"},
                        {"target",
                         {{"region", "subroutine"},
                          {"index", target.index},
                          {"generation", target.generation}}}}));
  std::ifstream text_stream(scope.log);
  const std::string text((std::istreambuf_iterator<char>(text_stream)), {});
  CHECK(text.find("event-command") != std::string::npos);
  CHECK(text.find(R"("speaker":-2)") != std::string::npos);
}

void CheckItemAttributes(const nlohmann::json& snapshot) {
  CHECK(snapshot.at("strength") == 90);
  CHECK(snapshot.at("total_strength") == 100);
  CHECK(snapshot.at("intelligence") == 105);
  CHECK(snapshot.at("total_intelligence") == 105);
  CHECK(snapshot.at("agility") == 99);
  CHECK(snapshot.at("total_agility") == 99);
  CHECK(snapshot.at("walk_speed") == 300);
  CHECK(snapshot.at("run_speed") == 400);
}

nlohmann::json DescribeScript(const VS::combat_lab::EncounterScript& script) {
  return {{"name", script.name},
          {"scenario", script.scenario.filename().string()},
          {"setup", VS::combat_lab::EncodeSetup(script.setup)},
          {"frames", script.frames},
          {"press_count", script.presses.size()}};
}

bool CompleteScriptLog(const std::filesystem::path& path, std::size_t number) {
  std::ifstream stream(path);
  if (!stream) throw std::runtime_error("script trace is missing");
  std::string line;
  bool frame = false;
  bool ended = false;
  bool first = true;
  std::int64_t previous_elapsed = 0;
  while (std::getline(stream, line)) {
    const auto record = nlohmann::json::parse(line);
    const auto elapsed = record.at("elapsed_us").get<std::int64_t>();
    if (record.at("script") != number || elapsed < previous_elapsed ||
        (first && record.at("category") != "session.begin")) {
      return false;
    }
    first = false;
    previous_elapsed = elapsed;
    if (record.at("category") == "frame") {
      if (record.at("script_tick") != 2) return false;
      frame = true;
    }
    ended = record.at("category") == "session.end";
  }
  return frame && ended;
}

std::vector<nlohmann::json> ReadTraceRecords(
    const std::filesystem::path& path) {
  std::ifstream input(path);
  if (!input) throw std::runtime_error("trace records are missing");
  std::vector<nlohmann::json> records;
  std::string line;
  while (std::getline(input, line)) {
    records.push_back(nlohmann::json::parse(line));
  }
  return records;
}

std::size_t CountCategory(const std::vector<nlohmann::json>& records,
                          std::string_view category) {
  return static_cast<std::size_t>(
      std::ranges::count_if(records, [category](const nlohmann::json& record) {
        return record.at("category").get_ref<const std::string&>() == category;
      }));
}

void CheckVerificationScriptRecords(const std::filesystem::path& run,
                                    const std::filesystem::path& script_path) {
  const auto root = ReadTraceRecords(run);
  const auto script = ReadTraceRecords(script_path / "events.jsonl");
  CHECK(CountCategory(root, "frame") == 0);
  CHECK(CountCategory(script, "frame") == 1);
  CHECK(CountCategory(script, "event.command") == 1);
  CHECK(CountCategory(script, "event.result") == 1);
  CHECK(CountCategory(script, "state.flag_write") == 1);
  CHECK(CountCategory(script, "engine") == 1);
  CHECK(CompleteScriptLog(script_path / "events.jsonl", 1));
  const auto command = std::ranges::find_if(script, [](const auto& record) {
    return record.at("category") == "event.command";
  });
  REQUIRE(command != script.end());
  CHECK(command->at("data").at("arguments") ==
        nlohmann::json({{"box", 1}, {"text", 2}, {"no_wait", 1}}));
}
}  // namespace

TEST_CASE("Ordinary diagnostics retain messages without frame snapshots",
          "[diagnostics][trace][frame-logging]") {
  TraceScope scope;
  VS::Game::GameplayTrace trace(scope.parent);
  scope.run = trace.Directory();
  scope.events = scope.run / "events.jsonl";
  scope.log = scope.run / "session.log";
  VS::Core::LogDebug("combat.test", "action retained without frame logging");
  trace.Frame(42, {}, SampleState());
  trace.Flush();
  const auto records = ReadTraceRecords(scope.events);
  CHECK_FALSE(trace.FramesEnabled());
  CHECK_FALSE(trace.Failed());
  CHECK(CountCategory(records, "frame") == 0);
  CHECK(CountCategory(records, "engine") == 1);
  CHECK(records.back().at("data").at("message") ==
        "action retained without frame logging");
  std::ifstream input(scope.log);
  const std::string text((std::istreambuf_iterator<char>(input)), {});
  CHECK(text.find("action retained without frame logging") !=
        std::string::npos);
}

TEST_CASE("Frame opt-ins and diagnostic workflows retain snapshots",
          "[diagnostics][trace][frame-logging]") {
  for (const auto* flag :
       {"--trace-frames", "--verification-log", "--player-observations",
        "--sequence", "--door-transitions", "--trace-effect-paths"}) {
    CAPTURE(flag);
    const std::array arguments{"host", flag};
    TraceScope scope;
    VS::Game::GameplayTrace trace(
        scope.parent, "combat-lab", {},
        VS::Game::ChooseTraceOptions(static_cast<int>(arguments.size()),
                                     arguments.data()));
    scope.run = trace.Directory();
    scope.events = scope.run / "events.jsonl";
    scope.log = scope.run / "session.log";
    trace.Frame(42, {}, {});
    CHECK(trace.FramesEnabled());
    CHECK_FALSE(trace.Failed());
    const auto records = ReadTraceRecords(scope.events);
    CHECK(CountCategory(records, "frame") == 1);
    CHECK(records.front().at("data").at("frame_logging") == true);
  }
}

TEST_CASE("A tick budget and scripted input do not enable frame logging",
          "[diagnostics][trace][frame-logging]") {
  const std::array arguments{"host", "--scripted", "--frames", "600"};
  TraceScope scope;
  VS::Game::GameplayTrace trace(
      scope.parent, "desktop", {},
      VS::Game::ChooseTraceOptions(static_cast<int>(arguments.size()),
                                   arguments.data()));
  scope.run = trace.Directory();
  scope.events = scope.run / "events.jsonl";
  scope.log = scope.run / "session.log";
  trace.Frame(42, {}, SampleState());
  trace.Flush();
  const auto records = ReadTraceRecords(scope.events);
  CHECK(CountCategory(records, "frame") == 0);
  CHECK(records.front().at("data").at("frame_logging") == false);
}

TEST_CASE(
    "Verification logs retain source evidence without duplicate run frames",
    "[diagnostics][trace][verification-log]") {
  TraceScope scope;
  std::filesystem::path script_path;
  {
    VS::Game::GameplayTrace trace(scope.parent, "combat-lab", {},
                                  {.verification_log = true});
    scope.run = trace.Directory();
    scope.events = scope.run / "events.jsonl";
    scope.log = scope.run / "session.log";
    script_path = trace.BeginScript(1, 10);
    scope.directories.push_back(script_path);
    scope.files.push_back(script_path / "events.jsonl");
    const event::ScriptInstruction instruction{
        .command = VS::test_support::CommandFromBytes({0x11, 1, 2, 3}),
        .location = {event::ScriptRegion::kEventScript, 0, 1}};
    const auto command =
        VS::Game::RecordSceneCommand(80, event::EventSource::kEventFile,
                                     instruction, event::CutsceneSkip::kNone);
    VS::Game::RecordSceneResult(
        command, event::ScriptFlow::Of(event::ScriptFlowKind::kFinish));
    VS::Game::RecordScriptFlagWrite(180, 0, 1);
    VS::Core::LogTrace("rng", "unneeded per-draw trace");
    VS::Core::LogDebug("event-step", "duplicate instruction text");
    VS::Core::LogDebug("content", "disc read: repeated source evidence");
    trace.Frame(12, {}, SampleState());
    trace.EndScript(13, {{"status", "test"}});
    CHECK_FALSE(trace.Failed());
  }
  CheckVerificationScriptRecords(scope.events, script_path);
}

namespace {
void CheckPlayerFramePayload(const nlohmann::json& frame, bool shared) {
  if (shared) {
    CHECK(frame.at("data").at("player_schema") == 2);
    CHECK(frame.at("data").contains("navigation"));
    CHECK_FALSE(frame.contains("shared_record_sequence"));
  } else {
    CHECK_FALSE(frame.at("data").contains("player_schema"));
    CHECK_FALSE(frame.at("data").contains("navigation"));
    CHECK(frame.at("shared_record_sequence") == frame.at("sequence"));
  }
}

void CheckPlayerFrameStorage(const std::filesystem::path& path, bool shared) {
  const auto records = ReadTraceRecords(path);
  CHECK(CountCategory(records, "frame") == 1);
  CHECK(CountCategory(records, "engine") == 2);
  const auto frame = std::ranges::find_if(records, [](const auto& record) {
    return record.at("category") == "frame";
  });
  REQUIRE(frame != records.end());
  CHECK(frame->at("data").at("actors").empty());
  CHECK(frame->at("data").at("scene").at("proof") == "source");
  CheckPlayerFramePayload(*frame, shared);
}
}  // namespace

TEST_CASE("Verification logs preserve player root frames and all error gates",
          "[player][diagnostics][trace][verification-log]") {
  TraceScope scope;
  std::filesystem::path script_path;
  {
    VS::Game::GameplayTrace trace(
        scope.parent, "combat-lab", {},
        {.player_observations = true, .verification_log = true});
    scope.run = trace.Directory();
    scope.events = scope.run / "events.jsonl";
    scope.log = scope.run / "session.log";
    script_path = trace.BeginScript(1, 10);
    scope.directories.push_back(script_path);
    scope.files.push_back(script_path / "events.jsonl");
    VS::Core::LogWarn("audio", "retained verification warning");
    VS::Core::LogError("audio", "retained verification error");
    trace.Frame(12, {}, {}, {{"available", true}, {"proof", "source"}});
    trace.EndScript(13, {{"status", "test"}});
    CHECK(trace.Errors() == 1);
    CHECK_FALSE(trace.Failed());
  }
  CheckPlayerFrameStorage(scope.events, true);
  CheckPlayerFrameStorage(script_path / "events.jsonl", false);
}

TEST_CASE("Verification logs retain native boot transition receipts",
          "[diagnostics][trace][verification-log][boot-transition]") {
  TraceScope scope;
  std::filesystem::path script_path;
  {
    VS::Game::GameplayTrace trace(scope.parent, "combat-lab", {},
                                  {.verification_log = true});
    scope.run = trace.Directory();
    scope.events = scope.run / "events.jsonl";
    scope.log = scope.run / "session.log";
    script_path = trace.BeginScript(1, 10);
    scope.directories.push_back(script_path);
    scope.files.push_back(script_path / "events.jsonl");
    VS::Core::LogDebug("boot", "native session transition: title");
    trace.EndScript(13, {{"status", "test"}});
  }
  const auto records = ReadTraceRecords(script_path / "events.jsonl");
  const auto transition = std::ranges::find_if(records, [](const auto& record) {
    return record.at("category") == "engine" &&
           record.at("data").at("channel") == "boot";
  });
  REQUIRE(transition != records.end());
  CHECK(transition->at("data").at("message") ==
        "native session transition: title");
  CHECK(CountCategory(ReadTraceRecords(scope.events), "engine") == 0);
}

TEST_CASE(
    "Shared scene diagnostics snapshot complete operands and native results",
    "[scenes][diagnostics][trace]") {
  for (const auto* host : {"combat-lab", "desktop"}) {
    TraceScope scope;
    event::ScriptInstruction instruction{
        .command = {.opcode = 0x10,
                    .arguments = {1, 2, 7, 3, 1, 9, 4, 50, 60, 20, 3, -2, 5}},
        .location = {event::ScriptRegion::kDoorEvents, 16, 0x100000001ULL},
        .thread = 3};
    std::uint64_t command = 0;
    constexpr event::ScriptLocation kTarget{event::ScriptRegion::kSubroutine,
                                            72, 0x100000002ULL};
    {
      VS::Game::GameplayTrace trace(scope.parent, host);
      scope.run = trace.Directory();
      scope.events = scope.run / "events.jsonl";
      scope.log = scope.run / "session.log";
      VS::Core::SetLogTick(73);
      command =
          VS::Game::RecordSceneCommand(80, event::EventSource::kDoorScript,
                                       instruction, event::CutsceneSkip::kNone);
      CHECK(command != 0);
      instruction.command.arguments.fill(0);
      VS::Game::RecordScriptFlagWrite(180, 7, 9);
      VS::Game::RecordScriptFlagWrite(180, 9, 9);
      VS::Game::RecordSceneResult(command, event::ScriptFlow::JumpTo(kTarget));
      trace.Flush();
      CHECK(trace.Errors() == 0);
      CHECK_FALSE(trace.Failed());
      VS::Core::SetLogTick(0);
    }
    CheckSceneRecords(scope, command, kTarget);
  }
}

TEST_CASE(
    "Disabled scene diagnostics neither inspect operands nor alter native "
    "flags",
    "[scenes][diagnostics][trace]") {
  TraceScope scope;
  const auto saved_flag = VS::State::LiveScriptFlag(180);
  {
    VS::Game::GameplayTrace trace(scope.parent);
    scope.run = trace.Directory();
    scope.events = scope.run / "events.jsonl";
    scope.log = scope.run / "session.log";
    VS::Core::SetLogLevel(VS::Core::LogLevel::Info);
    CHECK(VS::Game::RecordSceneCommand(80, event::EventSource::kDoorScript, {},
                                       event::CutsceneSkip::kNone) == 0);
    VS::Game::RecordSceneResult(
        0, event::ScriptFlow::Of(event::ScriptFlowKind::kStop));
    VS::State::SetLiveScriptFlag(180, 17);
    CHECK(VS::State::LiveScriptFlag(180) == 17);
    VS::State::SetLiveScriptFlag(180, saved_flag);
    CHECK(trace.Errors() == 0);
    CHECK_FALSE(trace.Failed());
  }
  std::ifstream stream(scope.events);
  std::string line;
  while (std::getline(stream, line)) {
    const auto category = nlohmann::json::parse(line).at("category");
    CHECK(category != "event.command");
    CHECK(category != "event.result");
    CHECK(category != "state.flag_write");
  }
}

TEST_CASE("Invalid scene diagnostic records report explicit failures",
          "[scenes][diagnostics][trace]") {
  TraceScope scope;
  VS::Game::GameplayTrace trace(scope.parent);
  scope.run = trace.Directory();
  scope.events = scope.run / "events.jsonl";
  scope.log = scope.run / "session.log";
  CHECK_FALSE(trace.Failed());
  VS::Core::LogWrite(VS::Core::LogLevel::Debug, "event-command", "not-json");
  CHECK(trace.Failed());
}

TEST_CASE("Combat Lab trace flushes read-only targeting state",
          "[combat][encounter][trace]") {
  TraceScope scope;
  const auto state = SampleState();
  const auto frame = FlushedFrame(scope, state);
  CHECK(frame.at("tick") == 42);
  const auto& data = frame.at("data");
  CHECK(data.at("rewards_available") == false);
  const auto& snapshot = data.at("actors").at(0);
  CHECK(snapshot.at("spawn_index") == 3);
  CHECK(snapshot.at("defeated") == true);
  CHECK(snapshot.at("ai").at("target") == 0);
  CHECK(snapshot.at("ai").at("candidates") == 2);
  CHECK(snapshot.at("ai").at("engagement_frames") == 32);
  CHECK(snapshot.at("ai").at("destination") == nlohmann::json::array({4, 9}));
  CHECK(state.actors.front().ai_target == 0);
}

TEST_CASE(
    "Combat Lab trace distinguishes pending drops from inventory delivery",
    "[combat][encounter][trace]") {
  TraceScope scope;
  const auto state = SampleState();
  const auto frame = FlushedFrame(scope, state);
  const auto& data = frame.at("data");
  CHECK(data.at("rewards_available") == false);
  const auto& loot = data.at("pending_loot").at(0);
  CHECK(loot.at("source_actor") == 2);
  CHECK(loot.at("items").at(0).at("id") == 323);
  CHECK(loot.at("items").at(0).at("count") == 2);
  CHECK(loot.at("items").at(1).at("slot") == 2);
  CHECK(data.at("items").empty());
  CHECK(state.pending_loot.front().items.front().count == 2);
}

TEST_CASE("Combat Lab traces retain native item identities without aliases",
          "[combat][encounter][trace][native-item-identity]") {
  TraceScope scope;
  auto state = SampleState();
  state.items = {{0, 323, 2}, {1, 0, 5, "consumable.practice"}};
  state.pending_loot.front().items.push_back(state.items.back());
  const auto frame = FlushedFrame(scope, state);
  const auto& data = frame.at("data");
  CHECK(data.at("items").at(0) ==
        nlohmann::json{{"slot", 0}, {"id", 323}, {"count", 2}});
  CHECK(data.at("items").at(1) ==
        nlohmann::json{{"slot", 1},
                       {"id", 0},
                       {"count", 5},
                       {"definition", "consumable.practice"}});
  CHECK(data.at("pending_loot").at(0).at("items").back() ==
        data.at("items").at(1));
  CHECK(state.items.back().definition == "consumable.practice");
}

TEST_CASE(
    "Combat Lab actor traces distinguish native equipment from empty parts",
    "[combat][encounter][trace][native-equipment-identity]") {
  TraceScope scope;
  auto state = SampleState();
  auto native = state.actors.front();
  native.slot = 3;
  native.weapon_blade_definition = "blade.practice-knife";
  native.weapon_grip_definition = "grip.practice-hilt";
  state.actors.push_back(native);
  const auto frame = FlushedFrame(scope, state);
  const auto& actors = frame.at("data").at("actors");
  CHECK_FALSE(actors.at(0).contains("weapon_blade_definition"));
  CHECK_FALSE(actors.at(0).contains("weapon_grip_definition"));
  CHECK(actors.at(1).at("weapon_blade_definition") == "blade.practice-knife");
  CHECK(actors.at(1).at("weapon_grip_definition") == "grip.practice-hilt");
  CHECK(state.actors.back().weapon_blade_definition == "blade.practice-knife");
}

TEST_CASE("Combat Lab trace preserves read-only game-over and render state",
          "[combat][encounter][trace]") {
  TraceScope scope;
  auto state = SampleState();
  state.game_over = true;
  state.field_rendering_enabled = false;
  state.menu_state = 7;
  state.menu_highlighted_row = 3;
  state.frame_buffer = 1;
  const auto frame = FlushedFrame(scope, state);
  const auto& data = frame.at("data");
  CHECK(data.at("game_over") == true);
  CHECK(data.at("field_rendering_enabled") == false);
  CHECK(data.at("menu_state") == 7);
  CHECK(data.at("menu_highlighted_row") == 3);
  CHECK(data.at("frame_buffer") == 1);
  CHECK(state.game_over);
  CHECK(state.menu_state == 7);
}

TEST_CASE("Combat Lab trace records floor trigger visibility",
          "[combat][encounter][trace][items]") {
  TraceScope scope;
  auto state = SampleState();
  state.floor_triggers.push_back({3, 5, 8, 1, 128});
  const auto data = FlushedFrame(scope, state).at("data");
  const auto trigger = data.at("floor_triggers").at(0);
  CHECK(trigger.at("kind") == 3);
  CHECK(trigger.at("tile_x") == 5);
  CHECK(trigger.at("tile_z") == 8);
  CHECK(trigger.at("activation") == 1);
  CHECK(trigger.at("marker_fade") == 128);
  CHECK(state.floor_triggers.front().marker_fade == 128);
}

namespace {
void CheckAreaVolume(const nlohmann::json& volume) {
  CHECK(volume.at("kind") == 1);
  CHECK(volume.at("half_x") == 192);
  CHECK(volume.at("half_z") == 160);
  CHECK(volume.at("angle") == 1024);
  CHECK(volume.at("position") == nlohmann::json::array({512, -128, 768}));
}

void CheckTargetPreview(const nlohmann::json& target) {
  CHECK(target.at("actor") == 2);
  CHECK(target.at("limb") == -1);
  CHECK(target.at("position") == nlohmann::json::array({640, -144, 800}));
}
}  // namespace

TEST_CASE("Combat Lab trace preserves area targeting coordinates",
          "[combat][encounter][trace][items]") {
  TraceScope scope;
  auto state = SampleState();
  state.action_phase = 2;
  state.area_center = {512, -128, 768};
  state.area_positioning = true;
  state.area_volumes.push_back({1, 192, 160, 1024, {512, -128, 768}});
  state.target_previews.push_back({2, -1, {640, -144, 800}});
  const auto data = FlushedFrame(scope, state).at("data");
  CHECK(data.at("area_center") == nlohmann::json::array({512, -128, 768}));
  CHECK(data.at("area_positioning") == true);
  CheckAreaVolume(data.at("area_volumes").at(0));
  CheckTargetPreview(data.at("target_previews").at(0));
  CHECK(state.target_previews.front().position[1] == -144);
}

TEST_CASE("Combat Lab trace records item effect observables",
          "[combat][encounter][trace][items]") {
  TraceScope scope;
  auto state = SampleState();
  auto& actor = state.actors.front();
  actor.max_hp = 251;
  actor.max_mp = 101;
  actor.strength = 90;
  actor.total_strength = 100;
  actor.intelligence = actor.total_intelligence = 105;
  actor.agility = actor.total_agility = 99;
  actor.walk_speed = 300;
  actor.run_speed = 400;
  actor.statuses = 0x4000;
  actor.status_timers[5] = 30;
  state.learned_actions = {"action.native-only", "action.stock"};
  const auto data = FlushedFrame(scope, state).at("data");
  const auto snapshot = data.at("actors").at(0);
  CHECK(snapshot.at("max_hp") == 251);
  CHECK(snapshot.at("max_mp") == 101);
  CheckItemAttributes(snapshot);
  CHECK(snapshot.at("statuses") == 0x4000);
  CHECK(snapshot.at("status_timers").at(5) == 30);
  CHECK(data.at("learned_actions") ==
        nlohmann::json::array({"action.native-only", "action.stock"}));
}

TEST_CASE("Combat Lab scripts retain relative controller inputs",
          "[combat][encounter][sequence]") {
  const auto presses = VS::combat_lab::DecodePresses("2:Circle,7:Up+Cross");
  REQUIRE(presses.size() == 2);
  CHECK(presses[0].tick == 2);
  CHECK(presses[0].buttons == VS::Input::Circle);
  CHECK(presses[1].tick == 7);
  CHECK(presses[1].buttons == (VS::Input::Up | VS::Input::Cross));
  CHECK(VS::combat_lab::DecodePresses("").empty());
  for (const auto* invalid :
       {"-1:Circle", "1:Unknown", "1:Circle+Unknown", "1:Circle+", "1:Circle,",
        ":Circle", "3", "18446744073709551616:Cross"}) {
    CHECK_THROWS(VS::combat_lab::DecodePresses(invalid));
  }
}

TEST_CASE("Combat Lab sequences resolve presets beside their manifest",
          "[combat][encounter][sequence]") {
  TraceScope scope;
  VS::Game::EncounterSetup setup;
  setup.zone = 9;
  setup.room = 2;
  setup.seed = 17;
  const auto first =
      scope.Write("first.json", VS::combat_lab::EncodeSetup(setup));
  scope.Write("second.json", VS::combat_lab::EncodeSetup(setup));
  const auto path = scope.Write(
      "sequence.json", {{"version", 1},
                        {"scripts",
                         {{{"name", "first pass"},
                           {"scenario", "first.json"},
                           {"frames", 60},
                           {"press", "2:Circle,7:Up+Cross"}},
                          {{"scenario", "second.json"}, {"frames", 1}}}}});
  const auto scripts = VS::combat_lab::ReadScriptSequence(path);
  REQUIRE(scripts.size() == 2);
  CHECK(scripts[0].scenario == first);
  CHECK((DescribeScript(scripts[0]) ==
         nlohmann::json{{"name", "first pass"},
                        {"scenario", "first.json"},
                        {"setup", VS::combat_lab::EncodeSetup(setup)},
                        {"frames", 60},
                        {"press_count", 2}}));
  CHECK((DescribeScript(scripts[1]) ==
         nlohmann::json{{"name", "second"},
                        {"scenario", "second.json"},
                        {"setup", VS::combat_lab::EncodeSetup(setup)},
                        {"frames", 1},
                        {"press_count", 0}}));
}

TEST_CASE("Combat Lab sequences reject malformed or unfinished script inputs",
          "[combat][encounter][sequence]") {
  TraceScope scope;
  scope.Write("room.json", VS::combat_lab::EncodeSetup({}));
  const nlohmann::json good{{"scenario", "room.json"}, {"frames", 60}};
  auto invalid_entries = nlohmann::json::array();
  for (const auto& frames : nlohmann::json::array({0, -1, 0.5, true, "60"})) {
    auto entry = good;
    entry["frames"] = frames;
    invalid_entries.push_back(entry);
  }
  for (const auto* press : {"60:Circle", "1:Unknown", "1:Circle+Unknown"}) {
    auto entry = good;
    entry["press"] = press;
    invalid_entries.push_back(entry);
  }
  invalid_entries.push_back({{"scenario", "missing.json"}, {"frames", 60}});
  invalid_entries.push_back(
      {{"scenario", "room.json"}, {"frames", 60}, {"typo", true}});
  for (const auto& entry : invalid_entries) {
    const auto path =
        scope.Write("invalid.json", {{"version", 1}, {"scripts", {entry}}});
    CHECK_THROWS(VS::combat_lab::ReadScriptSequence(path));
  }
  for (const auto& document : nlohmann::json::array(
           {{{"version", 2}, {"scripts", {good}}},
            {{"version", 1}, {"scripts", nlohmann::json::array()}},
            {{"scripts", {good}}}})) {
    const auto path = scope.Write("invalid.json", document);
    CHECK_THROWS(VS::combat_lab::ReadScriptSequence(path));
  }
}

TEST_CASE("Combat Lab scene interruptions must fall inside the frame budget",
          "[combat][encounter][sequence][scene-interrupt]") {
  TraceScope scope;
  VS::Game::EncounterSetup setup;
  setup.room_policy = VS::Game::EncounterRoomPolicy::kOriginalRoom;
  scope.Write("room.json", VS::combat_lab::EncodeSetup(setup));
  nlohmann::json scene{{"events", {0}},
                       {"event_source", 1},
                       {"return_zone", 0},
                       {"return_room", 0},
                       {"preconditions", "Production room entry"},
                       {"interrupt_tick", 59}};
  const auto write = [&] {
    return scope.Write(
        "interrupt.json",
        {{"version", 1},
         {"scripts",
          {{{"scenario", "room.json"}, {"frames", 60}, {"scene", scene}}}}});
  };
  const auto scripts = VS::combat_lab::ReadScriptSequence(write());
  REQUIRE(scripts.size() == 1);
  const auto& expectation = scripts[0].scene;
  CHECK((expectation.has_value() && expectation->interrupt_tick == 59U));
  scene["interrupt_tick"] = 60;
  CHECK_THROWS(VS::combat_lab::ReadScriptSequence(write()));
}

TEST_CASE(
    "Combat Lab sequence traces separate scripts and preserve error counts",
    "[combat][encounter][sequence][trace]") {
  TraceScope scope;
  {
    VS::combat_lab::Trace trace(scope.parent, "combat-lab", {},
                                {.frame_logging = true});
    scope.run = trace.Directory();
    scope.events = scope.run / "events.jsonl";
    scope.log = scope.run / "session.log";
    for (std::size_t number = 1; number <= 2; ++number) {
      const auto path = trace.BeginScript(number, number * 10);
      scope.directories.push_back(path);
      scope.files.push_back(path / "events.jsonl");
      trace.Frame(number * 10 + 2, {}, SampleState());
      if (number == 2) {
        VS::Core::LogError("combat.test", "intentional script error");
      }
      trace.EndScript(number * 10 + 3, {{"status", "test"}});
      CHECK(CompleteScriptLog(path / "events.jsonl", number));
    }
    CHECK(trace.Errors() == 1);
    CHECK_FALSE(trace.Failed());
  }
}

TEST_CASE(
    "Deferred device initialization preserves ordinary application defaults",
    "[platform][startup][combat-lab]") {
  CHECK(VS::Platform::WindowDesc{}.initialize_devices);
  VS::Platform::App app;
  const auto initialized = app.InitDevices();
  REQUIRE_FALSE(initialized);
  CHECK(initialized.error() == "initialize the application before its devices");
}

namespace {
void CheckMirroredLog(const std::filesystem::path& primary_path,
                      const std::filesystem::path& mirror_path) {
  std::ifstream primary(primary_path);
  std::ifstream compatibility(mirror_path);
  const std::string text((std::istreambuf_iterator<char>(primary)), {});
  const std::string copy((std::istreambuf_iterator<char>(compatibility)), {});
  CHECK(text == copy);
  CHECK(text.find("diagnostic opcode test") != std::string::npos);
}

void CheckDesktopFrame(const std::filesystem::path& path) {
  std::ifstream stream(path);
  std::string line;
  bool frame = false;
  while (std::getline(stream, line)) {
    const auto record = nlohmann::json::parse(line);
    if (record.at("category") != "frame") continue;
    frame = true;
    CHECK(record.at("data").at("actors").at(0).at("hp") == 0);
    CHECK(record.at("data").at("pending_loot").size() == 1);
    CHECK(record.at("data").at("scene").at("event").at("id") == 7);
  }
  CHECK(frame);
}
}  // namespace

TEST_CASE("Desktop diagnostics retain Lab frame data and a live text mirror",
          "[diagnostics][trace]") {
  TraceScope scope;
  const auto mirror = scope.parent / "vs-native.log";
  scope.files.push_back(mirror);
  {
    VS::Game::GameplayTrace trace(scope.parent, "desktop", mirror,
                                  {.frame_logging = true});
    scope.run = trace.Directory();
    scope.events = scope.run / "events.jsonl";
    scope.log = scope.run / "session.log";
    scope.files.push_back(scope.run / "manifest.json");
    VS::Game::WriteTraceManifest(scope.run, {{"detailed_logging", true}});
    VS::Core::LogDebug("event-step", "diagnostic opcode test");
    trace.Frame(42, {}, SampleState(),
                {{"available", true}, {"event", {{"id", 7}}}});
    REQUIRE_FALSE(trace.Failed());
    CheckMirroredLog(scope.log, mirror);
  }
  CheckDesktopFrame(scope.events);
}

TEST_CASE("Warning provenance is durable before any later trace boundary",
          "[diagnostics][trace][warning-persistence]") {
  TraceScope scope;
  const auto mirror = scope.parent / "vs-native.log";
  scope.files.push_back(mirror);
  {
    VS::Game::GameplayTrace trace(scope.parent, "desktop", mirror);
    scope.run = trace.Directory();
    scope.events = scope.run / "events.jsonl";
    scope.log = scope.run / "session.log";
    const auto script = trace.BeginScript(1, 0);
    scope.directories.push_back(script);
    scope.files.push_back(script / "events.jsonl");
    VS::Core::LogWarn("effects.texture",
                      "warning must survive an immediate crash");
    for (const auto& path :
         {scope.events, script / "events.jsonl", scope.log, mirror}) {
      CAPTURE(path.string());
      std::ifstream input(path);
      const std::string contents((std::istreambuf_iterator<char>(input)), {});
      CHECK(contents.find("warning must survive an immediate crash") !=
            std::string::npos);
    }
    CHECK(trace.Errors() == 0);
    CHECK_FALSE(trace.Failed());
  }
}

TEST_CASE("Detailed runs preserve previous evidence and report invalid output",
          "[diagnostics][trace]") {
  TraceScope scope;
  std::filesystem::path first;
  {
    VS::Game::GameplayTrace trace(scope.parent, "desktop");
    first = trace.Directory();
    scope.directories.push_back(first);
    scope.files.push_back(first / "events.jsonl");
    scope.files.push_back(first / "session.log");
    trace.Event("test.first", {{"retained", true}});
  }
  {
    VS::Game::GameplayTrace trace(scope.parent, "desktop");
    scope.run = trace.Directory();
    scope.events = scope.run / "events.jsonl";
    scope.log = scope.run / "session.log";
    CHECK(scope.run != first);
    trace.Event("invalid", {{"text", std::string(1, static_cast<char>(0xFF))}});
    CHECK(trace.Failed());
    CHECK_THROWS(VS::Game::WriteTraceManifest(scope.run / "missing-directory",
                                              {{"test", true}}));
  }
  std::ifstream saved(first / "events.jsonl");
  const std::string retained((std::istreambuf_iterator<char>(saved)), {});
  CHECK(retained.find("test.first") != std::string::npos);
}

namespace {
struct GameplayInspectionFixture {
  VS::test_support::BattleCatalogRoot catalogs;
  VS::test_support::LiveInventoryScope inventory_scope;
  bool saved_gameplay = VS::Boot::LiveSessionState().gameplay_active;
  decltype(VS::Field::controlMode) saved_control = VS::Field::controlMode;
  VS::Field::SphericalCamera saved_camera = VS::Field::sphericalCamera;
  decltype(VS::Battle::actionState) saved_action = VS::Battle::actionState;
  decltype(VS::Items::lootListHead) saved_loot = VS::Items::lootListHead;
  std::span<VS::Menu::Framework::MenuRow> saved_menu_items =
      VS::Menu::Framework::SessionWorkspace().rows;
  VS::Menu::Framework::TrackedItems saved_text =
      VS::Menu::Framework::SessionItemRows();
  std::vector<VS::Menu::Framework::ListTextIds> saved_labels = std::exchange(
      VS::Menu::Framework::SessionState().main_menu.list_text, {});
  menu_session_tests::SavedMenuControl saved_menu;
  decltype(VS::Event::isMenuTransitionActive) saved_event_menu =
      VS::Event::isMenuTransitionActive;
  decltype(VS::State::stateFlags.menu_f_submenu) saved_results_kind =
      VS::State::stateFlags.menu_f_submenu;
  decltype(VS::Menu::Framework::State::submenu_states) saved_submenus =
      VS::Menu::Framework::SessionState().submenu_states;
  unsigned saved_random = VS::Core::BiosRand().State();
  decltype(VS::Battle::actors) saved_actors = VS::Battle::actors;
  decltype(VS::Actors::actorRecords) saved_models = VS::Actors::actorRecords;
  decltype(std::to_array(VS::Event::isTextBoxAwaitingClose)) saved_waits =
      std::to_array(VS::Event::isTextBoxAwaitingClose);
  VS::Actors::ActorRecord model{};

  GameplayInspectionFixture() {
    VS::Boot::ResetGameplayInspection();
    VS::Boot::LiveSessionState().gameplay_active = true;
    VS::Field::controlMode = 1;
    VS::Battle::actionState = nullptr;
    VS::Items::lootListHead = nullptr;
    VS::Menu::Framework::SessionWorkspace().rows = {};
    VS::Menu::Framework::SessionItemRows() = {};
    VS::Menu::Framework::SessionState().control.current_menu =
        VS::Menu::Framework::kMenuClosed;
    VS::Event::isMenuTransitionActive = 0;
    std::fill_n(VS::Battle::actors.begin(), saved_actors.size(), nullptr);
    std::fill_n(VS::Actors::actorRecords.begin(), saved_models.size(), nullptr);
    model.model_id = 58;
    model.pose.frame = 7;
    model.animation_length = 91;
    VS::Actors::actorRecords[2] = &model;
    std::fill_n(VS::Event::isTextBoxAwaitingClose, saved_waits.size(), 1);
    for (std::size_t box = 0; box < 8; ++box) {
      VS::Event::isTextBoxAwaitingClose[box] =
          static_cast<std::uint8_t>(box % 2);
    }
  }

  ~GameplayInspectionFixture() {
    VS::Boot::ResetGameplayInspection();
    VS::Boot::LiveSessionState().gameplay_active = saved_gameplay;
    VS::Field::controlMode = saved_control;
    VS::Field::sphericalCamera = saved_camera;
    VS::Battle::actionState = saved_action;
    VS::Items::lootListHead = saved_loot;
    VS::Menu::Framework::SessionWorkspace().rows = saved_menu_items;
    VS::Menu::Framework::SessionItemRows() = saved_text;
    VS::Menu::Framework::SessionState().main_menu.list_text =
        std::move(saved_labels);
    VS::Event::isMenuTransitionActive = saved_event_menu;
    VS::State::stateFlags.menu_f_submenu = saved_results_kind;
    VS::Menu::Framework::SessionState().submenu_states = saved_submenus;
    VS::Menu::Framework::DestroyLiveMenuScreens();
    VS::Core::SeedBiosRand(saved_random);
    std::copy(saved_actors.begin(), saved_actors.end(),
              VS::Battle::actors.begin());
    std::copy(saved_models.begin(), saved_models.end(),
              VS::Actors::actorRecords.begin());
    std::copy(saved_waits.begin(), saved_waits.end(),
              VS::Event::isTextBoxAwaitingClose);
  }
};

void CheckRouletteSample(const VS::Game::EncounterRouletteState& reel) {
  CHECK(reel.entry_phase == 2);
  CHECK(reel.screen_state == 1);
  CHECK(reel.timer == 490);
  CHECK(reel.animation == 35);
  CHECK(reel.reel == 2);
  CHECK(reel.selection == 248);
  CHECK(reel.bios_state == 0xFEEDC0DEu);
}

void CheckEventScene(const nlohmann::json& event) {
  const auto& waits = event.at("dialogue_waits");
  REQUIRE(waits.size() == 8);
  for (std::size_t box = 0; box < waits.size(); ++box) {
    CHECK(waits.at(box) == (box % 2 != 0));
  }
  const auto& threads = event.at("threads");
  REQUIRE(threads.size() == 4);
  for (std::size_t index = 0; index < threads.size(); ++index) {
    CHECK(threads.at(index).at("thread") == index);
    CHECK(threads.at(index).contains("wait_frames"));
    CHECK(threads.at(index).contains("dialogue_wait"));
  }
}

void CheckReadyScene(const VS::Game::EncounterState& state,
                     const VS::Actors::ActorRecord& model) {
  REQUIRE(state.ready);
  CHECK_FALSE(VS::Game::InspectEncounter().ready);
  const auto scene = VS::Game::InspectGameplayScene(state);
  REQUIRE(scene.at("models").size() == 1);
  CHECK(scene.at("models").at(0).at("model") == 58);
  CHECK(scene.at("models").at(0).at("frame") == 7);
  const auto& camera = scene.at("camera");
  CHECK(camera.at("view_rotation").size() == 3);
  CHECK(camera.at("view_rotation").at(0).size() == 3);
  CHECK(camera.at("view_translation").size() == 3);
  CheckEventScene(scene.at("event"));
  CHECK(model.pose.frame == 7);
}

event::ScriptLocation LiveCursor(event::ScriptRegion region,
                                 std::uint32_t index) {
  const auto source = event::LeaseLiveScriptSource(region);
  if (!source.has_value()) {
    throw std::runtime_error("the script region has no mounted source");
  }
  const auto location = source->At(index);
  if (!location.has_value()) {
    throw std::out_of_range("the cursor is outside its script source");
  }
  return *location;
}

void CheckThreadCursor(const nlohmann::json& thread, std::string_view region,
                       event::ScriptLocation location, bool mounted) {
  const auto& cursor = thread.at("cursor");
  CHECK(cursor.at("region").get<std::string>() == region);
  CHECK(cursor.at("index") == location.index);
  CHECK(cursor.at("generation") == location.generation);
  CHECK(cursor.at("mounted") == mounted);
  CHECK_FALSE(thread.contains("pc"));
  CHECK_FALSE(thread.contains("script_base_delta"));
}
}  // namespace

TEST_CASE("Normal-game inspection observes scene models only in a ready field",
          "[diagnostics][inspection]") {
  GameplayInspectionFixture fixture;
  CHECK_FALSE(VS::Game::InspectGameplay().ready);
  VS::Boot::EncounterPollStop();
  CheckReadyScene(VS::Game::InspectGameplay(), fixture.model);
  VS::Boot::ResetGameplayInspection();
  const auto loading = VS::Game::InspectGameplay();
  CHECK_FALSE(loading.ready);
  CHECK_FALSE(VS::Game::InspectGameplayScene(loading).contains("models"));
  VS::Boot::LiveSessionState().gameplay_active = false;
  VS::Boot::EncounterPollStop();
  CHECK_FALSE(VS::Game::InspectGameplay().ready);
}

TEST_CASE("Camera diagnostics name turn state target yaw and turn speed",
          "[diagnostics][inspection]") {
  GameplayInspectionFixture fixture;
  VS::Boot::EncounterPollStop();
  VS::Field::sphericalCamera.motion = {VS::Field::kTurningLeft, 1234, 31,
                                       VS::Field::kFarZoom};
  const auto scene =
      VS::Game::InspectGameplayScene(VS::Game::InspectGameplay());
  const auto& camera = scene.at("camera");
  CHECK(camera.at("turn") == VS::Field::kTurningLeft);
  CHECK(camera.at("target_yaw") == 1234);
  CHECK(camera.at("turn_speed") == 31);
  CHECK_FALSE(camera.contains("delta_yaw"));
  CHECK_FALSE(camera.contains("delta_pitch"));
  CHECK_FALSE(camera.contains("delta_distance"));
  CHECK(VS::Field::sphericalCamera.motion.target_yaw == 1234);
}

TEST_CASE("Event threads observe each cursor in its own script source",
          "[diagnostics][inspection][issue-59]") {
  GameplayInspectionFixture fixture;
  VS::test_support::LiveScriptRuntimeScope runtime;
  VS::Boot::EncounterPollStop();
  const auto stale = VS::test_support::MountLiveEventScript(
      std::vector<event::ScriptCommand>(8));
  static_cast<void>(VS::test_support::MountLiveEventScript(
      std::vector<event::ScriptCommand>(32)));
  REQUIRE(event::MountLiveScriptSource(
      event::ScriptRegion::kSubroutine,
      VS::test_support::ProgramOf(std::vector<event::ScriptCommand>(64))));
  const auto in_subroutine = LiveCursor(event::ScriptRegion::kSubroutine, 40);
  const auto in_script = LiveCursor(event::ScriptRegion::kEventScript, 12);
  event::LiveScriptVm().SetThreadCursor(0, in_subroutine);
  event::LiveScriptVm().SetThreadCursor(1, in_script);
  event::LiveScriptVm().SetThreadCursor(2, stale);

  const auto scene =
      VS::Game::InspectGameplayScene(VS::Game::InspectGameplay());
  const auto& observed = scene.at("event");
  CHECK_FALSE(observed.contains("script_buffer"));
  const auto& threads = observed.at("threads");
  REQUIRE(threads.size() == 4);
  CheckThreadCursor(threads.at(0), "subroutine", in_subroutine, true);
  CheckThreadCursor(threads.at(1), "event_script", in_script, true);
  CheckThreadCursor(threads.at(2), "event_script", stale, false);
  CHECK(threads.at(3).at("cursor").is_null());
  CHECK(in_subroutine.generation != in_script.generation);
  CHECK(stale.generation != in_script.generation);
}

TEST_CASE("Detailed log initialization rejects an unwritable mirror path",
          "[diagnostics][trace]") {
  TraceScope scope;
  const auto blocked = scope.Write("regular-file", {{"not", "a directory"}});
  CHECK_THROWS(VS::Game::GameplayTrace(scope.parent, "desktop",
                                       blocked / "vs-native.log"));
  for (const auto& entry : std::filesystem::directory_iterator(scope.parent)) {
    if (!entry.is_directory()) continue;
    scope.run = entry.path();
    scope.events = scope.run / "events.jsonl";
    scope.log = scope.run / "session.log";
  }
  CHECK_FALSE(scope.run.empty());
}

TEST_CASE("A cached ready snapshot cannot inspect a released gameplay scene",
          "[diagnostics][inspection]") {
  GameplayInspectionFixture fixture;
  VS::Boot::EncounterPollStop();
  const auto before = VS::Game::InspectGameplay();
  REQUIRE(before.ready);
  VS::Boot::ResetGameplayInspection();
  CHECK_FALSE(
      VS::Game::InspectGameplayScene(before).at("available").get<bool>());
  CHECK_FALSE(VS::Game::InspectGameplayScene(before).contains("models"));
}

namespace {
struct EffectChainScope {
  VS::Effects::LiveEffectInstance* primaries =
      std::exchange(VS::Effects::primaryInstances, nullptr);
  VS::Effects::LiveEffectInstance* secondaries =
      std::exchange(VS::Effects::secondaryInstances, nullptr);
  VS::Effects::EffectOutputRecord earlier = VS::Effects::TakeEffectOutputs();

  ~EffectChainScope() {
    VS::Effects::primaryInstances = primaries;
    VS::Effects::secondaryInstances = secondaries;
    static_cast<void>(VS::Effects::TakeEffectOutputs());
  }
};

void NoteParticles(std::size_t count) {
  for (std::size_t index = 0; index < count; ++index) {
    VS::Effects::NoteEffectOutput({VS::Effects::EffectOutputKind::kParticles,
                                   1,
                                   static_cast<std::int16_t>(index),
                                   {17, 0, 0},
                                   3});
  }
}

using OutputValues = std::array<std::int32_t, VS::Effects::kEffectOutputValues>;

void CheckTracedInstance(const nlohmann::json& traced) {
  CHECK(traced.at("effect") == 239);
  CHECK(traced.at("priority") == 5);
  CHECK(traced.at("frame") == 12);
  CHECK_FALSE(traced.contains("timeline"));
}

void CheckTracedSound(const nlohmann::json& output, const OutputValues& sound) {
  CHECK(output.at("kind") == "world_sound");
  CHECK(output.at("effect") == 239);
  CHECK(output.at("frame") == 11);
  CHECK(output.at("values") == nlohmann::json(sound));
}
}  // namespace

TEST_CASE("Effect diagnostics trace a playing instance and its tick outputs",
          "[diagnostics][inspection][effects]") {
  GameplayInspectionFixture fixture;
  EffectChainScope chains;
  VS::Boot::EncounterPollStop();
  VS::Effects::LiveEffectInstance instance{};
  instance.priority = 5;
  instance.frame = 12;
  instance.context.effect_id = 239;
  VS::Effects::primaryInstances = &instance;
  const OutputValues sound{15728640, 1, 578, -144, 1221};
  VS::Effects::NoteEffectOutput(
      {VS::Effects::EffectOutputKind::kWorldSound, 239, 11, sound, 5});

  const auto playing =
      VS::Game::InspectGameplayScene(VS::Game::InspectGameplay()).at("effects");
  REQUIRE(playing.at("primary").size() == 1);
  CheckTracedInstance(playing.at("primary").at(0));
  CHECK(playing.at("secondary").empty());
  REQUIRE(playing.at("outputs").size() == 1);
  CheckTracedSound(playing.at("outputs").at(0), sound);
  CHECK_FALSE(playing.contains("dropped_outputs"));

  VS::Effects::primaryInstances = nullptr;
  const auto idle =
      VS::Game::InspectGameplayScene(VS::Game::InspectGameplay()).at("effects");
  CHECK_FALSE(idle.contains("outputs"));
  CHECK_FALSE(idle.contains("primary"));
}

TEST_CASE("Effect diagnostics drain outputs on a tick without a scene",
          "[diagnostics][inspection][effects]") {
  GameplayInspectionFixture fixture;
  EffectChainScope chains;
  // Past the capacity, outputs are only counted.
  NoteParticles(VS::Effects::kEffectOutputCapacity + 3);
  const auto loading =
      VS::Game::InspectGameplayScene(VS::Game::InspectGameplay());
  CHECK_FALSE(loading.at("available").get<bool>());
  REQUIRE(loading.contains("effects"));
  CHECK_FALSE(loading.at("effects").contains("busy"));
  CHECK(loading.at("effects").at("outputs").size() ==
        VS::Effects::kEffectOutputCapacity);
  CHECK(loading.at("effects").at("dropped_outputs") == 3);
  CHECK_FALSE(VS::Game::InspectGameplayScene(VS::Game::InspectGameplay())
                  .contains("effects"));
}

TEST_CASE("Shared trace records optional raw roulette state without truncation",
          "[diagnostics][trace][roulette-trace]") {
  TraceScope absent;
  CHECK_FALSE(
      FlushedFrame(absent, SampleState()).at("data").contains("roulette"));
  auto state = SampleState();
  state.roulette = VS::Game::EncounterRouletteState{.entry_phase = 2,
                                                    .screen_state = 1,
                                                    .timer = 490,
                                                    .animation = 35,
                                                    .reel = 2,
                                                    .selection = 248,
                                                    .bios_state = 0xFEEDC0DEu};
  TraceScope present;
  const auto data = FlushedFrame(present, state).at("data").at("roulette");
  CHECK(data == nlohmann::json{{"entry_phase", 2},
                               {"screen_state", 1},
                               {"timer", 490},
                               {"animation", 35},
                               {"reel", 2},
                               {"selection", 248},
                               {"bios_state", 0xFEEDC0DEu}});
}

// Enters the framework's results screen through the healing-only
// presentation, which loads no assets, and marks a reel frame on its record.
VS::Menu::Results::ResultsScreen& EnterResultsScreen() {
  namespace fw = VS::Menu::Framework;
  const auto saved_score = VS::State::scoreData;
  fw::SessionState().control.current_menu = 15;
  VS::State::stateFlags.menu_f_submenu = 3;
  fw::SessionState().submenu_states[15] = 1;
  REQUIRE(fw::RunLiveSubmenu(static_cast<int>(fw::Submenu::kResults), 15) == 0);
  VS::State::scoreData = saved_score;
  auto* const owned = fw::LiveResultsScreen();
  REQUIRE(owned != nullptr);
  owned->record.screen.phase = 1;
  owned->record.screen.timer = 490;
  owned->record.screen.reel = {.selection = 248, .speed = 35, .reel_index = 2};
  VS::State::stateFlags.menu_f_submenu = 0;
  fw::SessionState().submenu_states[15] = 2;
  return *owned;
}

TEST_CASE("Gameplay roulette inspection reads the framework's results screen",
          "[diagnostics][inspection][roulette-trace][results-owner]") {
  GameplayInspectionFixture fixture;
  const auto& owned = EnterResultsScreen();
  VS::Core::SeedBiosRand(0xFEEDC0DEu);
  VS::Boot::EncounterPollStop();
  const auto state = VS::Game::InspectGameplay();
  if (state.roulette) {
    CheckRouletteSample(*state.roulette);
  } else {
    FAIL("The framework's roulette was not captured");
  }
  CHECK(VS::Core::BiosRand().State() == 0xFEEDC0DEu);
  CHECK(owned.record.screen.timer == 490);
  CHECK(owned.record.screen.reel.selection == 248);
}

TEST_CASE("Gameplay roulette inspection reports a fresh record once it ends",
          "[diagnostics][inspection][roulette-trace][results-owner]") {
  GameplayInspectionFixture fixture;
  static_cast<void>(EnterResultsScreen());
  VS::Menu::Framework::DestroyLiveMenuScreens();
  VS::Boot::EncounterPollStop();
  const auto fallback = VS::Game::InspectGameplay().roulette;
  if (fallback) {
    CHECK(fallback->entry_phase == 2);
    CHECK(fallback->screen_state == 0);
    CHECK(fallback->timer == 0);
    CHECK(fallback->selection == 0);
  } else {
    FAIL("The results presentation was not reported after the screen ended");
  }
}

TEST_CASE(
    "Roulette inspection excludes loading other submenus and closed menus",
    "[diagnostics][inspection][roulette-trace]") {
  GameplayInspectionFixture fixture;
  VS::Menu::Framework::SessionState().control.current_menu = 15;
  VS::State::stateFlags.menu_f_submenu = 0;
  CHECK_FALSE(VS::Game::InspectGameplay().roulette);
  VS::Boot::EncounterPollStop();
  REQUIRE(VS::Game::InspectGameplay().roulette.has_value());
  VS::State::stateFlags.menu_f_submenu = 1;
  CHECK_FALSE(VS::Game::InspectGameplay().roulette);
  VS::State::stateFlags.menu_f_submenu = 0;
  VS::Menu::Framework::SessionState().control.current_menu =
      VS::Menu::Framework::kMenuClosed;
  CHECK_FALSE(VS::Game::InspectGameplay().roulette);
  VS::Menu::Framework::SessionState().control.current_menu = 15;
  VS::Boot::ResetGameplayInspection();
  CHECK_FALSE(VS::Game::InspectGameplay().roulette);
}

namespace {
struct ReactionInspectionFixture : GameplayInspectionFixture {
  VS::Input::Settings saved_settings = VS::Input::LiveSettings();
  decltype(VS::Battle::characterState) saved_character =
      VS::Battle::characterState;
  decltype(VS::Battle::actionFlowMode) saved_phase = VS::Battle::actionFlowMode;
  int saved_tick_speed = VS::State::tickSpeed;
  decltype(VS::State::unlockedActionIds) saved_action_unlocks =
      VS::State::unlockedActionIds;
  decltype(std::to_array(VS::State::learnedActionFlags)) saved_legacy_unlocks =
      std::to_array(VS::State::learnedActionFlags);
  std::unique_ptr<ActionState> action = std::make_unique<ActionState>();
  VS::Battle::Actor player{};
  VS::Battle::Actor enemy{};
  VS::Battle::ActorStats player_stats{};
  VS::Battle::ActorStats enemy_stats{};
  VS::Actors::ActorRecord player_model{};
  decltype(std::to_array(VS::Menu::Magic::shamanSpellIds)) saved_shaman =
      std::to_array(VS::Menu::Magic::shamanSpellIds);

  ReactionInspectionFixture() {
    catalogs.actions = VS::test_support::SyntheticActions().definitions;
    for (std::size_t slot = 0;
         slot < VS::Game::EncounterReactionTimingState::kSlots; ++slot) {
      for (const auto id : {22 + slot, 40 + slot}) {
        auto& rule = Present(catalogs.actions).actions[id];
        rule.kind = static_cast<std::uint8_t>(kActionTypeAbility);
        rule.cost = 5;
      }
    }
    catalogs.learning = VS::test_support::DefaultLearningCatalog();
    VS::test_support::AddBreakArtActions(Present(catalogs.learning),
                                         Present(catalogs.actions));
    catalogs.Publish();
    VS::State::ClearActionUnlocks();
    VS::Battle::SyncLiveActionUnlockCompatibility();
    VS::Field::controlMode = 2;
    VS::Battle::actionFlowMode = 7;
    VS::State::tickSpeed = 2;
    VS::Battle::actionState = action.get();
    player.stats = &player_stats;
    enemy.stats = &enemy_stats;
    player_stats.current_hp = player_stats.max_hp = 250;
    player_stats.current_mp = player_stats.max_mp = 50;
    player_stats.risk = 12;
    player_stats.current_range = 4;
    player_stats.current_range_y = 6;
    player_stats.current_range_z = 10;
    player_stats.current_attack_shape = 1;
    enemy_stats.current_hp = enemy_stats.max_hp = 73;
    VS::Battle::actors[0] = VS::Battle::characterState = &player;
    player.equipped_weapon_category = VS::Actors::kUnarmedWeaponCategory;
    player_model.model_id = 0;
    VS::Actors::actorRecords[0] = &player_model;
    InstallEnemyAi();
    action->ability_timer = 42;
    action->ability_window = 40;
    action->previous_chain_input = 1;
    action->queue[0].primary_target.target.target_actor = 0;
    action->queue[0].target_count = 1;
    action->queue[0].targets[0].target.target_actor = 2;
    for (std::size_t slot = 0;
         slot < VS::Game::EncounterReactionTimingState::kSlots; ++slot) {
      VS::Input::LiveSettings().mapped_chain_abilities[slot] =
          static_cast<char>(22 + slot);
      VS::Input::LiveSettings().mapped_defense_abilities[slot] =
          static_cast<char>(40 + slot);
    }
    VS::Boot::EncounterPollStop();
  }

  ~ReactionInspectionFixture() {
    VS::Actors::InvalidateLiveActorHandle(2, &enemy);
    VS::Input::LiveSettings() = saved_settings;
    VS::Battle::characterState = saved_character;
    VS::Battle::actionFlowMode = saved_phase;
    VS::State::tickSpeed = saved_tick_speed;
    VS::State::unlockedActionIds = std::move(saved_action_unlocks);
    std::copy(saved_legacy_unlocks.begin(), saved_legacy_unlocks.end(),
              VS::State::learnedActionFlags);
    std::copy(saved_shaman.begin(), saved_shaman.end(),
              VS::Menu::Magic::shamanSpellIds);
  }

  void InstallEnemyAi() {
    VS::Actors::ResetLiveActorHandles();
    enemy.id = enemy_stats.actor_id = 2;
    enemy.model = &model.instance;
    const auto identity = VS::Actors::InstallLiveActorInstance(
        2, &enemy, VS::Actors::ActorShape::kEquipped);
    REQUIRE(identity != VS::Actors::SpawnedActor::kNone);
    const auto created = VS::Battle::Ai::LiveActorStateStore().Create(identity);
    REQUIRE(created.has_value());
    if (!created) throw std::runtime_error(created.error());
    auto& ai = **created;
    REQUIRE(VS::Actors::BindLiveActorAiState(identity, &ai));
    ai.actor_id = 2;
    ai.relations[0].classification = 3;
    ai.relations[0].active = 1;
    ai.relations[0].visible = 1;
    ai.candidate_count = 4;
    ai.engagement_frames = 7;
    ai.requested_movement_mode = 2;
    ai.destination.tile.tile_x = 9;
    ai.destination.tile.tile_z = 11;
  }
};

void CheckPlayerGeometry(const VS::Game::PlayerActorObservation& player) {
  CHECK(player.model == 0);
  CHECK(player.weapon_range.components_world ==
        std::array<int, 3>{128, 192, 320});
  CHECK(player.weapon_range.shape == 1);
  CHECK(player.weapon_range.angle_steps == 0);
  CHECK(player.weapon_range.native_extent_world == 320);
}

void CheckReactionActor(const VS::Game::PlayerActorObservation& enemy) {
  CHECK(enemy.model == 58);
  CHECK(enemy.hostile_to_player);
  CHECK(enemy.relation_to_player == 3);
  CHECK(enemy.relation_active);
  CHECK(enemy.player_visible);
}

void CheckNativeTiming(const VS::Game::EncounterReactionTimingState& timing) {
  CHECK(timing.active);
  CHECK(timing.eligibility_status == "evaluated");
  CHECK(timing.source_actor == 0);
  CHECK(timing.target_actor == 2);
  CHECK(timing.timer == 42);
  CHECK(timing.window == 40);
  CHECK(timing.tick_speed == 2);
  CHECK(timing.chain_actions == std::array<int, 3>{22, 23, 24});
  CHECK(timing.defense_actions == std::array<int, 3>{40, 41, 42});
  CHECK(timing.eligible == std::array<bool, 3>{false, true, true});
}

void CheckResourcesUnchanged(const ReactionInspectionFixture& fixture) {
  CHECK(fixture.player_stats.current_hp == 250);
  CHECK(fixture.player_stats.current_mp == 50);
  CHECK(fixture.player_stats.risk == 12);
  CHECK(fixture.action->ability_timer == 42);
  CHECK(fixture.action->ability_input_attempted == 0);
}

void CheckDefenseAcknowledgment(
    const VS::Game::EncounterReactionTimingState& timing) {
  CHECK_FALSE(timing.active);
  CHECK(timing.attempted);
  CHECK(timing.succeeded == 2);
  CHECK(timing.previous_slot == 3);
  CHECK(timing.eligible == std::array<bool, 3>{false, false, false});
}

void CheckCachedTargetForecasts(const nlohmann::json& data) {
  REQUIRE(data.at("target_forecasts").size() == 2);
  CHECK(data.at("target_forecasts").at(0).at("amount") == 3);
  CHECK(data.at("target_forecasts").at(0).at("hit_threshold") == 25);
  CHECK(data.at("target_forecasts").at(1).at("limb") == 3);
  CHECK(data.at("target_forecasts").at(1).at("amount") == 18);
  CHECK(data.at("target_forecasts").at(1).at("hit_threshold") == 90);
}
}  // namespace

TEST_CASE("Player observations retain native weapon geometry and hostility",
          "[player][diagnostics][inspection]") {
  ReactionInspectionFixture fixture;
  fixture.player_stats.weapon.current_pp = 37;
  const auto state =
      VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay());
  REQUIRE(state.actors.size() == 2);
  CheckPlayerGeometry(state.player_actors[0]);
  CheckReactionActor(state.player_actors[1]);
  TraceScope scope;
  const auto data = FlushedFrame(scope, state, true).at("data");
  CHECK(data.at("player_schema") == VS::Game::kPlayerObservationSchema);
  CHECK(state.player_actors[0].weapon_pp == 37);
  CHECK(data.at("actors").at(0).at("weapon_pp") == 37);
  CHECK(data.at("actors").at(0).at("weapon_range").at("native_extent_world") ==
        320);
  CHECK(data.at("actors").at(1).at("hostile_to_player") == true);
}

TEST_CASE(
    "Gameplay observations read the current actor's owned AI",
    "[player][diagnostics][inspection][ai-owner-observation][issue-540]") {
  ReactionInspectionFixture fixture;
  const auto state =
      VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay());
  REQUIRE(state.actors.size() == 2);
  const auto& enemy = state.actors[1];
  CHECK(enemy.ai_present);
  CHECK(enemy.ai_candidates == 4);
  CHECK(enemy.ai_engagement_frames == 7);
  CHECK(enemy.ai_movement_mode == 2);
  CHECK(enemy.ai_destination_x == 9);
  CHECK(enemy.ai_destination_z == 11);
  REQUIRE(state.player_actors.size() == 2);
  CheckReactionActor(state.player_actors[1]);
}

TEST_CASE("Player observations retain an extra part's fifth action",
          "[player][diagnostics][inspection][dynamic-body-plans]") {
  ReactionInspectionFixture fixture;
  fixture.enemy_stats.ResizeBodyParts(9);
  std::vector<std::vector<VS::Actors::ActorLimbAction>> actions(9);
  actions.back().resize(5);
  actions.back().front() = {.action_id = 97, .index = 0};
  actions.back().back() = {.action_id = 256, .index = 4};
  Present(fixture.catalogs.actions).actions[97].kind =
      static_cast<std::uint8_t>(kActionTypeSpell);
  auto native_spell = Present(fixture.catalogs.actions).actions[97];
  native_spell.id = "action.native-test-spell";
  native_spell.name = "Native Test Spell";
  auto& natives = Present(fixture.catalogs.actions).native_actions;
  natives.insert(natives.begin(), native_spell);
  fixture.catalogs.Publish();
  REQUIRE(VS::Actors::SetLiveActorLimbActions(
      VS::Actors::LiveActorIdentity(&fixture.enemy), actions));
  const auto observed =
      VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay());
  REQUIRE(observed.player_actors.size() == 2);
  CHECK(observed.player_actors[1].action_ids == std::vector<int>{97, 256});
  CHECK(observed.player_actors[1].spell_action_ids ==
        std::vector<int>{97, 256});
  CHECK(fixture.enemy_stats.limb_actions.back().front().action_id == 0);
}

TEST_CASE(
    "Observations see absent AI after actor slot reuse",
    "[player][diagnostics][inspection][ai-owner-observation][issue-540]") {
  ReactionInspectionFixture fixture;
  VS::Actors::InvalidateLiveActorHandle(2, &fixture.enemy);
  VS::Battle::actors[2] = nullptr;
  REQUIRE(VS::Actors::InstallLiveActorInstance(
              2, &fixture.enemy, VS::Actors::ActorShape::kEquipped) !=
          VS::Actors::SpawnedActor::kNone);
  const auto state =
      VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay());
  REQUIRE(state.actors.size() == 2);
  CHECK_FALSE(state.actors[1].ai_present);
  REQUIRE(state.player_actors.size() == 2);
  CHECK_FALSE(state.player_actors[1].hostile_to_player);
  CHECK(state.player_actors[1].relation_to_player == -1);
}

namespace {
void CheckFirstEncodedChest(const nlohmann::json& chest) {
  CHECK(chest.at("tile_x") == 4);
  CHECK(chest.at("tile_z") == 7);
  CHECK(chest.at("facing") == 2);
  CHECK(chest.at("opened_flag") == 0x3C5);
  CHECK(chest.at("opened") == false);
  REQUIRE(chest.at("misc").size() == 1);
  CHECK(chest.at("misc").at(0).at("slot") == 2);
  CHECK(chest.at("misc").at(0).at("id") == 472);
}
}  // namespace

TEST_CASE("Player observations expose original room chests and opened flags",
          "[player][diagnostics][inspection]") {
  ReactionInspectionFixture fixture;
  struct FlagGuard {
    int flag = VS::State::LiveScriptFlag(0x3C6);
    ~FlagGuard() {
      VS::State::SetLiveScriptFlag(0x3C6, static_cast<char>(flag));
    }
  } guard;
  VS::Content::RoomDefinition definition = VS::test_support::ContainerRoom(2);
  definition.gameplay.containers[0] = {
      .tile_x = 4, .tile_z = 7, .opened_flag = 5, .facing = 2};
  definition.gameplay.containers[1] = {
      .tile_x = 9,
      .lock = VS::Content::RoomContainerLock::kSigil,
      .opened_flag = 6};
  const VS::test_support::ScopedRoomInstance room{std::move(definition)};
  room.Chests()[0].loot.misc[2].item = {VS::test_support::ItemDefinition(472),
                                        1};
  VS::State::SetLiveScriptFlag(0x3C6, 1);
  const auto state =
      VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay());
  REQUIRE(state.chests.size() == 2);
  TraceScope scope;
  const auto encoded = FlushedFrame(scope, state, true).at("data").at("chests");
  REQUIRE(encoded.size() == 2);
  CheckFirstEncodedChest(encoded.at(0));
  CHECK(encoded.at(1).at("lock_level") == 3);
  CHECK(encoded.at(1).at("opened") == true);
  CHECK(encoded.at(1).at("misc").empty());
}

TEST_CASE("Gameplay inspection reads copied plain chars as unsigned bytes",
          "[player][diagnostics][inspection]") {
  ReactionInspectionFixture fixture;
  struct MenuGuard {
    menu_session_tests::SavedMenuControl state;
    VS::Menu::Framework::MenuMemory memory =
        VS::Menu::Framework::SessionMenuMemory();
    decltype(VS::State::stateFlags) flags = VS::State::stateFlags;
    std::span<VS::Menu::Framework::MenuRow> items =
        VS::Menu::Framework::SessionWorkspace().rows;
    ~MenuGuard() {
      VS::Menu::Framework::SessionWorkspace().rows = items;
      VS::Menu::Framework::SessionMenuMemory() = memory;
      VS::State::stateFlags = flags;
    }
  } guard;
  // Copied code compiles with an unsigned char; C++ readers must agree with it.
  constexpr int kMenuControl = 5;
  constexpr int kResultsMenu = 15;
  std::array<VS::Menu::Framework::MenuRow, 1> rows{};
  VS::Menu::Framework::SessionWorkspace().rows = rows;
  VS::Field::controlMode = kMenuControl;
  VS::Menu::Framework::SessionState().control.current_menu = kResultsMenu;
  VS::State::stateFlags.menu_f_submenu = static_cast<char>(200);
  VS::Menu::Framework::SessionMenuMemory().cursor_memories[12] = 200;
  VS::Menu::Framework::SessionMenuMemory().cursor_memories[13] = 201;
  const auto state =
      VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay());
  CHECK(state.results_screen == 200);
  CHECK(state.menu.spell_level == 200);
  CHECK(state.menu.spell_level_count == 201);
}

TEST_CASE("Player timing observations use production eligibility without costs",
          "[player][diagnostics][inspection]") {
  ReactionInspectionFixture fixture;
  const auto random = VS::Core::BiosRand().State();
  const auto state =
      VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay());
  CheckNativeTiming(state.reaction_timing);
  CheckResourcesUnchanged(fixture);
  CHECK(VS::Core::BiosRand().State() == random);
}

TEST_CASE("Opt-in player target forecasts mirror native cached values",
          "[player][diagnostics][target-forecast]") {
  ReactionInspectionFixture fixture;
  VS::Battle::actionFlowMode = 1;
  fixture.action->preview_count = 2;
  auto& head = fixture.action->previews[0];
  head.actor_id = 2;
  head.limb = 0;
  head.effect = VS::Content::HitEffect::kDamage;
  head.preview_amount = 3;
  head.hit_chance = 25;
  auto& limb = fixture.action->previews[1];
  limb.actor_id = 2;
  limb.limb = 3;
  limb.effect = VS::Content::HitEffect::kDamage;
  limb.preview_amount = 18;
  limb.hit_chance = 90;
  const auto random = VS::Core::BiosRand().State();
  const auto state = VS::Game::InspectGameplay();
  TraceScope scope;
  const auto data = FlushedFrame(scope, state, true).at("data");
  CheckCachedTargetForecasts(data);
  CHECK(VS::Core::BiosRand().State() == random);
  CHECK(head.preview_amount == 3);
  CHECK(limb.preview_amount == 18);
}

TEST_CASE("Unknown native target effects do not expose stale amounts",
          "[player][diagnostics][target-forecast]") {
  ReactionInspectionFixture fixture;
  VS::Battle::actionFlowMode = 1;
  fixture.action->preview_count = 1;
  auto& preview = fixture.action->previews[0];
  preview.actor_id = 2;
  preview.limb = 0;
  preview.effect = VS::Content::HitEffect::kUnused0;
  preview.preview_amount = 999;
  preview.hit_chance = 255;
  TraceScope scope;
  const auto data =
      FlushedFrame(scope, VS::Game::InspectGameplay(), true).at("data");
  REQUIRE(data.at("target_forecasts").size() == 1);
  CHECK(data.at("target_forecasts").at(0).at("amount").is_null());
  CHECK(data.at("target_forecasts").at(0).at("hit_threshold") == 255);
}

TEST_CASE("Ordinary traces do not collect player target forecasts",
          "[player][diagnostics][target-forecast]") {
  ReactionInspectionFixture fixture;
  TraceScope scope;
  const auto data = FlushedFrame(scope, VS::Game::InspectGameplay()).at("data");
  CHECK_FALSE(data.contains("target_forecasts"));
}

TEST_CASE("Player timing keeps acknowledgments after the active input phase",
          "[player][diagnostics][inspection]") {
  ReactionInspectionFixture fixture;
  fixture.action->queue[0].primary_target.target.target_actor = 2;
  fixture.action->queue[0].targets[0].target.target_actor = 0;
  fixture.action->queue[0].action_id = 54;
  fixture.action->previous_chain_input = 2;
  const auto defense =
      VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay())
          .reaction_timing;
  CHECK(defense.active);
  CHECK(defense.source_actor == 2);
  CHECK(defense.target_actor == 0);
  CHECK(defense.eligible == std::array<bool, 3>{true, false, true});
  fixture.action->ability_input_attempted = 1;
  fixture.action->ability_input_succeeded = 2;
  fixture.action->previous_chain_input = 3;
  VS::Battle::actionFlowMode = 8;
  const auto acknowledged =
      VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay())
          .reaction_timing;
  CheckDefenseAcknowledgment(acknowledged);
  VS::Boot::ResetGameplayInspection();
  const auto released =
      VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay());
  CHECK_FALSE(released.ready);
  CHECK_FALSE(released.reaction_timing.active);
}

TEST_CASE("Player reads actual learned spell data without granting an action",
          "[player][diagnostics][inspection]") {
  ReactionInspectionFixture fixture;
  constexpr unsigned kHeal = 96;
  std::ranges::fill(VS::Menu::Magic::shamanSpellIds, std::uint8_t{0});
  VS::Menu::Magic::shamanSpellIds[0] = kHeal;
  REQUIRE(fixture.catalogs.actions.has_value());
  auto& heal = Present(fixture.catalogs.actions).actions[kHeal];
  heal.kind = static_cast<std::uint8_t>(kActionTypeSpell);
  heal.cost = 5;
  heal.name = "Healing{spacing:6}Winds Across the City {level}2";
  fixture.catalogs.Publish();
  VS::Battle::SetLiveActionUnlocked(kHeal, false);
  const auto absent =
      VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay());
  CHECK(std::ranges::none_of(absent.action_options, [](const auto& option) {
    return option.id == kHeal;
  }));
  VS::Battle::SetLiveActionUnlocked(kHeal, true);
  const auto state =
      VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay());
  const auto found = std::ranges::find(state.action_options, kHeal,
                                       &VS::Game::EncounterActionOption::id);
  REQUIRE(found != state.action_options.end());
  CHECK(found->name == "Healing Winds Across the City {level}2");
  CHECK(found->cost == 5);
  CHECK(found->family == "shaman");
  CHECK(VS::State::IsActionUnlocked(heal.id));
}

TEST_CASE("Incoming effect observations distinguish damage and recovery",
          "[player][diagnostics][inspection]") {
  ReactionInspectionFixture fixture;
  auto& incoming = fixture.action->queue[0];
  fixture.action->selection.action_id = 1;
  Present(fixture.catalogs.actions).actions[1].kind =
      static_cast<std::uint8_t>(kActionTypeBaseAttack);
  fixture.catalogs.Publish();
  incoming.primary_target.target.target_actor = 2;
  incoming.target_count = 2;
  incoming.targets[0].target.target_actor = 0;
  incoming.targets[0].hp_effect = 1;
  incoming.targets[0].target.hp = 16;
  incoming.targets[1].target.target_actor = 0;
  incoming.targets[1].hp_effect = 2;
  incoming.targets[1].target.hp = 80;
  const auto timing =
      VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay())
          .reaction_timing;
  CHECK(timing.incoming_type == kActionTypeBaseAttack);
  CHECK(timing.incoming_hp_damage == 16);
  CHECK(timing.incoming_mp_damage == 0);
  CHECK(incoming.targets[1].target.hp == 80);
}

TEST_CASE("Observed door contracts preserve the current authored flags",
          "[player][diagnostics][inspection]") {
  GameplayInspectionFixture fixture;
  VS::Content::RoomDefinition definition;
  definition.gameplay.doors.push_back(
      {.tile_x = 3, .tile_z = 14, .target = {.zone = 9, .slot = 1}});
  const VS::test_support::ScopedRoomInstance room{std::move(definition)};
  VS::Boot::EncounterPollStop();
  const auto state =
      VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay());
  REQUIRE(state.doors.size() == 1);
  CHECK(state.doors[0].destination_room == 1);
  CHECK(state.doors[0].tile_z == 14);
  CHECK(state.door_flag_values.size() == 1);
}

namespace {
void CheckNavigationGeometry(const VS::Game::PlayerObservationState& state) {
  REQUIRE(state.navigation.available);
  CHECK(state.navigation.width == 6);
  CHECK(state.navigation.depth == 6);
  REQUIRE(state.navigation.samples.size() == 36);
  CHECK(state.navigation.samples[0] == std::array<int, 3>{0, 30736, 1});
  CHECK(state.navigation.samples[2][2] == 0);
  CHECK(state.navigation.samples[4][2] == 3);
  CHECK(state.navigation.samples[7][2] == 5);
  CHECK(state.navigation.collision_height == 128);
}

void CheckOrdinaryTraceSkipsPlayerInspection() {
  TraceScope ordinary;
  const auto data =
      FlushedFrame(ordinary, VS::Game::InspectGameplay()).at("data");
  CHECK_FALSE(data.contains("player_schema"));
  CHECK_FALSE(data.contains("navigation"));
  CHECK_FALSE(data.at("actors").at(0).contains("weapon_range"));
}
}  // namespace

namespace {
// A 3x3 room, floor samples code 0 and ceiling samples 127, whose tile 1, 0 is
// closed and tile 2, 0 a pit.
VS::Content::RoomDefinition NavigationRoom() {
  constexpr std::uint8_t kCeilingCode = 127;
  std::vector<VS::Content::RoomTileCell> cells(9);
  cells[1].passability = VS::Content::RoomPassability::kClosed;
  cells[2].pit = true;
  return VS::test_support::CollisionRoom(
      VS::test_support::FlatCollision(3, 3, 0, 0, kCeilingCode),
      std::move(cells));
}

struct NavigationInspectionFixture : ReactionInspectionFixture {
  decltype(VS::Field::gimmickInstances) saved_gimmicks =
      VS::Field::gimmickInstances;
  VS::test_support::ScopedRoomInstance room{NavigationRoom()};
  NavigationInspectionFixture() {
    std::fill_n(VS::Field::gimmickInstances.begin(), saved_gimmicks.size(),
                nullptr);
    player_model.collision_height = 128;
    player_model.collision_radius = 48;
  }
  ~NavigationInspectionFixture() {
    std::copy(saved_gimmicks.begin(), saved_gimmicks.end(),
              VS::Field::gimmickInstances.begin());
  }
};
}  // namespace

TEST_CASE("Navigation observes bounded runtime terrain without changing it",
          "[player][diagnostics][inspection]") {
  NavigationInspectionFixture fixture;
  const auto random = VS::Core::BiosRand().State();
  auto queries = VS::Field::CaptureLiveActorCollisionContext();
  queries.Probe().position = {.x = 77, .y = -88, .z = 99, .w = 42};
  const auto probe = queries.Probe();
  const auto state =
      VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay());
  CheckNavigationGeometry(state);
  CHECK(VS::Core::BiosRand().State() == random);
  CHECK(queries.Probe() == probe);
  TraceScope scope;
  const auto data =
      FlushedFrame(scope, state, true).at("data").at("navigation");
  CHECK(data.at("samples").size() == 36);
  CHECK(data.at("collision_radius") == 48);
}

TEST_CASE("Ordinary traces never collect opt-in player geometry",
          "[player][diagnostics][inspection]") {
  NavigationInspectionFixture fixture;
  fixture.room.Cells().resize(1);
  CheckOrdinaryTraceSkipsPlayerInspection();
  CHECK_THROWS(VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay()));
  fixture.room.Room().navigation.collision.reset();
  fixture.room.Cells().clear();
  fixture.room.RebuildHeights();
  CHECK_FALSE(VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay())
                  .navigation.available);
}

TEST_CASE("Navigation observes stacked support without mutating contact state",
          "[player][diagnostics][inspection]") {
  NavigationInspectionFixture fixture;
  VS::Field::GimmickInstance lower{};
  VS::Field::GimmickInstance upper{};
  lower.tile_x = upper.tile_x = lower.tile_z = upper.tile_z = 1;
  upper.position_y = -128;
  VS::Field::gimmickInstances[0] = &lower;
  VS::Field::gimmickInstances[1] = &upper;
  auto queries = VS::Field::CaptureLiveActorCollisionContext();
  const auto contact = queries.SupportingGimmick(1, 1);
  const auto state =
      VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay());
  CHECK(state.navigation.samples[21] == std::array<int, 3>{32512, 30736, 5});
  CHECK(queries.SupportingGimmickIndex() == contact.gimmick_index);
  upper.motion_state = 1;
  const auto moving =
      VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay());
  CHECK(moving.navigation.samples[21][0] == 32640);
}

TEST_CASE("Earned ability menus are observed without changing combat mode",
          "[player][diagnostics][inspection]") {
  ReactionInspectionFixture fixture;
  std::array<VS::Menu::Framework::MenuRow, 10> rows{};
  VS::Menu::Framework::SessionWorkspace().rows = rows;
  VS::Menu::Framework::SessionState().control.current_menu = 3;
  VS::Battle::actionFlowMode = 14;
  const auto reward =
      VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay());
  CHECK(reward.menu.available);
  CHECK(reward.menu.selected_menu == 3);
  CHECK(VS::Field::controlMode == 2);
  CHECK(VS::Battle::actionFlowMode == 14);
  VS::Battle::actionFlowMode = 7;
  CHECK_FALSE(VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay())
                  .menu.available);
}

namespace {
struct ItemInspectionFixture : ReactionInspectionFixture {
  decltype(VS::Menu::Loot::ScreenControls().controls_enabled)
      saved_loot_controls = VS::Menu::Loot::ScreenControls().controls_enabled;
  decltype(VS::Menu::Loot::lootListCount) saved_loot_count =
      VS::Menu::Loot::lootListCount;
  decltype(VS::Menu::Framework::SessionState().shortcut_invoked)
      saved_shortcut = VS::Menu::Framework::SessionState().shortcut_invoked;
  decltype(VS::Menu::Framework::SessionState().main_menu.items_list_row)
      saved_list = VS::Menu::Framework::SessionState().main_menu.items_list_row;
  decltype(VS::Menu::Framework::SessionState()
               .main_menu.sub_menu_row_count) saved_rows =
      VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count;

  ItemInspectionFixture() {
    auto& rule = Present(catalogs.actions).actions[224];
    rule.kind = static_cast<std::uint8_t>(kActionTypeItem);
    rule.cost = 0;
    rule.behavior &= ~VS::Content::kBehaviorStartsUnlocked;
    auto hit = rule.hits[0].value_or(VS::Content::ActionHit{});
    hit.effect = VS::Content::HitEffect::kRecoverHp;
    hit.stat_calculator = 15;
    hit.stat_factor = 10;
    rule.hits[0] = hit;
    catalogs.Publish();
    VS::test_support::InventoryValue(VS::Items::LiveInventory().Add(
        VS::Items::MiscItem{VS::test_support::ItemDefinition(323), 2}));
  }
  ~ItemInspectionFixture() {
    VS::Menu::Framework::SessionState().shortcut_invoked = saved_shortcut;
    VS::Menu::Framework::SessionState().main_menu.items_list_row = saved_list;
    VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count =
        saved_rows;
    VS::Menu::Loot::ScreenControls().controls_enabled = saved_loot_controls;
    VS::Menu::Loot::lootListCount = saved_loot_count;
  }
};

void CheckRecoveryItemOption(const VS::Game::EncounterItemOption& item) {
  CHECK(item.id == 323);
  CHECK(item.action_id == 224);
  CHECK(item.count == 2);
  CHECK(item.effect_id == 62);
  CHECK(item.calculator_id == 15);
  CHECK(item.stat_factor == 10);
  CHECK((item.restrictions & 4) != 0);
}
}  // namespace

TEST_CASE("Consumable observations do not consume stock or grant a spell",
          "[player][diagnostics][inspection]") {
  ItemInspectionFixture fixture;
  const auto random = VS::Core::BiosRand().State();
  const auto state =
      VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay());
  REQUIRE(state.item_options.size() == 1);
  CheckRecoveryItemOption(state.item_options.front());
  CHECK(VS::Items::LiveInventory().State().misc.front().item.count == 2);
  CHECK_FALSE(VS::Battle::LiveActionUnlocked(224));
  CHECK(VS::Core::BiosRand().State() == random);
  CheckResourcesUnchanged(fixture);
}

TEST_CASE("Consumable observations skip items past the misc action map",
          "[player][diagnostics][inspection]") {
  ItemInspectionFixture fixture;
  // Item 457 passes upstream's bronzeKey guard but is one past the 134-entry
  // map (#467).
  VS::test_support::InventoryValue(VS::Items::LiveInventory().Add(
      VS::Items::MiscItem{VS::test_support::ItemDefinition(457), 1}));
  const auto state =
      VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay());
  REQUIRE(state.item_options.size() == 1);
  CheckRecoveryItemOption(state.item_options.front());
}

TEST_CASE("Consumable menu rows retain native inventory identity and bounds",
          "[player][diagnostics][inspection]") {
  ItemInspectionFixture fixture;
  std::array<VS::Menu::Framework::MenuRow, 10> rows{};
  std::array<VS::Menu::Framework::ItemText, 1> text{};
  VS::Field::controlMode = 5;
  VS::Menu::Framework::SessionWorkspace().rows = rows;
  VS::Menu::Framework::SessionItemRows() = {text.data(), text.size()};
  VS::Menu::Framework::SessionState().control.current_menu = 4;
  VS::Menu::Framework::SessionState().shortcut_invoked = 5;
  VS::Menu::Framework::SessionState().main_menu.items_list_row = 17;
  VS::Menu::Framework::SessionState().main_menu.sub_menu_row_count = 1;
  VS::test_support::InventoryOk(VS::Items::LiveInventory().SetOrder(
      VS::Items::InventoryTable::kMisc,
      std::array{VS::test_support::InventoryHandle(
          VS::Items::LiveInventory(), VS::Items::InventoryTable::kMisc)}));
  const auto state =
      VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay());
  REQUIRE(state.menu.rows.size() == 1);
  CHECK(state.menu.shortcut == 5);
  CHECK(state.menu.rows[0].item_id == 323);
  CHECK(state.menu.rows[0].item_count == 2);
  VS::test_support::InventoryOk(VS::Items::LiveInventory().SetOrder(
      VS::Items::InventoryTable::kMisc, {}));
  CHECK_THROWS(VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay()));
}

TEST_CASE("Loot input readiness is observed without claiming the drop",
          "[player][diagnostics][inspection]") {
  ItemInspectionFixture fixture;
  std::array<VS::Menu::Framework::MenuRow, 10> rows{};
  VS::Menu::Framework::SessionWorkspace().rows = rows;
  VS::Menu::Framework::SessionState().control.current_menu = 12;
  VS::Battle::actionFlowMode = 12;
  VS::Menu::Loot::ScreenControls().controls_enabled = 1;
  VS::Menu::Loot::lootListCount = 1;
  const auto state =
      VS::Game::InspectPlayerObservation(VS::Game::InspectGameplay());
  CHECK(state.menu.available);
  CHECK(state.menu.loot_input_ready);
  CHECK(state.menu.loot_count == 1);
  CHECK(VS::Items::LiveInventory().State().misc.front().item.count == 2);
}

TEST_CASE(
    "Event-owned loot is observed while native cutscene control remains active",
    "[player][diagnostics][event-reward]") {
  ItemInspectionFixture fixture;
  std::array<VS::Menu::Framework::MenuRow, 10> rows{};
  VS::Menu::Framework::SessionWorkspace().rows = rows;
  VS::Menu::Framework::SessionState().control.current_menu = 12;
  VS::Field::controlMode = 3;
  VS::Battle::actionFlowMode = 4;
  VS::Event::isMenuTransitionActive = 1;
  VS::Menu::Loot::ScreenControls().controls_enabled = 1;
  VS::Menu::Loot::lootListCount = 2;
  const auto base = VS::Game::InspectGameplay();
  TraceScope scope;
  const auto data = FlushedFrame(scope, base, true).at("data");
  CHECK(data.at("menu").at("available") == true);
  CHECK(data.at("menu").at("event_owned") == true);
  CHECK(data.at("menu").at("loot_input_ready") == true);
  CHECK(VS::Field::controlMode == 3);
  CHECK(VS::Battle::actionFlowMode == 4);
  CHECK(VS::Menu::Loot::lootListCount == 2);
}
