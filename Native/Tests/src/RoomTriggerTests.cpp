#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "Content/RoomGameplay.hpp"
#include "Event/RoomTriggers.hpp"
#include "Event/ScriptVmLive.hpp"
#include "Event/ScriptVmLiveState.hpp"
#include "Event/Triggers.hpp"
#include "Event/TriggersLive.hpp"
#include "Input/Controller.hpp"
#include "State/ScriptFlagsLive.hpp"
#include "TestSupport/MpdRooms.hpp"
#include "TestSupport/RoomEvents.hpp"

namespace {
namespace event = VS::Event;
namespace content = VS::Content;
namespace ts = VS::test_support;
using Result = event::RoomTriggerResult;
using Request = event::RoomTriggerRequest;
using Bytes = std::vector<std::uint8_t>;
using Triggers = std::vector<content::RoomTrigger>;
using ts::If;
using ts::Not;
using ts::Trigger;

struct LiveRoomImportFixture {
  std::int16_t transition = event::roomChangeState;
  event::RoomEventLease room = event::LiveRoomScriptSections();
  int load_flag = VS::State::LiveScriptFlag(0xA9);

  LiveRoomImportFixture() { event::roomChangeState = 0; }
  ~LiveRoomImportFixture() {
    event::roomChangeState = transition;
    event::PublishLiveRoomScriptSections(room);
    VS::State::SetLiveScriptFlag(0xA9, load_flag);
  }
  LiveRoomImportFixture(const LiveRoomImportFixture&) = delete;
  LiveRoomImportFixture& operator=(const LiveRoomImportFixture&) = delete;
  LiveRoomImportFixture(LiveRoomImportFixture&&) = delete;
  LiveRoomImportFixture& operator=(LiveRoomImportFixture&&) = delete;
};

class TriggerHost final : public event::RoomTriggerHost,
                          public event::RoomEventSectionHost {
 public:
  event::PlaybackPhase phase = event::PlaybackPhase::kIdle;
  bool direct = false;
  bool entry = false;
  std::int16_t event_id = 123;
  std::array<std::uint8_t, 1024> flags{};
  std::array<std::optional<event::TriggerPlacement>, 32> actors{};
  std::optional<event::TriggerPlacement> gimmick;
  std::optional<int> model = 2;
  std::optional<int> resolved = 2;
  int count = 0;
  int hp = 0;
  int items = 0;
  int height = 0;
  std::uint32_t actor_flags = 0;
  bool retained = false;
  std::vector<std::pair<event::RoomTriggerRefusal, std::size_t>> refusals;
  std::vector<std::tuple<event::EventSource, std::int16_t, bool>> queued;
  std::vector<std::pair<int, std::int16_t>> writes;
  std::vector<int> model_queries;
  std::vector<std::uint16_t> references;
  int item_query = 0;
  std::int16_t room_change = 0;
  bool confirmed = false;
  bool fail_copy = false;
  int actor_releases = 0;
  event::RoomEventLease sections;
  event::RoomEventLease main_script;
  std::vector<event::RoomEventLoadError> section_refusals;

  void Refuse(event::RoomEventLoadError error) override {
    section_refusals.push_back(error);
  }
  event::RoomEventCopy CopySections(
      const event::RoomEventInput& input) override {
    if (fail_copy) {
      return std::unexpected(
          event::RoomEventLoadError{event::RoomEventRefusal::kAllocation, 7});
    }
    return event::RoomEventSections::Copy(input);
  }
  void PublishSections(event::RoomEventLease value) override {
    sections = std::move(value);
  }
  void BindEntryScript(event::RoomEventLease value) override {
    main_script = std::move(value);
  }
  std::int16_t RoomChangeState() override { return room_change; }
  void SetRoomChangeState(std::int16_t state) override { room_change = state; }
  void SetPlaybackPhase(event::PlaybackPhase value) override { phase = value; }
  void SetStartConfirmed(bool value) override { confirmed = value; }
  void SetRoomEntryPending(bool value) override { entry = value; }
  void ReleaseScriptActorControl() override { ++actor_releases; }

  void Refuse(event::RoomTriggerRefusal reason, std::size_t location) override {
    refusals.emplace_back(reason, location);
  }
  event::PlaybackPhase Phase() override { return phase; }
  bool DirectRequest() override { return direct; }
  bool RoomEntryPending() override { return entry; }
  std::int16_t CurrentEventId() override { return event_id; }
  void ConsumeRoomEntry() override { entry = false; }
  void QueueEvent(event::EventSource source, std::int16_t id,
                  bool is_direct) override {
    queued.emplace_back(source, id, is_direct);
    phase = event::PlaybackPhase::kRequested;
    event_id = id;
    direct = is_direct;
  }
  std::uint8_t Flag(int flag) override { return flags.at(flag); }
  void SetFlag(int flag, std::int16_t value) override {
    writes.emplace_back(flag, value);
    if (flag >= 0 && static_cast<std::size_t>(flag) < flags.size()) {
      flags.at(flag) = static_cast<std::uint8_t>(value);
    }
  }
  bool ActorPresent(int actor) override { return actors.at(actor).has_value(); }
  std::optional<int> FindActorByModel(int id) override {
    model_queries.push_back(id);
    return model;
  }
  std::optional<int> ResolveActor(std::uint16_t reference) override {
    references.push_back(reference);
    return resolved;
  }
  std::optional<event::TriggerPlacement> ActorPlacement(int actor) override {
    return actors.at(actor);
  }
  int CountActorsByDisposition(int) override { return count; }
  int ActorHpPercentage(int) override { return hp; }
  std::uint32_t ActorStateFlags(int) override { return actor_flags; }
  bool ActorRetainedAfterDefeat(int) override { return retained; }
  int CountInventoryItem(int item) override {
    item_query = item;
    return items;
  }
  std::optional<event::TriggerPlacement> GimmickPlacement(int) override {
    return gimmick;
  }
  int GimmickSupportHeight(event::TriggerTile) override { return height; }
};

Result Run(TriggerHost& host, const Triggers& triggers,
           event::RoomTriggerContext context = event::TriggerActorPair{}) {
  return event::EvaluateRoomEventTriggers(
      {Request::kActorState, 0, std::move(context)}, triggers, host);
}

// One actor-state trigger of `conditions` for event file 37.
Result Run(TriggerHost& host, content::RoomTriggerCondition condition,
           event::RoomTriggerContext context = event::TriggerActorPair{}) {
  return Run(host, Triggers{Trigger({std::move(condition)})},
             std::move(context));
}

using RefusalAt = std::pair<event::RoomTriggerRefusal, std::size_t>;
}  // namespace

TEST_CASE("Room trigger control requests do not require a section",
          "[room-triggers]") {
  TriggerHost host;
  CHECK(event::EvaluateRoomEventTriggers({Request::kPlaybackStatus}, {},
                                         host) == Result::kNoMatch);
  host.phase = event::PlaybackPhase::kRunning;
  CHECK(event::EvaluateRoomEventTriggers({Request::kPlaybackStatus}, {},
                                         host) == Result::kBusy);
  CHECK(event::EvaluateRoomEventTriggers({Request::kDirectEvent, -1}, {},
                                         host) == Result::kStarted);
  CHECK(host.queued.back() ==
        std::tuple{event::EventSource::kEventFile, std::int16_t{-1}, true});
  CHECK(host.refusals.empty());
}

TEST_CASE("Room entry requests consume the pending entry and preserve its id",
          "[room-triggers]") {
  TriggerHost host;
  host.entry = true;
  host.direct = true;
  host.phase = event::PlaybackPhase::kRunning;
  CHECK(event::EvaluateRoomEventTriggers({Request::kRoomEntry}, {}, host) ==
        Result::kStarted);
  CHECK_FALSE(host.entry);
  CHECK(host.queued.back() == std::tuple{event::EventSource::kRoomEntryScript,
                                         std::int16_t{123}, true});
}

TEST_CASE("Direct playback blocks ordinary triggers before section access",
          "[room-triggers]") {
  TriggerHost host;
  host.phase = event::PlaybackPhase::kLoading;
  host.direct = true;
  CHECK(event::EvaluateRoomEventTriggers({Request::kActorState}, std::nullopt,
                                         host) == Result::kBusy);
  CHECK(host.refusals.empty());
}

TEST_CASE("Room triggers need a loaded room and an empty list matches nothing",
          "[room-triggers]") {
  TriggerHost host;
  CHECK(event::EvaluateRoomEventTriggers({Request::kActorState}, std::nullopt,
                                         host) == Result::kRefused);
  CHECK(host.refusals == std::vector<RefusalAt>{
                             {event::RoomTriggerRefusal::kMissingSection, 0}});
  host.refusals.clear();
  CHECK(Run(host, Triggers{}) == Result::kNoMatch);
  CHECK(host.refusals.empty());
}

TEST_CASE("Room triggers start their event file or door script",
          "[room-triggers]") {
  TriggerHost host;
  const auto run = GENERATE(content::RoomTriggerRun::kDoorScript,
                            content::RoomTriggerRun::kEventFile);
  REQUIRE(Run(host, Triggers{Trigger({}, 12, 8, run)}) == Result::kStarted);
  CHECK(host.queued.front() ==
        std::tuple{run == content::RoomTriggerRun::kDoorScript
                       ? event::EventSource::kDoorScript
                       : event::EventSource::kEventFile,
                   std::int16_t{12}, false});
  CHECK_FALSE(host.direct);
}

TEST_CASE("A holding trigger refuses a target beyond the signed event id",
          "[room-triggers]") {
  TriggerHost host;
  const auto run = GENERATE(content::RoomTriggerRun::kDoorScript,
                            content::RoomTriggerRun::kEventFile);
  CHECK(Run(host, Triggers{Trigger({}, 0x7FFF, 8, run)}) == Result::kStarted);
  CHECK(host.event_id == 0x7FFF);
  host.phase = event::PlaybackPhase::kIdle;
  const Triggers beyond{Trigger({}, 1, 4), Trigger({}, 0x8000, 8, run)};
  CHECK(Run(host, beyond) == Result::kRefused);
  CHECK(host.refusals ==
        std::vector<RefusalAt>{{event::RoomTriggerRefusal::kTarget, 1}});
  host.refusals.clear();
  host.actor_flags = 0x104000;
  CHECK(Run(host, Triggers{Trigger({If(9)}, 0x8000, 8, run)}) ==
        Result::kNoMatch);
  CHECK(host.refusals.empty());
  CHECK(host.queued.size() == 1);
}

TEST_CASE("Unmatched trigger masks do not read their conditions",
          "[room-triggers]") {
  TriggerHost host;
  CHECK(Run(host, Triggers{Trigger({If(0)}, 37, 4)}) == Result::kNoMatch);
  CHECK(host.refusals.empty());
}

TEST_CASE("Room triggers are not limited to the MPD's sixteen records",
          "[room-triggers]") {
  TriggerHost host;
  host.actor_flags = 0x104000;
  Triggers triggers(20, Trigger({If(9)}));
  triggers.push_back(Trigger({}, 99));
  CHECK(Run(host, triggers) == Result::kStarted);
  CHECK(host.event_id == 99);
  CHECK(host.refusals.empty());
}

TEST_CASE("Unknown trigger conditions are refused at their trigger",
          "[room-triggers]") {
  TriggerHost host;
  const auto type = GENERATE(0U, 17U, 255U);
  const bool negated = GENERATE(false, true);
  const content::RoomTriggerCondition condition{
      .type = type, .negated = negated, .arguments = {}};
  CHECK(Run(host, Triggers{Trigger({}, 1, 4), Trigger({condition})}) ==
        Result::kRefused);
  CHECK(host.refusals ==
        std::vector<RefusalAt>{{event::RoomTriggerRefusal::kCondition, 1}});
  CHECK(host.queued.empty());
}

TEST_CASE("Each trigger condition refuses a wrong operand count",
          "[room-triggers]") {
  constexpr std::array<std::size_t, 17> kSizes{0, 3, 5, 4, 3, 4, 5, 5, 3,
                                               1, 5, 6, 5, 5, 7, 4, 3};
  for (std::uint32_t type = 1; type < kSizes.size(); ++type) {
    for (std::size_t count = 0; count <= kSizes[type]; ++count) {
      if (count + 1 == kSizes[type]) {
        continue;
      }
      TriggerHost host;
      CHECK(Run(host, If(type, Bytes(count, 0))) == Result::kRefused);
      CHECK(host.refusals ==
            std::vector<RefusalAt>{
                {event::RoomTriggerRefusal::kConditionOperands, 0}});
      CHECK(host.queued.empty());
    }
  }
}

TEST_CASE("Negation applies to its own condition only", "[room-triggers]") {
  TriggerHost host;
  host.actor_flags = 0x104000;
  CHECK(Run(host, Not(9)) == Result::kStarted);
  host.phase = event::PlaybackPhase::kIdle;
  CHECK(Run(host, Triggers{Trigger({Not(9), If(9)})}) == Result::kNoMatch);
}

TEST_CASE("Actor and tile trigger contexts do not reinterpret one another",
          "[room-triggers]") {
  TriggerHost host;
  const auto pair = If(6, {2, 0x10, 2, 0x10});
  CHECK(Run(host, pair, event::TriggerActorPair{2, 2}) == Result::kStarted);
  CHECK(Run(host, pair, event::TriggerTile{2, 2}) == Result::kNoMatch);
  CHECK(Run(host, pair, std::monostate{}) == Result::kNoMatch);
  const auto tile = If(8, {2, 3});
  CHECK(Run(host, tile, event::TriggerTile{2, 3}) == Result::kStarted);
  CHECK(Run(host, tile, event::TriggerActorPair{2, 3}) == Result::kNoMatch);
}

TEST_CASE("Unresolved actors cannot satisfy a negated actor predicate",
          "[room-triggers]") {
  TriggerHost host;
  host.resolved.reset();
  const auto predicate = GENERATE(Not(7, {0, 0, 0, 0}), Not(13, {0, 0, 0, 0}),
                                  Not(14, {0, 0, 0, 0, 1, 1}), Not(16, {0, 0}));
  CHECK(Run(host, predicate) == Result::kNoMatch);
  CHECK(host.queued.empty());
  CHECK(host.refusals.empty());
}

TEST_CASE("Player tile conditions use exclusive rectangle edges",
          "[room-triggers]") {
  TriggerHost host;
  host.actors[0] = event::TriggerPlacement{{3, 4}, 0, 0};
  CHECK(Run(host, If(1, {3, 4})) == Result::kStarted);
  CHECK(Run(host, If(2, {3, 4, 1, 1})) == Result::kStarted);
  CHECK(Run(host, If(2, {2, 4, 1, 1})) == Result::kNoMatch);
  CHECK(Run(host, If(2, {3, 3, 1, 1})) == Result::kNoMatch);
}

TEST_CASE("Missing placement refuses even a negated position predicate",
          "[room-triggers]") {
  TriggerHost host;
  CHECK(Run(host, Not(1, {0, 0})) == Result::kRefused);
  CHECK(host.refusals ==
        std::vector<RefusalAt>{
            {event::RoomTriggerRefusal::kMissingPlacement, 0}});
  CHECK(host.queued.empty());
}

TEST_CASE("Trigger counters write narrowed values before negation",
          "[room-triggers]") {
  TriggerHost host;
  host.count = 0xFFFF;
  CHECK(Run(host, Not(5, {4, 7, 0})) == Result::kNoMatch);
  CHECK(host.writes == std::vector<std::pair<int, std::int16_t>>{{7, -1}});
}

TEST_CASE("Trigger support height handles the lowest native integer",
          "[room-triggers]") {
  TriggerHost host;
  host.height = std::numeric_limits<int>::min();
  CHECK(Run(host, If(12, {1, 2, 7, 0})) == Result::kStarted);
  CHECK(host.writes == std::vector<std::pair<int, std::int16_t>>{{7, 0}});
}

TEST_CASE("Trigger flag comparisons keep values above the signed-byte boundary",
          "[room-triggers]") {
  TriggerHost host;
  host.flags[0] = 255;
  CHECK(Run(host, If(3, {0x40, 0, 128})) == Result::kNoMatch);
  CHECK(Run(host, If(3, {0x50, 0, 128})) == Result::kStarted);
  host.flags[3] = 255;
  CHECK(Run(host, If(15, {0x20, 0, 3})) == Result::kStarted);
}

TEST_CASE("Actor presence distinguishes direct slots from signed model ids",
          "[room-triggers]") {
  TriggerHost host;
  host.actors[31] = event::TriggerPlacement{};
  CHECK(Run(host, If(4, {31, 0x10})) == Result::kStarted);
  CHECK(host.model_queries.empty());
  CHECK(Run(host, If(4, {0, 0x80})) == Result::kStarted);
  CHECK(host.model_queries == std::vector<int>{-32768});
  host.model.reset();
  CHECK(Run(host, If(4, {7, 0})) == Result::kNoMatch);
}

TEST_CASE("Default trigger context preserves the legacy player pair",
          "[room-triggers]") {
  TriggerHost host;
  host.resolved = 0;
  CHECK(Run(host, If(6, {0, 0x10, 0, 0x10})) == Result::kStarted);
  CHECK(host.references == std::vector<std::uint16_t>{0x1000, 0x1000});
}

TEST_CASE("Resolved actor predicates evaluate health placement and retention",
          "[room-triggers]") {
  TriggerHost host;
  host.hp = 75;
  host.actors[2] = event::TriggerPlacement{{8, 9}, 0, 0};
  host.retained = true;
  CHECK(Run(host, If(7, {2, 0x10, 0, 0})) == Result::kStarted);
  CHECK(Run(host, If(13, {2, 0x10, 8, 9})) == Result::kStarted);
  CHECK(Run(host, If(14, {2, 0x10, 8, 9, 1, 1})) == Result::kStarted);
  CHECK(Run(host, If(16, {2, 0x10})) == Result::kStarted);
  host.retained = false;
  CHECK(Run(host, If(16, {2, 0x10})) == Result::kNoMatch);
}

TEST_CASE(
    "Inventory trigger operands and stored counts retain signed halfwords",
    "[room-triggers]") {
  TriggerHost host;
  host.items = 65535;
  CHECK(Run(host, If(10, {0xFF, 0xFF, 32, 0})) == Result::kStarted);
  CHECK(host.item_query == -1);
  CHECK(host.writes == std::vector<std::pair<int, std::int16_t>>{{32, -1}});
  host.items = 65536;
  CHECK(Run(host, If(10, {1, 0, 0, 0})) == Result::kNoMatch);
}

TEST_CASE("Gimmick trigger position height and facing use source conventions",
          "[room-triggers]") {
  TriggerHost host;
  host.gimmick = event::TriggerPlacement{{3, 4}, -255, 12};
  CHECK(Run(host, If(11, {0, 3, 4, 2, 4})) == Result::kStarted);
  CHECK(Run(host, If(11, {0, 3, 4, 0, 0})) == Result::kStarted);
  CHECK(Run(host, If(11, {0, 3, 4, 3, 4})) == Result::kNoMatch);
  CHECK(Run(host, If(11, {0, 3, 4, 2, 5})) == Result::kNoMatch);
  host.gimmick.reset();
  CHECK(Run(host, If(11, {0, 3, 4, 0, 0})) == Result::kNoMatch);
}

TEST_CASE("Trigger comparisons decode all packed flag index bits",
          "[room-triggers]") {
  TriggerHost host;
  const unsigned left = GENERATE(0U, 63U, 64U, 255U, 256U, 1023U);
  const unsigned right = left ^ 512U;
  host.flags[left] = 201;
  host.flags[right] = 201;
  const auto condition =
      If(15, {static_cast<std::uint8_t>(0x20U | (left >> 6U)),
              static_cast<std::uint8_t>(((left & 63U) << 2U) | (right >> 8U)),
              static_cast<std::uint8_t>(right)});
  CHECK(Run(host, condition) == Result::kStarted);
  host.flags[right] = 200;
  CHECK(Run(host, condition) == Result::kNoMatch);
}

TEST_CASE("Trigger comparison operators preserve equal and unequal boundaries",
          "[room-triggers]") {
  TriggerHost host;
  const auto left = GENERATE(std::uint8_t{0}, std::uint8_t{127},
                             std::uint8_t{128}, std::uint8_t{255});
  const auto right = GENERATE(std::uint8_t{0}, std::uint8_t{127},
                              std::uint8_t{128}, std::uint8_t{255});
  host.flags[0] = left;
  const std::array<bool, 6> expected{left <= right, left >= right,
                                     left == right, left != right,
                                     left<right, left> right};
  for (std::size_t op = 0; op < expected.size(); ++op) {
    const auto result =
        Run(host, If(3, {static_cast<std::uint8_t>(op << 4U), 0, right}));
    CHECK((result == Result::kStarted) == expected[op]);
  }
}

TEST_CASE("A failed trigger can fall through to the next trigger",
          "[room-triggers]") {
  TriggerHost host;
  host.actor_flags = 0x104000;
  CHECK(Run(host, Triggers{Trigger({If(9)}), Trigger({}, 99)}) ==
        Result::kStarted);
  CHECK(host.event_id == 99);
}

TEST_CASE("Trigger masks keep their full halfword before special dispatch",
          "[room-triggers]") {
  TriggerHost host;
  // A fixed uint16_t enum preserves imported masks outside the named requests.
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  const event::RoomTriggerQuery query{static_cast<Request>(0x1FF), 0,
                                      std::monostate{}};
  const Triggers triggers{Trigger({})};
  CHECK(event::EvaluateRoomEventTriggers(query, triggers, host) ==
        Result::kStarted);
}

namespace {

// Checks `program` is present and holds `tags`.
void CheckProgramTags(const event::ScriptProgram* program, const Bytes& tags) {
  REQUIRE(program != nullptr);
  CHECK(ts::ScriptTags(*program) == tags);
}

// Checks the frame style the copied entry script names.
void CheckCopiedFrame(const VS::Menu::FrameDefinition& frame) {
  CHECK(frame.base_vertices == 3);
  CHECK(frame.base_faces == 1);
  CHECK(frame.vertices ==
        std::vector<std::array<std::uint8_t, 2>>{{0, 0}, {255, 0}, {0, 255}});
  CHECK(frame.faces == std::vector<VS::Menu::FrameFace>{{0, 1, 2, 255}});
  CHECK(frame.parts.empty());
}

// Checks the entry program a lease copied keeps the copied script's tags,
// dialog, frame style and vibration.
void CheckCopiedEntryProgram(const event::ScriptProgram* program) {
  REQUIRE(program != nullptr);
  CHECK(ts::ScriptTags(*program) == Bytes{1, 2, 3});
  CHECK(program->dialog == std::vector<VS::Core::String::DialogText>{
                               {{VS::Core::String::DialogOp::kGlyph, 4},
                                {VS::Core::String::DialogOp::kGlyph, 5}}});
  REQUIRE(program->frame_styles[0]);
  CheckCopiedFrame(*program->frame_styles[0]);
  VS::Input::VibrationSteps vibration;
  vibration.motors[0] = {.steps = {{.frames = 1, .level = 7}}, .end_level = 8};
  vibration.motors[1] = {.steps = {{.frames = 2, .level = 9}}, .end_level = 10};
  const VS::Input::VibrationSteps* copied =
      event::ProgramVibration(*program, 0);
  REQUIRE(copied != nullptr);
  CHECK(*copied == vibration);
}

}  // namespace

TEST_CASE("Room event leases own copies of the triggers and script programs",
          "[room-triggers][room-event-sections]") {
  Triggers triggers{Trigger({If(9)}, 5)};
  auto entry = ts::TaggedScript({1, 2, 3});
  entry.text = {{.id = "line", .markup = "45"}};
  entry.frame_styles[0] =
      content::EventFrameShape{.base_vertices = 3,
                               .vertices = {{0, 0}, {255, 0}, {0, 255}},
                               .faces = {{0, 1, 2, 255}},
                               .parts = {}};
  entry.vibrations[0] = content::EventVibration{
      .small_motor = {.steps = {{1, 7}}, .end_level = 8},
      .large_motor = {.steps = {{2, 9}}, .end_level = 10}};
  auto doors = ts::DoorScripts({{9}});
  auto copy = event::RoomEventSections::Copy({triggers, &entry, doors});
  REQUIRE(copy.has_value());
  REQUIRE(*copy);
  triggers.front().target = 6;
  entry.instructions.front().arguments[0] = 0;
  entry.text.front().markup.clear();
  entry.frame_styles[0].reset();
  entry.vibrations[0].reset();
  auto& door = doors.front();
  REQUIRE(door.has_value());
  if (door) door->instructions.front().arguments[0] = 0;
  CHECK(std::ranges::equal((*copy)->Triggers(), Triggers{Trigger({If(9)}, 5)}));
  CheckCopiedEntryProgram((*copy)->EntryProgram());
  CheckProgramTags((*copy)->DoorProgram(0), Bytes{9});
}

TEST_CASE("Door scripts keep one program for each entry",
          "[room-triggers][room-event-sections]") {
  const auto first = ts::TaggedScript({1, 2});
  const auto second = ts::TaggedScript({3});
  const content::RoomDoorScripts doors{std::nullopt, first, first, second};
  const auto copy = event::RoomEventSections::Copy({.door_scripts = doors});
  REQUIRE(copy.has_value());
  REQUIRE(*copy);
  // Entry 4 is past the room's scripts.
  const std::array<Bytes, 5> expected{Bytes{}, Bytes{1, 2}, Bytes{1, 2},
                                      Bytes{3}, Bytes{}};
  for (std::size_t entry = 0; entry < expected.size(); ++entry) {
    CAPTURE(entry);
    const auto* program = (*copy)->DoorProgram(entry);
    if (expected.at(entry).empty()) {
      CHECK(program == nullptr);
      CHECK_FALSE((*copy)->HasDoorScript(entry));
    } else {
      REQUIRE(program != nullptr);
      CHECK(ts::ScriptTags(*program) == expected.at(entry));
      CHECK((*copy)->HasDoorScript(entry));
    }
  }
}

TEST_CASE(
    "Door scripts exceed the MPD's sixteen entries and legacy byte limits",
    "[room-triggers][room-event-sections]") {
  constexpr std::uint8_t kEntries = 20;
  content::RoomDoorScripts doors;
  for (std::uint8_t fill = 0; fill < kEntries; ++fill) {
    doors.emplace_back(ts::ScriptOfInstructions(5000, fill));
  }
  const auto copy = event::RoomEventSections::Copy({.door_scripts = doors});
  REQUIRE(copy.has_value());
  REQUIRE(*copy);
  for (std::uint8_t entry = 0; entry < kEntries; ++entry) {
    CAPTURE(entry);
    const auto* program = (*copy)->DoorProgram(entry);
    REQUIRE(program != nullptr);
    CHECK(ts::ScriptTags(*program) == Bytes(5000, entry));
  }
  CHECK_FALSE((*copy)->HasDoorScript(kEntries));
}

TEST_CASE("Room event leases accept scripts past the legacy VM buffer limit",
          "[room-triggers][room-event-sections]") {
  TriggerHost host;
  const auto script = ts::ScriptOfInstructions(5000);
  const content::RoomDoorScripts doors{script};
  REQUIRE(event::LoadRoomEventSections(
      {.entry_script = &script, .door_scripts = doors}, host));
  REQUIRE(host.sections);
  REQUIRE(host.sections->EntryProgram() != nullptr);
  REQUIRE(host.sections->DoorProgram(0) != nullptr);
  CHECK(ts::ScriptTags(*host.sections->EntryProgram()) == Bytes(5000, 1));
  CHECK(ts::ScriptTags(*host.sections->DoorProgram(0)) == Bytes(5000, 1));
}

TEST_CASE("Room event leases refuse invalid entry and door programs",
          "[room-triggers][room-event-sections]") {
  auto invalid = ts::TaggedScript({1});
  if (GENERATE(false, true)) {
    invalid.instructions.front().opcode = 0xFC;
  } else {
    invalid.instructions.pop_back();
  }
  const auto entry = event::RoomEventSections::Copy({.entry_script = &invalid});
  REQUIRE_FALSE(entry.has_value());
  CHECK(entry.error() ==
        event::RoomEventLoadError{event::RoomEventRefusal::kEntryScript});
  const content::RoomDoorScripts doors{std::nullopt, invalid};
  const auto door = event::RoomEventSections::Copy({.door_scripts = doors});
  REQUIRE_FALSE(door.has_value());
  CHECK(door.error() ==
        event::RoomEventLoadError{event::RoomEventRefusal::kDoorScript, 1});
}

TEST_CASE("A room without events still has an event lease",
          "[room-triggers][room-event-sections]") {
  const auto copy = event::RoomEventSections::Copy({});
  REQUIRE(copy.has_value());
  REQUIRE(*copy);
  CHECK((*copy)->Triggers().empty());
  CHECK((*copy)->EntryProgram() == nullptr);
  CHECK_FALSE((*copy)->HasDoorScript(0));
  const content::RoomDoorScripts absent(3);
  const auto doors = event::RoomEventSections::Copy({.door_scripts = absent});
  REQUIRE(doors.has_value());
  REQUIRE(*doors);
  for (std::size_t entry = 0; entry < 4; ++entry) {
    CHECK_FALSE((*doors)->HasDoorScript(entry));
  }
}

TEST_CASE("Room loading clears its flags except on the first game entry",
          "[room-triggers][room-event-sections]") {
  TriggerHost host;
  host.flags[0xA9] = host.flags[32] = 9;
  const bool first = GENERATE(false, true);
  const auto script = ts::TaggedScript({1, 2, 3});
  auto loaded = event::LoadRoomEventSections(
      {.entry_script = &script, .first_entry = first}, host);
  REQUIRE(loaded.has_value());
  CHECK(*loaded == event::RoomEventLoadResult::kReady);
  CHECK(host.flags[0xA9] == 0);
  CHECK(host.flags[32] == (first ? 9 : 0));
  CHECK(host.writes.size() == (first ? 1 : 33));
  CHECK(host.entry);
  REQUIRE(host.sections);
  CHECK(host.main_script == host.sections);
}

TEST_CASE(
    "Room continuation replaces room sections but retains the main script",
    "[room-triggers][room-event-sections]") {
  TriggerHost host;
  const auto old_script = ts::TaggedScript({11, 12});
  REQUIRE(event::LoadRoomEventSections({.entry_script = &old_script}, host));
  const auto old_main = host.main_script;
  host.room_change = 1;
  host.phase = event::PlaybackPhase::kRunning;
  host.confirmed = true;
  const content::RoomEventScript ignored;
  auto loaded = event::LoadRoomEventSections({.entry_script = &ignored}, host);
  REQUIRE(loaded.has_value());
  CHECK(*loaded == event::RoomEventLoadResult::kContinuingEvent);
  CHECK(std::make_tuple(host.room_change, host.phase, host.confirmed,
                        host.entry) ==
        std::make_tuple(2, event::PlaybackPhase::kRunning, true, true));
  CHECK(host.main_script == old_main);
  CHECK(host.section_refusals.empty());
}

TEST_CASE("Room continuation copies only new triggers and door scripts",
          "[room-triggers][room-event-sections]") {
  TriggerHost host;
  host.room_change = 1;
  const content::RoomEventScript ignored;
  const Triggers triggers{Trigger({}, 5)};
  const auto doors = ts::DoorScripts({{21, 22}});
  const auto loaded =
      event::LoadRoomEventSections({triggers, &ignored, doors, false}, host);
  REQUIRE(loaded.has_value());
  CHECK(*loaded == event::RoomEventLoadResult::kContinuingEvent);
  REQUIRE(host.sections);
  CHECK(host.sections->EntryProgram() == nullptr);
  CHECK(std::ranges::equal(host.sections->Triggers(), triggers));
  REQUIRE(host.sections->DoorProgram(0) != nullptr);
  CHECK(ts::ScriptTags(*host.sections->DoorProgram(0)) == Bytes{21, 22});
}

TEST_CASE(
    "A stopping room transition resets playback only after successful copy",
    "[room-triggers][room-event-sections]") {
  TriggerHost host;
  host.room_change = 3;
  host.phase = event::PlaybackPhase::kRunning;
  host.confirmed = true;
  const auto script = ts::TaggedScript({1});
  REQUIRE(event::LoadRoomEventSections({.entry_script = &script}, host));
  CHECK(host.room_change == 0);
  CHECK(host.phase == event::PlaybackPhase::kIdle);
  CHECK_FALSE(host.confirmed);
  CHECK(host.entry);
}

TEST_CASE("Room section allocation failure preserves every published owner",
          "[room-triggers][room-event-sections]") {
  TriggerHost host;
  const auto old_script = ts::TaggedScript({1});
  REQUIRE(event::LoadRoomEventSections({.entry_script = &old_script}, host));
  const auto old_sections = host.sections;
  const auto old_main = host.main_script;
  host.writes.clear();
  host.room_change = 3;
  host.phase = event::PlaybackPhase::kRunning;
  host.confirmed = true;
  host.fail_copy = true;
  const auto new_doors = ts::DoorScripts({{2, 3}});
  auto loaded = event::LoadRoomEventSections({.door_scripts = new_doors}, host);
  REQUIRE_FALSE(loaded.has_value());
  CHECK(loaded.error() ==
        event::RoomEventLoadError{event::RoomEventRefusal::kAllocation, 7});
  CHECK(host.section_refusals ==
        std::vector<event::RoomEventLoadError>{loaded.error()});
  CHECK(host.sections == old_sections);
  CHECK(host.main_script == old_main);
  CHECK(host.writes.empty());
  CHECK(std::make_tuple(host.room_change, host.phase, host.confirmed,
                        host.entry) ==
        std::make_tuple(3, event::PlaybackPhase::kRunning, true, true));
}

TEST_CASE("Room section program failure cannot look like event continuation",
          "[room-triggers][room-event-sections]") {
  TriggerHost host;
  host.room_change = 1;
  const content::RoomDoorScripts doors{std::nullopt,
                                       content::RoomEventScript{}};
  auto loaded = event::LoadRoomEventSections({.door_scripts = doors}, host);
  REQUIRE_FALSE(loaded.has_value());
  CHECK(loaded.error() ==
        event::RoomEventLoadError{event::RoomEventRefusal::kDoorScript, 1});
  CHECK(host.room_change == 1);
  CHECK_FALSE(host.sections);
  CHECK(host.writes.empty());
  REQUIRE(host.section_refusals.size() == 1);
}

TEST_CASE("An executing door lease survives room replacement and repeated free",
          "[room-triggers][room-event-sections]") {
  TriggerHost host;
  const auto old_doors = ts::DoorScripts({{7, 8, 9}});
  REQUIRE(event::LoadRoomEventSections({.door_scripts = old_doors}, host));
  auto executing = host.sections;
  std::weak_ptr<const event::RoomEventSections> old_owner = executing;
  const auto new_doors = ts::DoorScripts({{10, 11}});
  REQUIRE(event::LoadRoomEventSections({.door_scripts = new_doors}, host));
  REQUIRE(host.sections);
  CHECK(host.sections != executing);
  CheckProgramTags(host.sections->DoorProgram(0), Bytes{10, 11});
  event::FreeRoomEventSections(host);
  event::FreeRoomEventSections(host);
  CHECK_FALSE(host.sections);
  CHECK_FALSE(old_owner.expired());
  CheckProgramTags(executing->DoorProgram(0), Bytes{7, 8, 9});
  executing.reset();
  CHECK(old_owner.expired());
}

TEST_CASE("Room section copying permits input borrowed from the previous owner",
          "[room-triggers][room-event-sections]") {
  TriggerHost host;
  const Triggers triggers{Trigger({}, 5), Trigger({If(9)}, 6)};
  REQUIRE(event::LoadRoomEventSections({.triggers = triggers}, host));
  std::weak_ptr<const event::RoomEventSections> old_owner = host.sections;
  const auto borrowed = host.sections->Triggers();
  REQUIRE(event::LoadRoomEventSections({.triggers = borrowed}, host));
  CHECK(old_owner.expired());
  REQUIRE(host.sections);
  CHECK(std::ranges::equal(host.sections->Triggers(), triggers));
}

TEST_CASE(
    "Freeing room sections preserves the separately retained entry script",
    "[room-triggers][room-event-sections]") {
  TriggerHost host;
  const auto script = ts::TaggedScript({1, 2});
  REQUIRE(event::LoadRoomEventSections({.entry_script = &script}, host));
  host.room_change = 3;
  event::FreeRoomEventSections(host);
  CHECK_FALSE(host.sections);
  CHECK(host.actor_releases == 1);
  REQUIRE(host.main_script);
  REQUIRE(host.main_script->EntryProgram() != nullptr);
  CHECK(ts::ScriptTags(*host.main_script->EntryProgram()) == Bytes{1, 2});
  CHECK(host.entry);
  event::ReleaseZoneEventResources();
  CHECK(ts::ScriptTags(*host.main_script->EntryProgram()) == Bytes{1, 2});
}

TEST_CASE(
    "Empty room loading clears entry presence but retains the main script",
    "[room-triggers][room-event-sections]") {
  TriggerHost host;
  const auto script = ts::TaggedScript({1, 2});
  REQUIRE(event::LoadRoomEventSections({.entry_script = &script}, host));
  const auto main = host.main_script;
  REQUIRE(event::LoadRoomEventSections({}, host));
  REQUIRE(host.sections);
  CHECK(host.sections != main);
  CHECK(host.sections->Triggers().empty());
  CHECK(host.sections->EntryProgram() == nullptr);
  CHECK_FALSE(host.entry);
  CHECK(host.main_script == main);
  CheckProgramTags(host.main_script->EntryProgram(), Bytes{1, 2});
}

TEST_CASE("Live room import refuses invalid programs before publishing",
          "[room-triggers][room-event-sections][room-event-failure]") {
  const LiveRoomImportFixture fixture;
  const content::RoomEventScript invalid;
  const content::RoomDoorScripts doors{invalid};
  const std::array inputs{event::RoomEventInput{.entry_script = &invalid},
                          event::RoomEventInput{.door_scripts = doors}};
  const std::array reasons{event::RoomEventRefusal::kEntryScript,
                           event::RoomEventRefusal::kDoorScript};
  for (std::size_t index = 0; index < inputs.size(); ++index) {
    const auto loaded = event::LoadLiveRoomEventSections(inputs[index]);
    REQUIRE_FALSE(loaded);
    CHECK(loaded.error() == event::RoomEventLoadError{reasons[index]});
    CHECK(event::LiveRoomScriptSections() == fixture.room);
    CHECK(VS::State::LiveScriptFlag(0xA9) == fixture.load_flag);
    CHECK(event::roomChangeState == 0);
  }
}

TEST_CASE("Live continuation does not refuse or consume unused entry data",
          "[room-triggers][room-event-sections][room-event-failure]") {
  const LiveRoomImportFixture fixture;
  const content::RoomEventScript unused;
  event::roomChangeState = 1;
  const auto loaded = event::LoadLiveRoomEventSections(
      {.entry_script = &unused, .first_entry = true});
  REQUIRE(loaded);
  CHECK(*loaded == event::RoomEventLoadResult::kContinuingEvent);
  CHECK(event::roomChangeState == 2);
}

namespace {

Bytes BytesOf(std::span<const std::byte> bytes) {
  Bytes values;
  std::ranges::transform(
      bytes, std::back_inserter(values),
      [](std::byte value) { return std::to_integer<std::uint8_t>(value); });
  return values;
}

// The disc door section's script at `entry`: from its table offset to the
// next greater offset or the section's end. Empty for an entry whose offset
// is 0 or the section's end, which name no script.
Bytes DiscDoorScript(const Bytes& section, std::size_t entry) {
  constexpr std::size_t kTableEntries = 16;
  const auto half = [&section](std::size_t at) -> std::size_t {
    return section[at] | (static_cast<std::size_t>(section[at + 1]) << 8U);
  };
  const std::size_t offset = half(entry * 2);
  if (offset == 0 || offset >= section.size()) return {};
  std::size_t end = section.size();
  for (std::size_t other = 0; other < kTableEntries; ++other) {
    const std::size_t next = half(other * 2);
    if (next > offset && next < end) end = next;
  }
  return {section.begin() + static_cast<std::ptrdiff_t>(offset),
          section.begin() + static_cast<std::ptrdiff_t>(end)};
}

// Checks `frame` matches `reference`, part by part.
void CheckFrameStyle(const VS::Menu::FrameDefinition& frame,
                     const VS::Menu::FrameDefinition& reference) {
  CHECK(frame.base_vertices == reference.base_vertices);
  CHECK(frame.base_faces == reference.base_faces);
  CHECK(frame.vertices == reference.vertices);
  CHECK(frame.faces == reference.faces);
  REQUIRE(frame.parts.size() == reference.parts.size());
  for (std::size_t index = 0; index < frame.parts.size(); ++index) {
    const auto& part = frame.parts[index];
    const auto& other = reference.parts[index];
    CHECK(std::tie(part.start_edge, part.resume_edge, part.first_vertex,
                   part.vertex_count, part.first_face, part.face_count) ==
          std::tie(other.start_edge, other.resume_edge, other.first_vertex,
                   other.vertex_count, other.first_face, other.face_count));
  }
}

void CheckScriptProgram(const event::ScriptProgram* actual,
                        const content::RoomEventScript& script) {
  REQUIRE(actual != nullptr);
  const auto expected = event::MakeScriptProgram(script, "disc script");
  REQUIRE(expected);
  CHECK(actual->commands == (*expected)->commands);
  CHECK(actual->dialog == (*expected)->dialog);
  CHECK(actual->vibrations == (*expected)->vibrations);
  for (std::size_t style = 0; style < actual->frame_styles.size(); ++style) {
    CAPTURE(style);
    const auto& frame = actual->frame_styles[style];
    const auto& reference = (*expected)->frame_styles[style];
    REQUIRE(frame.has_value() == reference.has_value());
    if (frame && reference) CheckFrameStyle(*frame, *reference);
  }
}

// Checks each door entry's program against the disc section and returns how
// many entries have a script.
std::size_t CheckDoorScripts(const event::RoomEventSections& lease,
                             const content::MpdFile& file,
                             std::size_t entries) {
  const Bytes section = BytesOf(file.door_scripts);
  std::size_t present = 0;
  for (std::size_t entry = 0; entry < entries; ++entry) {
    CAPTURE(entry);
    const Bytes script = DiscDoorScript(section, entry);
    if (script.empty()) {
      CHECK(lease.DoorProgram(entry) == nullptr);
      CHECK_FALSE(lease.HasDoorScript(entry));
      continue;
    }
    const auto decoded = content::DecodeEventScriptBytes(
        std::as_bytes(std::span(script)), "disc door script");
    REQUIRE(decoded);
    CheckScriptProgram(lease.DoorProgram(entry), decoded->script);
    CHECK(lease.HasDoorScript(entry));
    ++present;
  }
  CHECK_FALSE(lease.HasDoorScript(entries));
  return present;
}

struct LeaseCounts {
  std::size_t rooms = 0;
  std::size_t rooms_with_doors = 0;
  std::size_t door_scripts = 0;
  std::size_t door_triggers = 0;
};

void CheckRoomLease(const ts::ExtractedRoom& room, LeaseCounts& counts) {
  CAPTURE(room.name);
  const auto decoded =
      content::DecodeRoomGameplay(room.file, ts::ExtractedBackgroundIds());
  if (!decoded) {
    FAIL_CHECK(decoded.error());
    return;
  }
  const content::RoomGameplay& records = decoded->records;
  const auto& entry = records.entry_script;
  const auto lease =
      event::RoomEventSections::Copy({.triggers = records.triggers,
                                      .entry_script = entry ? &*entry : nullptr,
                                      .door_scripts = records.door_scripts});
  if (!lease || !*lease) {
    FAIL_CHECK("the room's events have no lease");
    return;
  }
  ++counts.rooms;
  CHECK(std::ranges::equal((*lease)->Triggers(), records.triggers));
  if (room.file.entry_script.empty()) {
    CHECK((*lease)->EntryProgram() == nullptr);
  } else {
    const auto script = content::DecodeEventScriptBytes(room.file.entry_script,
                                                        "disc entry script");
    REQUIRE(script);
    CheckScriptProgram((*lease)->EntryProgram(), script->script);
  }
  const std::size_t present =
      CheckDoorScripts(**lease, room.file, records.door_scripts.size());
  counts.rooms_with_doors += present == 0 ? 0 : 1;
  counts.door_scripts += present;
  for (const auto& trigger : records.triggers) {
    if (trigger.run != content::RoomTriggerRun::kDoorScript) continue;
    ++counts.door_triggers;
    CHECK((*lease)->HasDoorScript(trigger.target));
  }
}

}  // namespace

TEST_CASE("Extracted rooms' event leases hold the disc's triggers and scripts",
          "[room-triggers][room-event-sections][extract]") {
  if (ts::ExtractedRooms().empty()) {
    SKIP("Extracted Native/data is unavailable");
  }
  LeaseCounts counts;
  for (const auto& room : ts::ExtractedRooms()) {
    CheckRoomLease(room, counts);
  }
  CAPTURE(counts.rooms, counts.rooms_with_doors, counts.door_scripts,
          counts.door_triggers);
  CHECK(counts.rooms == 512);
  CHECK(counts.rooms_with_doors == 201);
  // Two of the entries name the script another entry also names.
  CHECK(counts.door_scripts == 317);
  // Each names a door entry that has a script, so no disc trigger reaches an
  // entry without one.
  CHECK(counts.door_triggers == 494);
}
