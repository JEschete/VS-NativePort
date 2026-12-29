#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include <catch2/catch_test_macros.hpp>

#include "CombatLab/DoorTests.hpp"
#include "CombatLab/SceneCatalog.hpp"
#include "Content/DataAccess.hpp"
#include "Content/DataStore.hpp"
#include "Content/EventScript.hpp"
#include "Content/JsonText.hpp"
#include "Core/Sha256.hpp"
#include "TestSupport/PublishedEvents.hpp"
#include "TestSupport/ScratchDataRoot.hpp"
#include "nlohmann/json.hpp"

namespace {
namespace content = VS::Content;
using Argument = std::pair<std::string_view, std::int32_t>;

// Operation `name` with `arguments` by name; the others stay zero.
content::EventInstruction Op(std::string_view name,
                             std::initializer_list<Argument> arguments = {}) {
  content::EventInstruction instruction;
  const auto* spec = content::FindEventOpcode(name);
  if (spec == nullptr) {
    FAIL("no operation " << name);
    return instruction;
  }
  instruction.opcode = spec->code;
  for (const auto& [argument, value] : arguments) {
    const auto index = content::EventArgumentIndex(*spec, argument);
    if (!index) {
      FAIL(name << " has no argument " << argument);
      return instruction;
    }
    instruction.arguments.at(*index) = value;
  }
  return instruction;
}

content::EventScript Program(
    std::initializer_list<content::EventInstruction> instructions) {
  content::EventScript script;
  script.instructions = instructions;
  return script;
}

nlohmann::json Describe(
    std::initializer_list<content::EventInstruction> instructions) {
  return VS::combat_lab::DescribeSceneScript(Program(instructions));
}

// The change_room instruction to room 21 of `zone` (0 = the current zone).
content::EventInstruction ChangeRoom(std::int32_t zone) {
  return Op("change_room", {{"zone", zone},
                            {"room", 21},
                            {"tile_x", 3},
                            {"surface", 7},
                            {"tile_z", 5},
                            {"facing", 2},
                            {"keep_event", 1},
                            {"effect", 0},
                            {"speed", 60}});
}

std::size_t NumberedEventOutputs(const content::DataStore& store) {
  std::size_t count = 0;
  const auto* manifest = store.Conversions();
  if (manifest == nullptr) return count;
  for (const auto& output : manifest->outputs) {
    if (output.converter == content::kEventScriptConverter.name &&
        output.id.starts_with(content::EventOutputId("event-"))) {
      ++count;
    }
  }
  return count;
}

void CheckSceneAssetIdentities(const nlohmann::json& inventory,
                               const content::DataStore& store) {
  std::map<std::string, std::size_t> counts;
  std::set<std::string> assets;
  for (const auto& asset : inventory.at("assets")) {
    CHECK(assets.insert(asset.at("asset").get<std::string>()).second);
    ++counts[asset.at("kind").get<std::string>()];
    CHECK(asset.at("playback") == "unverified");
    CHECK(asset.at("preconditions") == "not_established");
  }
  CHECK(counts["room_events"] == 512);
  CHECK(counts["external_event"] == NumberedEventOutputs(store));
  CHECK(counts["external_event"] > 0);
  CHECK(counts["actor_animation"] == 797);
  CHECK(counts["movie"] == 1);
}
}  // namespace

TEST_CASE("Scene fixtures use original supported non-door tiles",
          "[scenes][catalog][fixtures]") {
  VS::Game::EncounterRoom room;
  room.width = 3;
  room.depth = 2;
  room.floor.assign(6, VS::Game::EncounterFloor::kNoFloor);
  room.entrance = {1, 0, 0, 0};
  room.floor[1] = VS::Game::EncounterFloor::kSupported;
  room.floor[4] = VS::Game::EncounterFloor::kSupported;
  VS::Game::EncounterDoor door{};
  door.tile_x = 1;
  door.tile_z = 0;
  room.doors.push_back(door);
  const std::array<bool, 4> eligible = {
      VS::combat_lab::IsRoomFixtureTile(room, 1, 0),
      VS::combat_lab::IsRoomFixtureTile(room, -1, 0),
      VS::combat_lab::IsRoomFixtureTile(room, 3, 0),
      VS::combat_lab::IsRoomFixtureTile(room, 1, 1)};
  const std::array<bool, 4> expected = {false, false, false, true};
  CHECK(eligible == expected);
  const auto start = VS::combat_lab::FindRoomFixtureStart(room, room.entrance);
  if (!start.has_value()) {
    FAIL("Original supported non-door fixture was not found");
    return;
  }
  CHECK(start->x == 1);
  CHECK(start->z == 1);
  CHECK(room.floor[1] == VS::Game::EncounterFloor::kSupported);
  room.floor[4] = VS::Game::EncounterFloor::kNoFloor;
  CHECK_FALSE(
      VS::combat_lab::FindRoomFixtureStart(room, room.entrance).has_value());
  room.floor[4] = VS::Game::EncounterFloor::kSupported;
  room.unavailable_reason = "original room asset unavailable";
  CHECK_FALSE(
      VS::combat_lab::FindRoomFixtureStart(room, room.entrance).has_value());
}

TEST_CASE("Scene inventory distinguishes empty and malformed programs",
          "[scenes][catalog]") {
  CHECK(Describe({}).at("status") == "empty");
  content::EventInstruction refused;
  REQUIRE(content::FindEventOpcode(refused.opcode) == nullptr);
  CHECK_THROWS_AS(Describe({refused}), std::runtime_error);
  CHECK_THROWS_AS(Describe({Op("jump", {{"target", 5}})}), std::runtime_error);
  CHECK_THROWS_AS(Describe({Op("jump", {{"target", -1}})}), std::runtime_error);
  CHECK_THROWS_AS(Describe({Op("wait_frames")}), std::runtime_error);
}

TEST_CASE("Scene inventory retains both flag branches without executing them",
          "[scenes][catalog]") {
  const auto decoded =
      Describe({Op("branch_unless_flag_compares_immediate",
                   {{"flag", 99}, {"immediate", 5}, {"target", 2}}),
                Op("finish_event"), Op("finish_event")});
  REQUIRE(decoded.at("commands").size() == 3);
  REQUIRE(decoded.at("edges").size() == 2);
  const auto& branch = decoded.at("commands").at(0);
  CHECK(branch.at("op") == "branch_unless_flag_compares_immediate");
  CHECK(branch.at("arguments").at("flag") == 99);
  CHECK(branch.at("arguments").at("immediate") == 5);
  CHECK(decoded.at("edges").at(0) ==
        nlohmann::json{{"from", 0}, {"to", 2}, {"kind", "branch"}});
  CHECK(decoded.at("edges").at(1) ==
        nlohmann::json{{"from", 0}, {"to", 1}, {"kind", "next"}});
  CHECK(decoded.at("playback") == "unverified");
  CHECK(decoded.at("preconditions") == "not_established");
}

TEST_CASE("Scene inventory preserves loops, jumps and child threads",
          "[scenes][catalog]") {
  const auto loop =
      Describe({Op("wait_frames"), Op("loop_backward", {{"counter", 1}}),
                Op("finish_event")});
  CHECK(loop.at("commands").size() == 3);
  CHECK(loop.at("edges").at(1) ==
        nlohmann::json{{"from", 1}, {"to", 0}, {"kind", "loop"}});
  const auto thread =
      Describe({Op("start_script_thread", {{"thread", 1}, {"target", 2}}),
                Op("finish_event"), Op("finish_event")});
  CHECK(thread.at("commands").size() == 3);
  CHECK(thread.at("edges").at(0).at("kind") == "parent_thread");
  CHECK(thread.at("edges").at(0).at("to") == 2);
  CHECK(thread.at("edges").at(1).at("kind") == "child_thread");
  const auto backward = Describe({Op("wait_frames"), Op("jump")});
  CHECK(backward.at("commands").size() == 2);
  REQUIRE(backward.at("edges").size() == 2);
  CHECK(backward.at("edges").at(1).at("to") == 0);
}

TEST_CASE("Scene inventory reports dynamic returns and special preconditions",
          "[scenes][catalog]") {
  const auto decoded =
      Describe({Op("run_special_operation"), Op("return_to_saved_address")});
  REQUIRE(decoded.at("unresolved").size() == 2);
  CHECK(decoded.at("unresolved").at(0).at("kind") ==
        "special_operation_preconditions");
  CHECK(decoded.at("unresolved").at(1).at("kind") == "saved_return_cursor");
}

TEST_CASE(
    "Scene inventory links chained events without inventing target validity",
    "[scenes][catalog]") {
  for (const std::int32_t event : {81, 9999}) {
    const auto chained = Describe(
        {Op("load_next_event", {{"event", event}}), Op("finish_event")});
    CHECK(chained.at("commands").at(0).at("operation") == "load_next_event");
    CHECK(chained.at("commands").at(0).at("event_id") == event);
  }
}

TEST_CASE("Scene inventory describes current-zone room handoffs",
          "[scenes][catalog]") {
  const auto decoded = Describe({ChangeRoom(0), Op("finish_event")});
  const auto& command = decoded.at("commands").at(0);
  CHECK(command.at("operation") == "change_room");
  CHECK(command.at("destination") ==
        nlohmann::json{{"zone", 0}, {"room", 21}, {"zone_mode", "current"}});
  CHECK(command.at("entry") == nlohmann::json{{"x", 3},
                                              {"z", 5},
                                              {"surface", 7},
                                              {"facing", 2},
                                              {"entry_step", false},
                                              {"walks_in", false}});
  CHECK(command.at("keep_event") == true);
  CHECK(command.at("zone_music_switch") == false);
  CHECK(command.at("transition") ==
        nlohmann::json{{"effect", 0}, {"speed", 60}});
}

TEST_CASE("Scene inventory preserves explicit cross-zone destinations",
          "[scenes][catalog]") {
  const auto decoded = Describe({ChangeRoom(40), Op("finish_event")});
  CHECK(decoded.at("commands").at(0).at("destination") ==
        nlohmann::json{{"zone", 40}, {"room", 21}, {"zone_mode", "explicit"}});
}

// The catalog reads the event document the store publishes: an edit to its
// JSON changes the scene, and the EVT bytes beside it, which are no script,
// are never decoded.
TEST_CASE("Scene inventory reads an edited event document",
          "[scenes][catalog]") {
  const std::string source = "not an EVT: the catalog never reads it";
  content::EventDocument document{
      .id = "event-0080",
      .origin =
          content::JsonSource{
              .source = "EVENT/0080.EVT",
              .source_sha256 = VS::Core::Sha256Hex(
                  std::as_bytes(std::span(source.data(), source.size())))},
      .script = Program(
          {Op("load_next_event", {{"event", 81}}), Op("finish_event")})};
  const auto original =
      nlohmann::json::parse(content::FormatEventDocument(document));
  for (const std::uint32_t chained : {81U, 82U}) {
    CAPTURE(chained);
    auto edited = original;
    edited["script"]["instructions"][0]["event"] = content::EventId(chained);
    const VS::test_support::ScratchDataRoot root("scene-catalog");
    VS::test_support::PublishEvent(root, edited, source);
    const auto* store = content::DataStore::Get();
    REQUIRE(store != nullptr);
    const auto events = VS::combat_lab::ReadSceneEvents(*store);
    REQUIRE(events.size() == 1);
    const auto& event = events.at(0);
    CHECK(event.at("asset") == "event.gallows-soul");
    CHECK(event.at("event_id") == 80);
    CHECK(event.at("source") == "EVENT/0080.EVT");
    CHECK(event.at("errors") == 0);
    CHECK(event.at("definition").at("commands").at(0).at("event_id") ==
          chained);
  }
}

TEST_CASE("Scene inventory covers every converted event and room",
          "[.assets][disc-scene-inventory]") {
  VS::Content::DataStore::ScopedOverride restore;
  REQUIRE(VS::Content::DataStore::OpenShared("Native\\data").has_value());
  REQUIRE(VS::Content::LoadModuleData() == 0);
  const auto* store = VS::Content::DataStore::Get();
  REQUIRE(store != nullptr);
  const auto catalog = VS::Game::ReadEncounterCatalog(true);
  REQUIRE(catalog.has_value());
  const auto inventory = VS::combat_lab::ReadSceneCatalog(*catalog);
  CHECK(inventory.at("coverage") == "static_scene_inventory");
  CHECK(inventory.at("errors") == 0);
  CheckSceneAssetIdentities(inventory, *store);
  CHECK(inventory == VS::combat_lab::ReadSceneCatalog(*catalog));
}
