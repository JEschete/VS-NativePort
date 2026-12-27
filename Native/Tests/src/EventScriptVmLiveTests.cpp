#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Battle/Hud.hpp"
#include "Content/CdDriveLive.hpp"
#include "Content/DataStore.hpp"
#include "Content/DiscQueue.hpp"
#include "Content/DiscReaderLive.hpp"
#include "Content/EventScript.hpp"
#include "Content/ModuleData.hpp"
#include "Core/Log.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Event/InterpolationCurveLive.hpp"
#include "Event/RoomTriggerEntryLive.hpp"
#include "Event/ScriptAudio.hpp"
#include "Event/ScriptControlOpcodes.hpp"
#include "Event/ScriptEffectCommandsLive.hpp"
#include "Event/ScriptProgram.hpp"
#include "Event/ScriptRoomCommands.hpp"
#include "Event/ScriptScreenCommands.hpp"
#include "Event/ScriptSplashCommands.hpp"
#include "Event/ScriptVmLive.hpp"
#include "Event/ScriptVmLiveState.hpp"
#include "Event/Triggers.hpp"
#include "Event/TriggersLive.hpp"
#include "Field/BackgroundLive.hpp"
#include "Field/BackgroundLiveState.hpp"
#include "Field/CameraLiveState.hpp"
#include "Field/EnvironmentLive.hpp"
#include "Field/TransitionsLive.hpp"
#include "Input/Controller.hpp"
#include "Input/ControllerLive.hpp"
#include "Render/Display.hpp"
#include "Render/Frame.hpp"
#include "Render/GimImagesLive.hpp"
#include "Render/PaletteAnimationLive.hpp"
#include "Render/Render.hpp"
#include "Render/RoomDrawLive.hpp"
#include "Render/TexturePagesLive.hpp"
#include "Render/UiPacketsLive.hpp"
#include "Render/UiPrimitives.hpp"
#include "State/SceneTimerLive.hpp"
#include "State/ScriptFlagsLive.hpp"
#include "State/Timers.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/PublishedEvents.hpp"
#include "TestSupport/RoomEvents.hpp"
#include "TestSupport/ScratchDataRoot.hpp"
#include "TestSupport/ScriptCommands.hpp"
#include "TestSupport/ScriptOpcodes.hpp"
#include "TestSupport/ScriptSources.hpp"
#include "nlohmann/json.hpp"

using VS::Legacy::ClearOTagR;

namespace {
namespace event = VS::Event;
namespace test_support = VS::test_support;
namespace content = VS::Content;
using Bytes = std::vector<std::uint8_t>;
using Handler = event::ScriptOpcode;
using VS::test_support::NormalOpcodes;
using VS::test_support::SkipOpcodes;

struct ControlEntry {
  std::uint32_t address;
  Handler handler;
};

constexpr auto kControlEntries = std::to_array<ControlEntry>({
    {0x800B66E4, VS::Event::ScriptNoOperation},
    {0x800B66EC, VS::Event::ScriptYieldFrame},
    {0x800BB474, VS::Event::CommandWaitFrames},
    {0x800BB4CC, VS::Event::CommandSetTickSpeed},
    {0x800BB504, VS::Event::CommandWaitScriptContext},
    {0x800BB554, VS::Event::CommandStartScriptContext},
    {0x800BB5A4, VS::Event::CommandStopScriptContext},
    {0x800B8BC4, VS::Event::ScriptCacheFlagValue},
    {0x800B8BF8, VS::Event::ScriptBranchOnCachedFlag},
    {0x800B8C54, VS::Event::ScriptSetLoopCounter},
    {0x800B8C7C, VS::Event::ScriptLoopBackward},
    {0x800B8D50, VS::Event::ScriptApplyImmediateFlagOperation},
    {0x800B8EDC, VS::Event::ScriptApplyFlagPairOperation},
    {0x800B88D4, VS::Event::ScriptBranchOnFlagImmediate},
    {0x800B8A10, VS::Event::ScriptBranchOnFlagPair},
    {0x800B8B5C, VS::Event::ScriptJumpForward},
    {0x800B8B90, VS::Event::ScriptJumpForward},
    {0x800B8CE8, VS::Event::ScriptJumpForward},
    {0x800B8D1C, VS::Event::ScriptJumpForward},
    {0x800B8C44, VS::Event::ScriptReturnToSavedAddress},
    {0x800B9170, VS::Event::ScriptStoreInventoryItemPresence},
    {0x800B9254, VS::Event::ScriptStoreButtonState},
    {0x800B6744, VS::Event::ScriptBeginSkippableCutscene},
    {0x800B6868, VS::Event::ScriptEndCutsceneAndJump},
    {0x800B68C4, VS::Event::ScriptEndCutscene},
    {0x800B6FB0, VS::Event::ScriptWaitForButtonAndYield},
    {0x800B96B0, VS::Event::ScriptWaitForButtonOrTimeout},
    {0x800B94D8, VS::Event::ScriptConfigureTimer},
    {0x800B9724, VS::Event::ScriptConfigureEasingCurve},
    {0x800B66A8, VS::Event::ScriptReportInvalidOpcode},
    {0x800B66F4, VS::Event::ScriptWaitForEventFile},
    {0x800BB5AC, VS::Event::CommandLoadNextEvent},
    {0x800BB604, VS::Event::CommandFinishEvent},
    {0x800BB028, VS::Event::CommandSpecialOperation},
});

// Whether the playback or the skip table runs `handler` for some opcode.
bool Registered(Handler handler) {
  for (const auto dispatch :
       {event::ScriptDispatch::kNormal, event::ScriptDispatch::kSkip}) {
    if (std::ranges::contains(event::RegisteredScriptOpcodes(dispatch),
                              handler)) {
      return true;
    }
  }
  return false;
}

// The splash opcodes still queue their GIM reads, so the disc queue is reset
// and restored with the rest of the VM state.
struct LiveVmFixture {
  std::array<VS::Content::DiscQueueSlot, 32> slots{};
  VS::Content::DiscRequestCounts counts = VS::Content::discRequestCounts;
  VS::Content::DiscDrive drive = VS::Content::discDriveState;
  event::ScriptExecution execution = event::LiveScriptExecution();
  int tick_speed = VS::State::tickSpeed;
  std::uint8_t phase = event::playbackPhase;
  std::uint8_t confirmed = event::isStartConfirmed;
  std::int16_t chained = event::isChainedEventLoaded;
  std::uint32_t pressed = VS::Input::LiveControllerState().buttons.pressed;
  std::uint32_t previous = VS::Input::LiveControllerState().buttons.previous;
  VS::State::SceneTimer timer = VS::State::sceneTimer;
  char timer_hud = VS::Battle::lowerScreenUiState;
  std::int16_t event_id = event::eventId;
  std::uint16_t event_source = event::eventSource;
  char direct_event = event::isDirectEventRequest;

  LiveVmFixture() {
    std::ranges::copy(VS::Content::discRequestSlots, slots.begin());
    event::RestoreLiveScriptOpcodes();
    content::InitializeLiveDiscQueue();
    VS::Content::discDriveState = {};
    VS::Content::discDriveState.state = VS::Content::DiscDriveState::kIdle;
    event::ResetLiveScriptRuntime();
  }
  ~LiveVmFixture() {
    event::ResetLiveScriptRuntime();
    std::ranges::copy(slots, VS::Content::discRequestSlots.begin());
    VS::Content::discRequestCounts = counts;
    VS::Content::discDriveState = drive;
    event::RestoreLiveScriptOpcodes();
    event::LiveScriptExecution() = execution;
    VS::State::tickSpeed = tick_speed;
    event::playbackPhase = phase;
    event::isStartConfirmed = confirmed;
    event::isChainedEventLoaded = chained;
    VS::Input::LiveControllerState().buttons.pressed = pressed;
    VS::Input::LiveControllerState().buttons.previous = previous;
    VS::State::sceneTimer = timer;
    VS::Battle::lowerScreenUiState = timer_hud;
    event::eventId = event_id;
    event::eventSource = event_source;
    event::isDirectEventRequest = direct_event;
  }
  LiveVmFixture(const LiveVmFixture&) = delete;
  LiveVmFixture& operator=(const LiveVmFixture&) = delete;
  LiveVmFixture(LiveVmFixture&&) = delete;
  LiveVmFixture& operator=(LiveVmFixture&&) = delete;
};

struct SceneLogCapture {
  std::vector<std::string> commands;
  std::vector<std::string> results;
  VS::Core::LogObserver previous;
  VS::Core::LogLevel console;

  explicit SceneLogCapture(bool enabled = true)
      : console(VS::Core::SetConsoleLogLevel(VS::Core::LogLevel::Warn)) {
    VS::Core::SetLogLevel(enabled ? VS::Core::LogLevel::Debug
                                  : VS::Core::LogLevel::Off);
    VS::Core::SetLogChannels("");
    previous = VS::Core::SetLogObserver([this](const VS::Core::LogRecord& row) {
      if (row.channel == "event-command") commands.emplace_back(row.message);
      if (row.channel == "event-result") results.emplace_back(row.message);
    });
  }
  ~SceneLogCapture() {
    VS::Core::SetLogObserver(std::move(previous));
    VS::Core::SetConsoleLogLevel(console);
    VS::Core::SetLogLevel(VS::Core::LogLevel::Info);
    VS::Core::SetLogChannels("");
  }
  SceneLogCapture(const SceneLogCapture&) = delete;
  SceneLogCapture& operator=(const SceneLogCapture&) = delete;
  SceneLogCapture(SceneLogCapture&&) = delete;
  SceneLogCapture& operator=(SceneLogCapture&&) = delete;
};

void CheckTracePairs(const SceneLogCapture& capture, std::size_t count) {
  REQUIRE(capture.commands.size() == count);
  REQUIRE(capture.results.size() == count);
  std::vector<std::uint64_t> commands;
  std::vector<std::uint64_t> results;
  for (std::size_t index = 0; index < count; ++index) {
    commands.push_back(nlohmann::json::parse(capture.commands[index])
                           .at("command")
                           .get<std::uint64_t>());
    results.push_back(nlohmann::json::parse(capture.results[index])
                          .at("command")
                          .get<std::uint64_t>());
  }
  std::ranges::sort(results);
  CHECK(commands == results);
  CHECK(std::ranges::adjacent_find(commands) == commands.end());
}

void CheckDispatchCommands(const SceneLogCapture& capture,
                           event::ScriptLocation start, bool skip) {
  const std::array<std::string, 3> names{"set_tick_speed", "jump",
                                         "stop_script_thread"};
  for (std::size_t index = 0; index < capture.commands.size(); ++index) {
    const auto command = nlohmann::json::parse(capture.commands[index]);
    CHECK(command.at("schema") == 3);
    CHECK(command.at("event") == 80);
    CHECK(command.at("source") == 1);
    CHECK(command.at("region") == "event_script");
    CHECK(command.at("index") == index);
    CHECK(command.at("generation") == start.generation);
    CHECK(command.at("skip_state") == (skip ? 2 : 0));
    CHECK(command.at("op") == names.at(index));
  }
}

void CheckDispatchTrace(const SceneLogCapture& capture,
                        event::ScriptLocation start, bool skip) {
  CheckTracePairs(capture, 3);
  CheckDispatchCommands(capture, start, skip);
  CHECK(nlohmann::json::parse(capture.commands[1]).at("arguments") ==
        nlohmann::json({{"target", 2}}));
  const auto jump = nlohmann::json::parse(capture.results[1]);
  CHECK(jump.at("flow") == "branch");
  CHECK(jump.at("index") == 2);
}

void CheckNestedTrace(const SceneLogCapture& capture) {
  CheckTracePairs(capture, 3);
  const auto outer = nlohmann::json::parse(capture.commands[0]);
  const auto inner = nlohmann::json::parse(capture.commands[1]);
  CHECK(outer.at("thread") == 0);
  CHECK(inner.at("thread") == 1);
  CHECK(nlohmann::json::parse(capture.results[0]).at("command") ==
        inner.at("command"));
  CHECK(nlohmann::json::parse(capture.results[1]).at("command") ==
        outer.at("command"));
}

struct FlagDifferentialFixture {
  std::array<std::uint8_t, VS::State::kScriptFlagCount> saved{};
  FlagDifferentialFixture() {
    for (std::size_t flag = 0; flag < saved.size(); ++flag) {
      saved[flag] = VS::State::LiveScriptFlag(static_cast<int>(flag));
    }
  }
  ~FlagDifferentialFixture() {
    for (std::size_t flag = 0; flag < saved.size(); ++flag) {
      VS::State::SetLiveScriptFlag(static_cast<int>(flag), saved[flag]);
    }
  }
};

struct FlagComparison {
  int first = 0;
  int second = 0;
  std::uint8_t left = 0;
  std::uint8_t right = 0;
  std::uint8_t operation = 0;
  bool pair = false;
};

std::array<std::uint8_t, 4> FlagCommand(const FlagComparison& sample,
                                        std::uint8_t opcode) {
  return {
      opcode, static_cast<std::uint8_t>(sample.operation | (sample.first >> 6)),
      static_cast<std::uint8_t>(((sample.first & 63) << 2) |
                                (sample.pair ? sample.second >> 8 : 0)),
      sample.pair ? static_cast<std::uint8_t>(sample.second) : sample.right};
}

void InitializeFlagSample(const FlagComparison& sample) {
  VS::State::SetLiveScriptFlag(sample.first, sample.left);
  if (sample.pair) {
    VS::State::SetLiveScriptFlag(sample.second, sample.right);
  }
}

void AddResultDigest(std::uint64_t& digest, std::uint32_t value);

std::array<std::uint8_t, 2> FrozenFlagResult(const FlagComparison& sample) {
  const int first = VS::State::LiveScriptFlag(sample.first);
  const auto second = VS::State::LiveScriptFlag(sample.second);
  const int operand = sample.pair ? second : sample.right;
  const int difference = first - operand;
  const std::array<int, 10> results{first + operand,
                                    first - operand,
                                    first * operand,
                                    operand == 0 ? -1 : first / operand,
                                    operand == 0 ? first : first % operand,
                                    first & operand,
                                    first | operand,
                                    operand,
                                    difference < 0 ? -difference : difference,
                                    operand};
  const auto operation = static_cast<std::size_t>(sample.operation >> 4);
  const bool supported = operation < (sample.pair ? 10 : 8);
  const auto result =
      static_cast<std::uint8_t>(supported ? results[operation] : first);
  const auto other =
      sample.pair && operation == 9 ? static_cast<std::uint8_t>(first) : second;
  return {result, sample.first == sample.second ? result : other};
}

bool CompareFrozenFlagOperation(
    const FlagComparison& sample, int mutation = 0,
    std::array<std::uint64_t, 2>* fingerprints = nullptr) {
  auto command = FlagCommand(sample, sample.pair ? 0x51 : 0x50);
  InitializeFlagSample(sample);
  const auto expected = FrozenFlagResult(sample);
  const auto first = expected[0];
  const auto second = expected[1];
  if (mutation == 1) command[1] ^= 0x10;
  if (mutation == 2) command[2] ^= 4;
  if (mutation == 3) ++command[3];
  const event::ScriptInstruction instruction{
      test_support::CommandFromBytes(command), {}, 0};
  const auto result = sample.pair ? event::ScriptApplyFlagPairOperation(
                                        instruction, event::LiveScriptVm())
                                  : event::ScriptApplyImmediateFlagOperation(
                                        instruction, event::LiveScriptVm());
  if (fingerprints != nullptr) {
    const auto expected_value =
        static_cast<std::uint32_t>(first) |
        (sample.pair ? static_cast<std::uint32_t>(second) << 8 : 0);
    const auto native_value =
        static_cast<std::uint32_t>(VS::State::LiveScriptFlag(sample.first)) |
        (sample.pair ? static_cast<std::uint32_t>(
                           VS::State::LiveScriptFlag(sample.second))
                           << 8
                     : 0);
    AddResultDigest((*fingerprints)[0], expected_value);
    AddResultDigest((*fingerprints)[1], native_value);
  }
  return result.kind == event::ScriptFlowKind::kAdvance &&
         VS::State::LiveScriptFlag(sample.first) == first &&
         VS::State::LiveScriptFlag(sample.second) == second;
}

std::uint32_t NextFlagSample(std::uint32_t& state) {
  state ^= state << 13;
  state ^= state >> 17;
  state ^= state << 5;
  return state;
}

void CompareFlagCorpus(bool pair) {
  FlagDifferentialFixture fixture;
  std::array<std::uint64_t, 2> fingerprints{0xCBF29CE484222325,
                                            0xCBF29CE484222325};
  std::uint32_t random = 0xF1A670;
  for (std::uint8_t operation = 0; operation < 16; ++operation) {
    for (int iteration = 0; iteration < 2048; ++iteration) {
      const int first = iteration & 1023;
      const int second = (iteration & 1) == 0 ? first : (iteration * 13) & 1023;
      const auto left = static_cast<std::uint8_t>(NextFlagSample(random));
      auto right = static_cast<std::uint8_t>(NextFlagSample(random));
      if ((operation == 3 || operation == 4) &&
          (right == 0 || (pair && first == second && left == 0))) {
        right = 1;
      }
      REQUIRE(CompareFrozenFlagOperation(
          {first, second, left, right,
           static_cast<std::uint8_t>(operation << 4), pair},
          0, &fingerprints));
    }
  }
  CHECK(fingerprints[0] == fingerprints[1]);
  CHECK(fingerprints[0] == (pair ? 0x593182F1F2B16919 : 0x41C1AFD9493A9DAF));
}

bool FrozenFlagBranchHolds(const FlagComparison& sample) {
  const int left = VS::State::LiveScriptFlag(sample.first);
  const int right =
      sample.pair ? VS::State::LiveScriptFlag(sample.second) : sample.right;
  const std::array<bool, 7> holds{
      left <= right,           left >= right,
      left == right,           left != right,
      left<right, left> right, !sample.pair && (left & right) != 0};
  const auto operation = static_cast<std::size_t>(sample.operation >> 4);
  return operation < holds.size() && holds[operation];
}

bool CompareFrozenFlagBranch(
    const FlagComparison& sample, std::int16_t displacement, int mutation = 0,
    std::array<std::uint64_t, 2>* fingerprints = nullptr) {
  std::array<std::uint8_t, 6> command{};
  std::ranges::copy(FlagCommand(sample, sample.pair ? 0x41 : 0x40),
                    command.begin());
  command[4] = static_cast<std::uint8_t>(displacement);
  command[5] =
      static_cast<std::uint8_t>(static_cast<std::uint16_t>(displacement) >> 8);
  InitializeFlagSample(sample);
  const bool expected_jump = !FrozenFlagBranchHolds(sample);
  const auto expected_flow =
      expected_jump ? event::ScriptFlow::Branch(displacement)
                    : event::ScriptFlow::Of(event::ScriptFlowKind::kAdvance);
  if (mutation == 1) command[1] ^= 0x10;
  if (mutation == 2) ++command[4];
  if (mutation == 3) command[3] ^= 0x80;
  const event::ScriptInstruction instruction{
      test_support::CommandFromBytes(command), {}, 0};
  const auto native = sample.pair ? event::ScriptBranchOnFlagPair(
                                        instruction, event::LiveScriptVm())
                                  : event::ScriptBranchOnFlagImmediate(
                                        instruction, event::LiveScriptVm());
  if (fingerprints != nullptr) {
    const auto expected_offset =
        static_cast<std::uint16_t>(expected_jump ? displacement : 0);
    const bool native_jump = native.kind == event::ScriptFlowKind::kBranch;
    AddResultDigest((*fingerprints)[0],
                    static_cast<std::uint32_t>(expected_jump) |
                        (static_cast<std::uint32_t>(expected_offset) << 16));
    AddResultDigest((*fingerprints)[1],
                    static_cast<std::uint32_t>(native_jump) |
                        (static_cast<std::uint32_t>(static_cast<std::uint16_t>(
                             native_jump ? native.index : 0))
                         << 16));
  }
  return native == expected_flow;
}

void CompareFlagBranchCorpus(bool pair) {
  FlagDifferentialFixture fixture;
  std::array<std::uint64_t, 2> fingerprints{0xCBF29CE484222325,
                                            0xCBF29CE484222325};
  std::uint32_t random = 0xB8A10;
  for (std::uint8_t operation = 0; operation < 16; ++operation) {
    for (int iteration = 0; iteration < 2048; ++iteration) {
      const int first = iteration & 1023;
      const int second = (iteration & 1) == 0 ? first : (iteration * 13) & 1023;
      REQUIRE(CompareFrozenFlagBranch(
          {first, second, static_cast<std::uint8_t>(NextFlagSample(random)),
           static_cast<std::uint8_t>(NextFlagSample(random)),
           static_cast<std::uint8_t>(operation << 4), pair},
          static_cast<std::int16_t>((iteration & 63) - 32), 0, &fingerprints));
    }
  }
  CHECK(fingerprints[0] == fingerprints[1]);
  CHECK(fingerprints[0] == (pair ? 0xC89571B1A7F86BCD : 0xE1BCD4375C206433));
}

void AddResultDigest(std::uint64_t& digest, std::uint32_t value) {
  for (int byte = 0; byte < 4; ++byte) {
    digest ^= static_cast<std::uint8_t>(value >> (byte * 8));
    digest *= 0x100000001B3;
  }
}

int WaitResultCode(event::ScriptFlow flow) {
  switch (flow.kind) {
    case event::ScriptFlowKind::kAdvance:
      return 0;
    case event::ScriptFlowKind::kHold:
      return 1;
    case event::ScriptFlowKind::kAdvanceAndYield:
      return 4;
    default:
      return -1;
  }
}

struct ButtonWaitSample {
  std::uint8_t mask = 0;
  std::uint8_t duration = 0;
  std::int16_t remaining = 0;
  std::uint32_t buttons = 0;
  int thread = 0;
  bool timeout = false;
};

struct ButtonWaitExpected {
  int code = 0;
  std::int16_t wait = 0;
  std::uint32_t buttons = 0;
};

bool CompareFrozenEasing(std::uint8_t operand,
                         std::array<std::uint64_t, 2>& fingerprints,
                         std::uint8_t mutation = 0) {
  std::array<std::uint8_t, 2> command{0x5F, operand};
  auto& host = event::LiveScriptVm();
  for (int slot = 0; slot < event::kCustomEasingCurveCount; ++slot) {
    host.SetCustomEasingCurve(slot, {.family = 3, .power = -4});
  }
  const int original = 0;
  std::array<std::uint16_t, event::kCustomEasingCurveCount> expected{};
  expected.fill(0xFC03);
  const auto power = static_cast<std::uint8_t>(
      (operand & 8) != 0 ? (operand & 7) | 0xF8 : operand & 7);
  expected[operand >> 6] = static_cast<std::uint16_t>(
      ((operand >> 4) & 3) | (static_cast<std::uint16_t>(power) << 8));
  command[1] ^= mutation;
  const auto native = event::ScriptConfigureEasingCurve(
      {test_support::CommandFromBytes(command), {}, 0}, host);
  AddResultDigest(fingerprints[0], static_cast<std::uint32_t>(original));
  AddResultDigest(fingerprints[1],
                  static_cast<std::uint32_t>(WaitResultCode(native)));
  bool equal = original == WaitResultCode(native);
  for (int slot = 0; slot < event::kCustomEasingCurveCount; ++slot) {
    const auto curve = host.CustomEasingCurve(slot);
    const auto value = static_cast<std::uint16_t>(
        curve.family |
        (static_cast<std::uint16_t>(static_cast<std::uint8_t>(curve.power))
         << 8));
    const auto original_value = expected[static_cast<std::size_t>(slot)];
    AddResultDigest(fingerprints[0], original_value);
    AddResultDigest(fingerprints[1], value);
    equal = equal && original_value == value;
  }
  return equal;
}

ButtonWaitExpected FrozenButtonWaitResult(const ButtonWaitSample& sample) {
  ButtonWaitExpected result{1, sample.remaining, sample.buttons};
  const bool pressed = (sample.buttons & sample.mask) != 0;
  if (!sample.timeout) {
    result.code = pressed ? 4 : 1;
  } else if (sample.remaining == 0) {
    result.wait = sample.duration;
  } else {
    result.wait = static_cast<std::int16_t>(
        static_cast<std::uint16_t>(sample.remaining) - 1);
    if (pressed || result.wait <= 0) {
      result = {0, 0, 0};
    }
  }
  return result;
}

bool CompareFrozenButtonWait(const ButtonWaitSample& sample,
                             std::array<std::uint64_t, 2>& fingerprints,
                             int mutation = 0) {
  const auto opcode = static_cast<std::uint8_t>(sample.timeout ? 0x5E : 0x15);
  std::array<std::uint8_t, 3> command{opcode, sample.mask, sample.duration};
  const auto expected = FrozenButtonWaitResult(sample);
  const auto original = expected.code;
  const auto expected_wait = expected.wait;
  const auto expected_buttons = expected.buttons;
  auto& wait_frames = event::LiveScriptExecution().wait_frames.at(
      static_cast<std::size_t>(sample.thread));
  wait_frames = sample.remaining;
  VS::Input::LiveControllerState().buttons.pressed = sample.buttons;
  if (mutation == 1) command[1] ^= 4;
  if (mutation == 2) ++wait_frames;
  const event::ScriptInstruction instruction{
      test_support::CommandFromBytes(command), {}, sample.thread};
  const auto native = sample.timeout ? event::ScriptWaitForButtonOrTimeout(
                                           instruction, event::LiveScriptVm())
                                     : event::ScriptWaitForButtonAndYield(
                                           instruction, event::LiveScriptVm());
  const auto result = WaitResultCode(native);
  const auto wait = wait_frames;
  if (mutation == 3)
    VS::Input::LiveControllerState().buttons.pressed = sample.buttons;
  const auto buttons = VS::Input::LiveControllerState().buttons.pressed;
  AddResultDigest(fingerprints[0], static_cast<std::uint32_t>(original));
  AddResultDigest(fingerprints[0], static_cast<std::uint16_t>(expected_wait));
  AddResultDigest(fingerprints[0], expected_buttons);
  AddResultDigest(fingerprints[1], static_cast<std::uint32_t>(result));
  AddResultDigest(fingerprints[1], static_cast<std::uint16_t>(wait));
  AddResultDigest(fingerprints[1], buttons);
  return original == result && wait == expected_wait &&
         buttons == expected_buttons;
}

bool CompareFrozenCachedBranch(
    std::uint8_t value, std::uint8_t operand,
    std::array<std::uint64_t, 2>* fingerprints = nullptr, int mutation = 0) {
  const int flag = value * 4 + (operand & 3);
  VS::State::SetLiveScriptFlag(flag, value);
  const std::array<std::uint8_t, 3> cache{0x46, static_cast<std::uint8_t>(flag),
                                          static_cast<std::uint8_t>(flag >> 8)};
  const auto expected_cache = value;
  const auto displacement = static_cast<std::int16_t>((operand & 63) - 32);
  std::array<std::uint8_t, 4> command{
      0x47, operand, static_cast<std::uint8_t>(displacement),
      static_cast<std::uint8_t>(static_cast<std::uint16_t>(displacement) >> 8)};
  const bool expected_jump = value == operand;
  const auto expected_flow =
      expected_jump ? event::ScriptFlow::Branch(displacement)
                    : event::ScriptFlow::Of(event::ScriptFlowKind::kAdvance);
  const auto native_cache = event::ScriptCacheFlagValue(
      {test_support::CommandFromBytes(cache), {}, 0}, event::LiveScriptVm());
  if (mutation == 1) {
    event::LiveScriptVm().SetCachedFlag(static_cast<std::int8_t>(value ^ 0x80));
  }
  if (mutation == 2) command[1] ^= 0x80;
  if (mutation == 3) ++command[2];
  const auto native = event::ScriptBranchOnCachedFlag(
      {test_support::CommandFromBytes(command), {}, 0}, event::LiveScriptVm());
  if (fingerprints != nullptr) {
    const auto expected_offset =
        static_cast<std::uint16_t>(expected_jump ? displacement : 0);
    const bool native_jump = native.kind == event::ScriptFlowKind::kBranch;
    const auto native_offset =
        static_cast<std::uint16_t>(native_jump ? native.index : 0);
    const auto native_value =
        static_cast<std::uint8_t>(event::LiveScriptVm().CachedFlag());
    AddResultDigest((*fingerprints)[0],
                    expected_cache |
                        (static_cast<std::uint32_t>(expected_jump) << 8) |
                        (static_cast<std::uint32_t>(expected_offset) << 16));
    AddResultDigest((*fingerprints)[1],
                    native_value |
                        (static_cast<std::uint32_t>(native_jump) << 8) |
                        (static_cast<std::uint32_t>(native_offset) << 16));
  }
  return native_cache.kind == event::ScriptFlowKind::kAdvance &&
         static_cast<std::uint8_t>(event::LiveScriptVm().CachedFlag()) ==
             expected_cache &&
         native == expected_flow;
}

bool CompareFrozenLoop(std::uint8_t counter, std::uint8_t value, bool setting,
                       int mutation = 0,
                       std::array<std::uint64_t, 2>* fingerprints = nullptr) {
  auto& host = event::LiveScriptVm();
  for (int index = 0; index < event::kLoopCounterCount; ++index) {
    host.SetLoopCounter(index, 0x55);
  }
  if (!setting && counter != 0xFF) {
    host.SetLoopCounter(counter, value);
  }
  const auto opcode = static_cast<std::uint8_t>(setting ? 0x49 : 0x4A);
  std::array<std::uint8_t, 4> command{opcode, counter};
  const auto displacement = static_cast<std::int16_t>((value & 63) - 31);
  const auto target = static_cast<std::int16_t>(-displacement);
  command[2] = setting ? value : static_cast<std::uint8_t>(target);
  command[3] =
      static_cast<std::uint8_t>(static_cast<std::uint16_t>(target) >> 8);
  std::array<std::uint8_t, event::kLoopCounterCount> expected{};
  expected.fill(0x55);
  if (counter != 0xFF) {
    expected[counter] = setting ? value : static_cast<std::uint8_t>(value - 1);
  }
  const bool expected_jump =
      !setting && (counter == 0xFF || expected[counter] != 0);
  const auto expected_flow =
      expected_jump ? event::ScriptFlow::Branch(target)
                    : event::ScriptFlow::Of(event::ScriptFlowKind::kAdvance);
  if (mutation == 1) command[1] ^= 1;
  if (mutation == 2) ++command[2];
  if (mutation == 3 && counter != 0xFF) {
    host.SetLoopCounter(counter, static_cast<std::uint8_t>(value + 1));
  }
  const event::ScriptInstruction instruction{
      test_support::CommandFromBytes(command), {}, 0};
  const auto native = setting ? event::ScriptSetLoopCounter(instruction, host)
                              : event::ScriptLoopBackward(instruction, host);
  if (fingerprints != nullptr) {
    const auto expected_offset =
        static_cast<std::uint16_t>(expected_jump ? target : 0);
    const bool native_jump = native.kind == event::ScriptFlowKind::kBranch;
    AddResultDigest((*fingerprints)[0],
                    static_cast<std::uint32_t>(expected_jump) |
                        (static_cast<std::uint32_t>(expected_offset) << 16));
    AddResultDigest((*fingerprints)[1],
                    static_cast<std::uint32_t>(native_jump) |
                        (static_cast<std::uint32_t>(static_cast<std::uint16_t>(
                             native_jump ? native.index : 0))
                         << 16));
    for (int index = 0; index < event::kLoopCounterCount; ++index) {
      AddResultDigest((*fingerprints)[0],
                      expected[static_cast<std::size_t>(index)]);
      AddResultDigest((*fingerprints)[1], host.LoopCounter(index));
    }
  }
  if (native != expected_flow) {
    return false;
  }
  for (int index = 0; index < event::kLoopCounterCount; ++index) {
    if (expected[static_cast<std::size_t>(index)] != host.LoopCounter(index)) {
      return false;
    }
  }
  return true;
}

void CompareLoopCorpus(bool setting) {
  const LiveVmFixture fixture;
  std::array<std::uint64_t, 2> fingerprints{0xCBF29CE484222325,
                                            0xCBF29CE484222325};
  for (int index = 0; index <= event::kLoopCounterCount; ++index) {
    const auto counter = static_cast<std::uint8_t>(
        index == event::kLoopCounterCount ? 0xFF : index);
    for (int value = 0; value < 256; ++value) {
      CAPTURE(setting, counter, value);
      REQUIRE(CompareFrozenLoop(counter, static_cast<std::uint8_t>(value),
                                setting, 0, &fingerprints));
    }
  }
  CHECK(fingerprints[0] == fingerprints[1]);
  CHECK(fingerprints[0] == (setting ? 0x79BC34873972BB25 : 0xDF9CCA1BC970DBA5));
}

struct LiveRoomFixture {
  LiveVmFixture vm;
  std::int16_t change = event::roomChangeState;
  std::int16_t entry = event::hasRoomEntryScript;
  std::array<std::uint8_t, 32> flags{};
  std::uint8_t loading = VS::State::LiveScriptFlag(0xA9);

  LiveRoomFixture() {
    for (std::size_t index = 0; index < flags.size(); ++index) {
      flags[index] = VS::State::LiveScriptFlag(32 + static_cast<int>(index));
    }
    event::roomChangeState = 0;
    event::hasRoomEntryScript = 0;
  }
  ~LiveRoomFixture() {
    event::roomChangeState = change;
    event::hasRoomEntryScript = entry;
    for (std::size_t index = 0; index < flags.size(); ++index) {
      VS::State::SetLiveScriptFlag(32 + static_cast<int>(index), flags[index]);
    }
    VS::State::SetLiveScriptFlag(0xA9, loading);
  }
  LiveRoomFixture(const LiveRoomFixture&) = delete;
  LiveRoomFixture& operator=(const LiveRoomFixture&) = delete;
  LiveRoomFixture(LiveRoomFixture&&) = delete;
  LiveRoomFixture& operator=(LiveRoomFixture&&) = delete;
};

using Command = event::ScriptCommand;

// The command `bytes` decode to (an original instruction), placed in opcode
// slot `slot` so a test can bind its handler there.
Command InSlot(std::uint8_t slot, std::initializer_list<std::uint8_t> bytes) {
  Command command = test_support::CommandFromBytes(bytes);
  command.opcode = slot;
  return command;
}

// A command in opcode slot `slot` with no arguments.
Command Slot(std::uint8_t slot) { return {.opcode = slot}; }

event::ScriptLocation MountScript(
    std::vector<Command> commands,
    std::weak_ptr<const event::ScriptProgram>* lifetime = nullptr) {
  return test_support::MountLiveEventScript(std::move(commands), lifetime);
}

// The mounted event script is still generation `generation`.
void CheckMountedGeneration(std::uint64_t generation) {
  const auto source =
      event::LeaseLiveScriptSource(event::ScriptRegion::kEventScript);
  REQUIRE(source);
  CHECK(source->Generation() == generation);
}

// The mounted event script is the generation `generation` of a program whose
// tagged wait commands carry `tags` (TestSupport/RoomEvents.hpp).
void CheckMountedTags(const Bytes& tags, std::uint64_t generation) {
  CheckMountedGeneration(generation);
  const auto source =
      event::LeaseLiveScriptSource(event::ScriptRegion::kEventScript);
  REQUIRE(source);
  REQUIRE(source->Program() != nullptr);
  CHECK(test_support::ScriptTags(*source->Program()) == tags);
}

std::array<event::ScriptLocation, 2> observed{};
int observations = 0;

event::ScriptFlow ObserveJump(const event::ScriptInstruction& instruction,
                              event::ScriptVmHost& host) {
  observed.at(static_cast<std::size_t>(observations++)) = instruction.location;
  return event::ScriptJumpForward(instruction, host);
}

event::ScriptFlow ObserveStop(const event::ScriptInstruction& instruction,
                              event::ScriptVmHost& host) {
  observed.at(static_cast<std::size_t>(observations++)) = instruction.location;
  return event::CommandStopScriptContext(instruction, host);
}

event::ScriptLocation PrepareTraceDispatch(bool skip) {
  const auto start =
      MountScript({test_support::CommandFromBytes({0xF1, 4}),
                   test_support::CommandFromBytes({0x42, 2, 0}), Slot(0xF6)});
  event::eventId = 80;
  event::eventSource = 1;
  event::LiveScriptExecution().skip =
      static_cast<event::CutsceneSkip>(skip ? 2 : 0);
  event::LiveScriptExecution().skip_forced = false;
  VS::Input::LiveControllerState().buttons.pressed = 0;
  VS::State::tickSpeed = 2;
  for (event::ScriptOpcodeTable* handlers :
       {&NormalOpcodes(), &SkipOpcodes()}) {
    (*handlers)[0xF1] = event::CommandSetTickSpeed;
    (*handlers)[0x42] = event::ScriptJumpForward;
    (*handlers)[0xF6] = event::CommandStopScriptContext;
  }
  event::LiveScriptVm().SetThreadCursor(0, start);
  return start;
}

// A malformed branch: the jump leaves every mounted script.
event::ScriptFlow MalformedJump(const event::ScriptInstruction&,
                                event::ScriptVmHost&) {
  return event::ScriptFlow::Branch(0x4000);
}

event::ScriptFlow NoOperationSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::ScriptNoOperation(instruction, host);
}

event::ScriptFlow YieldSlotBridge(const event::ScriptInstruction& instruction,
                                  event::ScriptVmHost& host) {
  return VS::Event::ScriptYieldFrame(instruction, host);
}

event::ScriptFlow WaitSlotBridge(const event::ScriptInstruction& instruction,
                                 event::ScriptVmHost& host) {
  return VS::Event::CommandWaitFrames(instruction, host);
}

event::ScriptFlow TickSlotBridge(const event::ScriptInstruction& instruction,
                                 event::ScriptVmHost& host) {
  return VS::Event::CommandSetTickSpeed(instruction, host);
}

event::ScriptFlow StartContextSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::CommandStartScriptContext(instruction, host);
}

event::ScriptFlow WaitContextSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::CommandWaitScriptContext(instruction, host);
}

event::ScriptFlow StopContextSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::CommandStopScriptContext(instruction, host);
}

event::ScriptFlow CacheSlotBridge(const event::ScriptInstruction& instruction,
                                  event::ScriptVmHost& host) {
  return VS::Event::ScriptCacheFlagValue(instruction, host);
}

event::ScriptFlow CachedBranchSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::ScriptBranchOnCachedFlag(instruction, host);
}

event::ScriptFlow SetLoopSlotBridge(const event::ScriptInstruction& instruction,
                                    event::ScriptVmHost& host) {
  return VS::Event::ScriptSetLoopCounter(instruction, host);
}

event::ScriptFlow LoopBackSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::ScriptLoopBackward(instruction, host);
}

event::ScriptFlow ImmediateFlagSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::ScriptApplyImmediateFlagOperation(instruction, host);
}

event::ScriptFlow PairFlagSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::ScriptApplyFlagPairOperation(instruction, host);
}

event::ScriptFlow ImmediateBranchSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::ScriptBranchOnFlagImmediate(instruction, host);
}

event::ScriptFlow PairBranchSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::ScriptBranchOnFlagPair(instruction, host);
}

event::ScriptFlow NativeJumpSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::ScriptJumpForward(instruction, host);
}

event::ScriptFlow NativeReturnSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::ScriptReturnToSavedAddress(instruction, host);
}

event::ScriptFlow ButtonStoreSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::ScriptStoreButtonState(instruction, host);
}

event::ScriptFlow BeginCutsceneSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::ScriptBeginSkippableCutscene(instruction, host);
}

event::ScriptFlow EndCutsceneJumpSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::ScriptEndCutsceneAndJump(instruction, host);
}

event::ScriptFlow EndCutsceneSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::ScriptEndCutscene(instruction, host);
}

event::ScriptFlow ButtonYieldSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::ScriptWaitForButtonAndYield(instruction, host);
}

event::ScriptFlow ButtonTimeoutSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::ScriptWaitForButtonOrTimeout(instruction, host);
}

event::ScriptFlow TimerConfigSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::ScriptConfigureTimer(instruction, host);
}

event::ScriptFlow EasingConfigSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::ScriptConfigureEasingCurve(instruction, host);
}

event::ScriptFlow InvalidOpcodeSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::ScriptReportInvalidOpcode(instruction, host);
}

event::ScriptFlow FileWaitSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::ScriptWaitForEventFile(instruction, host);
}

event::ScriptFlow LoadEventSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::CommandLoadNextEvent(instruction, host);
}

event::ScriptFlow FinishEventSlotBridge(
    const event::ScriptInstruction& instruction, event::ScriptVmHost& host) {
  return VS::Event::CommandFinishEvent(instruction, host);
}

event::ScriptFlow SpecialSlotBridge(const event::ScriptInstruction& instruction,
                                    event::ScriptVmHost& host) {
  return VS::Event::CommandSpecialOperation(instruction, host);
}

void BindLiveSpecialSlot(bool guarded, int skip) {
  SkipOpcodes()[0xE9] = NormalOpcodes()[0xE9] =
      guarded ? SpecialSlotBridge : VS::Event::CommandSpecialOperation;
  SkipOpcodes()[0xE6] = NormalOpcodes()[0xE6] =
      VS::Event::CommandStopScriptContext;
  event::LiveScriptExecution().skip = static_cast<event::CutsceneSkip>(skip);
}

void CheckLiveSpecialSelector(bool guarded, int skip, std::uint8_t selector) {
  const LiveVmFixture fixture;
  const auto start =
      MountScript({InSlot(0xE9, {0xB7, selector, 255}), Slot(0xE6)});
  BindLiveSpecialSlot(guarded, skip);
  event::LiveScriptExecution().skip_forced = false;
  auto& host = event::LiveScriptVm();
  host.SetThreadCursor(0, start);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK_FALSE(host.ThreadCursor(0).Present());
  CHECK(host.SkipForced() == (selector == 2));
}

void CheckLiveSpecialTimer(bool guarded, int skip) {
  const LiveVmFixture fixture;
  const auto start = MountScript(
      {InSlot(0xE9, {0xB7, 8, 1}), InSlot(0xE9, {0xB7, 8, 0}), Slot(0xE6)});
  BindLiveSpecialSlot(guarded, skip);
  VS::State::sceneTimer = {
      .mode = 2,
      .paused_mode = 0,
      .reset_scope = 3,
      .time = {.frames = 12, .seconds = 3, .minutes = 4, .hours = 5}};
  VS::Battle::lowerScreenUiState = 1;
  auto& host = event::LiveScriptVm();
  host.SetThreadCursor(0, start);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK_FALSE(host.ThreadCursor(0).Present());
  CHECK(VS::State::sceneTimer.mode == 2);
  CHECK(VS::State::sceneTimer.paused_mode == 2);
  CHECK(VS::State::sceneTimer.time.seconds == 3);
  CHECK(VS::Battle::lowerScreenUiState == 1);
}

void CheckLiveSpecialDiscard(bool guarded, int skip) {
  const LiveVmFixture fixture;
  const auto start = MountScript({InSlot(0xE9, {0xB7, 6, 0}), Slot(0xE6)});
  BindLiveSpecialSlot(guarded, skip);
  auto& host = event::LiveScriptVm();
  REQUIRE(host.AllocateChainedEventBuffer());
  host.SetChainedEventLoaded(true);
  host.SetThreadCursor(0, start);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK_FALSE(host.ThreadCursor(0).Present());
  CHECK(host.EventFile() == event::EventFileStatus::kNone);
  CHECK(host.ChainedEventLoaded());
  CHECK_FALSE(host.AdoptChainedEvent());
  // The freed chained buffer can be allocated again.
  CHECK(host.AllocateChainedEventBuffer());
  CheckMountedGeneration(start.generation);
}

// Without an event file the wait advances at once, including after a load
// the data store refused (the live load is synchronous).
void CheckLiveFileWait(bool guarded, int skip, bool refused_load) {
  const LiveVmFixture fixture;
  const content::DataStore::ScopedOverride no_data;
  const auto start =
      MountScript({Slot(0xE9), InSlot(0xE3, {0xF1, 4}), Slot(0xE6)});
  SkipOpcodes()[0xE9] = NormalOpcodes()[0xE9] =
      guarded ? FileWaitSlotBridge : VS::Event::ScriptWaitForEventFile;
  SkipOpcodes()[0xE3] = NormalOpcodes()[0xE3] = VS::Event::CommandSetTickSpeed;
  SkipOpcodes()[0xE6] = NormalOpcodes()[0xE6] =
      VS::Event::CommandStopScriptContext;
  event::LiveScriptExecution().skip = static_cast<event::CutsceneSkip>(skip);
  VS::State::tickSpeed = 2;
  auto& host = event::LiveScriptVm();
  if (refused_load) {
    CHECK_FALSE(host.QueueEventFileLoad(0, event::EventBuffer::kScript));
  }
  CHECK(host.EventFile() == event::EventFileStatus::kNone);
  host.SetThreadCursor(0, start);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK_FALSE(host.ThreadCursor(0).Present());
  CHECK(VS::State::tickSpeed == 4);
  CheckMountedGeneration(start.generation);
}

void CheckLiveChainedLoad(bool guarded, int skip) {
  const LiveVmFixture fixture;
  const content::DataStore::ScopedOverride no_data;
  const auto start = MountScript({InSlot(0xE9, {0xF7, 1, 0}), Slot(0xE6)});
  SkipOpcodes()[0xE9] = NormalOpcodes()[0xE9] =
      guarded ? LoadEventSlotBridge : VS::Event::CommandLoadNextEvent;
  SkipOpcodes()[0xE6] = NormalOpcodes()[0xE6] =
      VS::Event::CommandStopScriptContext;
  event::LiveScriptExecution().skip = static_cast<event::CutsceneSkip>(skip);
  auto& host = event::LiveScriptVm();
  host.SetEventId(5);
  host.SetThreadCursor(0, start);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK_FALSE(host.ThreadCursor(0).Present());
  CHECK(host.EventId() == 5);
  CHECK_FALSE(host.ChainedEventLoaded());
  CHECK(host.EventFile() == event::EventFileStatus::kNone);
  CHECK_FALSE(host.AdoptChainedEvent());
  // The refused load freed the chained buffer it allocated.
  CHECK(host.AllocateChainedEventBuffer());
  CheckMountedGeneration(start.generation);
}

void CheckLiveFinishEvent(bool guarded, int skip) {
  const LiveVmFixture fixture;
  const auto start = MountScript({Slot(0xE9)});
  SkipOpcodes()[0xE9] = NormalOpcodes()[0xE9] =
      guarded ? FinishEventSlotBridge : VS::Event::CommandFinishEvent;
  event::LiveScriptExecution().skip = static_cast<event::CutsceneSkip>(skip);
  VS::State::tickSpeed = 4;
  auto& host = event::LiveScriptVm();
  host.SetThreadCursor(0, start);
  CHECK(event::ExecuteLiveScriptThread(0));
  CHECK(VS::State::tickSpeed == 2);
  CHECK(host.ThreadCursor(0) == start);
}

void CheckLiveEasingConfiguration(bool guarded, int skip) {
  const LiveVmFixture fixture;
  SkipOpcodes()[0xE9] = NormalOpcodes()[0xE9] =
      guarded ? EasingConfigSlotBridge : VS::Event::ScriptConfigureEasingCurve;
  SkipOpcodes()[0xE6] = NormalOpcodes()[0xE6] =
      VS::Event::CommandStopScriptContext;
  auto& host = event::LiveScriptVm();
  for (int operand = 0; operand < 256; ++operand) {
    for (int slot = 0; slot < event::kCustomEasingCurveCount; ++slot) {
      host.SetCustomEasingCurve(slot, {.family = 3, .power = -4});
    }
    const auto start = MountScript(
        {InSlot(0xE9, {0x5F, static_cast<std::uint8_t>(operand)}), Slot(0xE6)});
    event::LiveScriptExecution().skip = static_cast<event::CutsceneSkip>(skip);
    host.SetThreadCursor(0, start);
    CHECK_FALSE(event::ExecuteLiveScriptThread(0));
    CHECK_FALSE(host.ThreadCursor(0).Present());
    for (int slot = 0; slot < event::kCustomEasingCurveCount; ++slot) {
      const int power = operand & 15;
      const event::EasingCurve expected =
          slot == (operand >> 6)
              ? event::EasingCurve{.family = static_cast<std::uint8_t>(
                                       (operand >> 4) & 3),
                                   .power = static_cast<std::int8_t>(
                                       power >= 8 ? power - 16 : power)}
              : event::EasingCurve{.family = 3, .power = -4};
      CHECK(host.CustomEasingCurve(slot) == expected);
    }
  }
}

struct TimerConfigScenario {
  std::uint8_t mode = 0;
  std::uint8_t scope = 0;
  std::uint32_t time = 0;
  bool reset = false;
  bool guarded = false;
  int skip = 0;
};

VS::State::SceneTimer ExpectedTimerConfiguration(TimerConfigScenario scenario,
                                                 bool valid,
                                                 event::ScriptVmHost& host) {
  auto expected = VS::State::sceneTimer;
  if (scenario.reset) {
    expected.mode = 0;
    expected.time = {};
  } else if (valid) {
    expected.mode =
        static_cast<std::uint8_t>(host.SceneTimerModes()[scenario.mode]);
    expected.reset_scope =
        static_cast<std::uint16_t>(host.SceneTimerScopes()[scenario.scope]);
    expected.time = expected.mode == VS::State::kSceneTimerCountsUp
                        ? VS::State::SceneTime{}
                        : VS::State::UnpackSceneTime(
                              static_cast<std::int32_t>(scenario.time));
  }
  return expected;
}

void CheckTimerFlags(event::ScriptVmHost& host, VS::State::SceneTime time) {
  CHECK(host.Flag(0xA0) == static_cast<std::uint8_t>(time.frames));
  CHECK(host.Flag(0xA1) == static_cast<std::uint8_t>(time.seconds));
  CHECK(host.Flag(0xA2) == static_cast<std::uint8_t>(time.minutes));
  CHECK(host.Flag(0xA3) == static_cast<std::uint8_t>(time.hours));
}

void CheckLiveTimerConfiguration(TimerConfigScenario scenario) {
  const LiveVmFixture fixture;
  const FlagDifferentialFixture flags;
  const auto start = MountScript(
      {InSlot(0xE9, {0x5A, static_cast<std::uint8_t>(scenario.reset ? 0 : 1),
                     scenario.scope, scenario.mode,
                     static_cast<std::uint8_t>(scenario.time >> 24),
                     static_cast<std::uint8_t>(scenario.time >> 16),
                     static_cast<std::uint8_t>(scenario.time >> 8)}),
       Slot(0xE6)});
  SkipOpcodes()[0xE9] = NormalOpcodes()[0xE9] =
      scenario.guarded ? TimerConfigSlotBridge
                       : VS::Event::ScriptConfigureTimer;
  SkipOpcodes()[0xE6] = NormalOpcodes()[0xE6] =
      VS::Event::CommandStopScriptContext;
  event::LiveScriptExecution().skip =
      static_cast<event::CutsceneSkip>(scenario.skip);
  VS::State::sceneTimer = {
      .mode = 2,
      .paused_mode = 1,
      .reset_scope = 0x1234,
      .time = {.frames = 12, .seconds = 3, .minutes = 4, .hours = 5}};
  VS::Battle::lowerScreenUiState = 1;
  auto& host = event::LiveScriptVm();
  const bool valid = scenario.mode < host.SceneTimerModes().size() &&
                     scenario.scope < host.SceneTimerScopes().size();
  const auto expected = ExpectedTimerConfiguration(scenario, valid, host);
  host.SetThreadCursor(0, start);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK_FALSE(host.ThreadCursor(0).Present());
  CHECK(VS::State::sceneTimer == expected);
  CHECK(VS::Battle::lowerScreenUiState == (scenario.reset ? 0 : 1));
  if (scenario.reset || valid) {
    CheckTimerFlags(host, expected.time);
  }
}

void CheckTimerConfigurationMatrix(bool guarded, int skip) {
  for (const std::uint32_t time : {0U, 0x01234500U, 0x81234500U, 0xFFFFFF00U}) {
    for (int mode = 0; mode < 2; ++mode) {
      for (int scope = 0; scope < 4; ++scope) {
        CheckLiveTimerConfiguration({static_cast<std::uint8_t>(mode),
                                     static_cast<std::uint8_t>(scope), time,
                                     false, guarded, skip});
      }
    }
  }
}

void CheckLiveButtonWait(ButtonWaitSample sample, bool guarded, int skip) {
  const LiveVmFixture fixture;
  const auto opcode = static_cast<std::uint8_t>(sample.timeout ? 0x5E : 0x15);
  const auto start = MountScript(
      {InSlot(0xE9, {opcode, sample.mask, sample.duration}), Slot(0xE6)});
  const Handler handler =
      sample.timeout ? (guarded ? ButtonTimeoutSlotBridge
                                : VS::Event::ScriptWaitForButtonOrTimeout)
                     : (guarded ? ButtonYieldSlotBridge
                                : VS::Event::ScriptWaitForButtonAndYield);
  SkipOpcodes()[0xE9] = NormalOpcodes()[0xE9] = handler;
  SkipOpcodes()[0xE6] = NormalOpcodes()[0xE6] =
      VS::Event::CommandStopScriptContext;
  event::LiveScriptExecution().skip = static_cast<event::CutsceneSkip>(skip);
  auto& host = event::LiveScriptVm();
  host.SetWaitFrames(sample.thread, sample.remaining);
  VS::Input::LiveControllerState().buttons.pressed = sample.buttons;
  host.SetThreadCursor(sample.thread, start);
  const auto expected = FrozenButtonWaitResult(sample);
  CHECK_FALSE(event::ExecuteLiveScriptThread(sample.thread));
  CHECK(host.WaitFrames(sample.thread) == expected.wait);
  CHECK(VS::Input::LiveControllerState().buttons.pressed == expected.buttons);
  CHECK(host.ThreadCursor(sample.thread) ==
        (expected.code == 0
             ? event::ScriptLocation{}
             : event::ScriptLocation{start.region, expected.code == 4 ? 1U : 0U,
                                     start.generation}));
}

void CheckLiveYieldMasks(bool guarded, int skip) {
  for (const int mask : {0, 1, 2, 4, 127, 128, 255}) {
    for (const int buttons : {0, 1, 4, 128, 255}) {
      CheckLiveButtonWait(
          {static_cast<std::uint8_t>(mask), 0xE6, 17,
           0xA5CD0000U | static_cast<std::uint32_t>(buttons), mask & 3, false},
          guarded, skip);
    }
  }
}

void CheckLiveTimeoutCounters(bool guarded, int skip, int thread) {
  for (const int remaining : {0, 1, 2, 3, 32767, -1, -32768}) {
    for (const bool pressed : {false, true}) {
      for (const std::uint8_t duration : {0, 3, 255}) {
        CheckLiveButtonWait({4, duration, static_cast<std::int16_t>(remaining),
                             0xA5CD0000U | (pressed ? 4U : 0U), thread, true},
                            guarded, skip);
      }
    }
  }
}

void CheckLiveCutsceneBegin(bool guarded, int skip) {
  const LiveVmFixture fixture;
  SkipOpcodes()[0xE9] = NormalOpcodes()[0xE9] =
      guarded ? BeginCutsceneSlotBridge
              : VS::Event::ScriptBeginSkippableCutscene;
  SkipOpcodes()[0xE6] = NormalOpcodes()[0xE6] =
      VS::Event::CommandStopScriptContext;
  auto& host = event::LiveScriptVm();
  for (int value = 0; value < 256; ++value) {
    for (const int force : {0, 1, 128, 255}) {
      const auto location = MountScript(
          {InSlot(0xE9, {0x0D, static_cast<std::uint8_t>(value)}), Slot(0xE6)});
      event::LiveScriptExecution().skip =
          static_cast<event::CutsceneSkip>(skip);
      event::LiveScriptExecution().skip_forced = force;
      host.SetThreadCursor(0, location);
      CHECK_FALSE(event::ExecuteLiveScriptThread(0));
      CHECK(host.ThreadCursor(0) ==
            (force != 0 ? event::ScriptLocation{location.region, 1,
                                                location.generation}
                        : event::ScriptLocation{}));
      CHECK(host.SkipState() == event::CutsceneSkip::kSkippable);
      CHECK(host.StopsMusicOnSkip() == ((value & 1) == 0));
    }
  }
}

struct CutsceneEndScenario {
  int previous = 0;
  std::uint32_t target = 0;
  bool guarded = false;
  bool jump = false;
};

struct CutsceneFrameFixture {
  VS::Render::FrameScratch saved = VS::Render::FrameScratchpad();
  void* saved_ordering = VS::Render::legacyCurrentOrderingTable;
  void* saved_primitives = VS::Render::legacyPrimitiveBuffers[0];
  int saved_framebuffer = VS::Render::frameBuf;
  std::array<std::uint32_t, 0x2088 / sizeof(std::uint32_t)> ordering{};
  std::array<std::uint32_t, 18> storage{};
  std::uint64_t dropped = VS::Render::DroppedLiveUiPacketCount();

  CutsceneFrameFixture() {
    storage.fill(0xDEADBEEF);
    ClearOTagR(ordering.data(), static_cast<int>(ordering.size()));
    VS::Render::frameBuf = 0;
    VS::Render::legacyCurrentOrderingTable = ordering.data();
    VS::Render::legacyPrimitiveBuffers[0] = storage.data() + 1;
    VS::Render::FrameScratchpad().primitive_cursor = storage.data() + 1;
  }
  ~CutsceneFrameFixture() {
    VS::Render::FrameScratchpad() = saved;
    VS::Render::legacyCurrentOrderingTable = saved_ordering;
    VS::Render::legacyPrimitiveBuffers[0] = saved_primitives;
    VS::Render::frameBuf = saved_framebuffer;
  }
  void CheckEmission(bool emitted) const {
    CHECK(VS::Render::DroppedLiveUiPacketCount() == dropped);
    CHECK((VS::Render::FrameScratchpad().primitive_cursor !=
           storage.data() + 1) == emitted);
    CHECK(storage.front() == 0xDEADBEEF);
    CHECK(storage.back() == 0xDEADBEEF);
  }
};

// The end of a cutscene at index 32 of 64 commands; the others end a cutscene
// too, so a skip's sound restore scan stops at the next one.
void CheckLiveCutsceneEnd(CutsceneEndScenario scenario) {
  const LiveVmFixture fixture;
  const FlagDifferentialFixture flags;
  const CutsceneFrameFixture frame;
  constexpr std::uint32_t kEnd = 32;
  std::vector<Command> commands(64, Slot(0x0F));
  commands[kEnd] =
      scenario.jump
          ? InSlot(0xE9, {0x0E, static_cast<std::uint8_t>(scenario.target),
                          static_cast<std::uint8_t>(scenario.target >> 8)})
          : Slot(0xE9);
  const std::uint32_t target = scenario.jump ? scenario.target : kEnd + 1;
  commands[target] = Slot(0xE6);
  auto start = MountScript(std::move(commands));
  start.index = kEnd;
  const Handler handler =
      scenario.jump ? (scenario.guarded ? EndCutsceneJumpSlotBridge
                                        : VS::Event::ScriptEndCutsceneAndJump)
                    : (scenario.guarded ? EndCutsceneSlotBridge
                                        : VS::Event::ScriptEndCutscene);
  SkipOpcodes()[0xE9] = NormalOpcodes()[0xE9] = handler;
  SkipOpcodes()[0xE6] = NormalOpcodes()[0xE6] = ObserveStop;
  event::LiveScriptExecution().skip =
      static_cast<event::CutsceneSkip>(scenario.previous);
  observations = 0;
  auto& host = event::LiveScriptVm();
  host.SetFlag(0xA8, 1);
  host.SetThreadCursor(0, start);
  const bool skipping = scenario.previous == 2;
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK(host.SkipState() == event::CutsceneSkip::kNone);
  CHECK(host.Flag(0xA8) == (skipping ? 0 : 1));
  CHECK(observations == (skipping ? 0 : 1));
  frame.CheckEmission(skipping);
  if (skipping) {
    CHECK(host.ThreadCursor(0) ==
          event::ScriptLocation{start.region, kEnd + 1, start.generation});
  } else {
    CHECK_FALSE(host.ThreadCursor(0).Present());
    CHECK(observed[0] ==
          event::ScriptLocation{start.region, target, start.generation});
  }
}

void CheckLiveButtonStore(int operand, bool guarded, int skip) {
  const LiveVmFixture fixture;
  const FlagDifferentialFixture flags;
  const auto start =
      MountScript({InSlot(0xE9, {0x56, static_cast<std::uint8_t>(operand),
                                 static_cast<std::uint8_t>(operand >> 8)}),
                   Slot(0xE6)});
  SkipOpcodes()[0xE9] = NormalOpcodes()[0xE9] =
      guarded ? ButtonStoreSlotBridge : VS::Event::ScriptStoreButtonState;
  SkipOpcodes()[0xE6] = NormalOpcodes()[0xE6] =
      VS::Event::CommandStopScriptContext;
  event::LiveScriptExecution().skip = static_cast<event::CutsceneSkip>(skip);
  auto& host = event::LiveScriptVm();
  for (int value = 0; value < 256; ++value) {
    VS::Input::LiveControllerState().buttons.previous = 0x345600 | value;
    VS::Input::LiveControllerState().buttons.pressed =
        0xABCD0000 | (value ^ 0x80);
    host.SetFlag(operand & 1023, 0x55);
    host.SetThreadCursor(0, start);
    CHECK_FALSE(event::ExecuteLiveScriptThread(0));
    CHECK_FALSE(host.ThreadCursor(0).Present());
    CHECK(host.Flag(operand & 1023) ==
          ((operand & 0x8000) == 0 ? value : (value ^ 0x80)));
  }
}

// A jump at index 32 of 64 commands reaches `target`.
void CheckNativeJumpTarget(std::uint32_t target, bool guarded, int skip) {
  const LiveVmFixture fixture;
  constexpr std::uint32_t kJump = 32;
  std::vector<Command> commands(64, Slot(0xE6));
  commands[kJump] = InSlot(0xE7, {0x42, static_cast<std::uint8_t>(target),
                                  static_cast<std::uint8_t>(target >> 8)});
  auto start = MountScript(std::move(commands));
  start.index = kJump;
  event::LiveScriptExecution().skip = static_cast<event::CutsceneSkip>(skip);
  SkipOpcodes()[0xE7] = NormalOpcodes()[0xE7] =
      guarded ? NativeJumpSlotBridge : VS::Event::ScriptJumpForward;
  SkipOpcodes()[0xE6] = NormalOpcodes()[0xE6] = ObserveStop;
  observations = 0;
  event::LiveScriptVm().SetThreadCursor(0, start);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK(observations == 1);
  CHECK(observed[0] ==
        event::ScriptLocation{start.region, target, start.generation});
  CHECK_FALSE(event::LiveScriptVm().ThreadCursor(0).Present());
}

void CheckLiveFlagBranch(FlagComparison sample, bool guarded, int skip) {
  const LiveVmFixture fixture;
  FlagDifferentialFixture flags;
  const auto command = FlagCommand(sample, sample.pair ? 0x41 : 0x40);
  Command branch =
      InSlot(0xEF, {command[0], command[1], command[2], command[3], 2, 0});
  const auto start = MountScript({branch, InSlot(0xE3, {0xF1, 4}), Slot(0xE6)});
  InitializeFlagSample(sample);
  const bool fallthrough = FrozenFlagBranchHolds(sample);
  const Handler handler =
      sample.pair
          ? (guarded ? PairBranchSlotBridge : VS::Event::ScriptBranchOnFlagPair)
          : (guarded ? ImmediateBranchSlotBridge
                     : VS::Event::ScriptBranchOnFlagImmediate);
  event::LiveScriptExecution().skip = static_cast<event::CutsceneSkip>(skip);
  VS::State::tickSpeed = 2;
  SkipOpcodes()[0xEF] = NormalOpcodes()[0xEF] = handler;
  SkipOpcodes()[0xE3] = NormalOpcodes()[0xE3] = VS::Event::CommandSetTickSpeed;
  SkipOpcodes()[0xE6] = NormalOpcodes()[0xE6] =
      VS::Event::CommandStopScriptContext;
  event::LiveScriptVm().SetThreadCursor(0, start);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK_FALSE(event::LiveScriptVm().ThreadCursor(0).Present());
  CHECK(VS::State::tickSpeed == (fallthrough ? 4 : 2));
}

struct LiveFlagScenario {
  int skip;
  bool guarded;
  bool pair;
  bool alias;
};

void CheckLiveBranchOperations(LiveFlagScenario scenario) {
  for (int operation = 0; operation < 16; ++operation) {
    for (const std::uint8_t value : {0, 127, 128, 255}) {
      CheckLiveFlagBranch(
          {1023, scenario.alias ? 1023 : 511, value, 128,
           static_cast<std::uint8_t>(operation << 4), scenario.pair},
          scenario.guarded, scenario.skip);
    }
  }
}

void CheckLiveFlagOperation(FlagComparison sample, bool guarded, int skip) {
  const LiveVmFixture fixture;
  FlagDifferentialFixture flags;
  const auto command = FlagCommand(sample, sample.pair ? 0x51 : 0x50);
  const auto start = MountScript(
      {InSlot(0xED, {command[0], command[1], command[2], command[3]}),
       Slot(0xE6)});
  InitializeFlagSample(sample);
  const auto expected = FrozenFlagResult(sample);
  const Handler handler =
      sample.pair ? (guarded ? PairFlagSlotBridge
                             : VS::Event::ScriptApplyFlagPairOperation)
                  : (guarded ? ImmediateFlagSlotBridge
                             : VS::Event::ScriptApplyImmediateFlagOperation);
  event::LiveScriptExecution().skip = static_cast<event::CutsceneSkip>(skip);
  SkipOpcodes()[0xED] = NormalOpcodes()[0xED] = handler;
  SkipOpcodes()[0xE6] = NormalOpcodes()[0xE6] =
      VS::Event::CommandStopScriptContext;
  event::LiveScriptVm().SetThreadCursor(0, start);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK_FALSE(event::LiveScriptVm().ThreadCursor(0).Present());
  CHECK(VS::State::LiveScriptFlag(sample.first) == expected[0]);
  CHECK(VS::State::LiveScriptFlag(sample.second) == expected[1]);
}

void CheckAllLiveFlagOperations(LiveFlagScenario scenario) {
  for (int operation = 0; operation < 16; ++operation) {
    CheckLiveFlagOperation(
        {1023, scenario.alias ? 1023 : 511, 255, 17,
         static_cast<std::uint8_t>(operation << 4), scenario.pair},
        scenario.guarded, scenario.skip);
  }
}

struct LoopScenario {
  int skip;
  bool guarded;
  std::uint8_t counter;
  std::uint8_t initial;
};

// Sets the loop counter, then yields and loops back to the yield until the
// counter runs out.
event::ScriptLocation PrepareLoopScenario(LoopScenario scenario) {
  const auto start =
      MountScript({InSlot(0xE9, {0x49, scenario.counter, scenario.initial}),
                   Slot(0xE1), InSlot(0xEA, {0x4A, scenario.counter, 1, 0}),
                   InSlot(0xE3, {0xF1, 4}), Slot(0xE6)});
  event::LiveScriptExecution().skip =
      static_cast<event::CutsceneSkip>(scenario.skip);
  VS::State::tickSpeed = 2;
  SkipOpcodes()[0xE9] = NormalOpcodes()[0xE9] =
      scenario.guarded ? SetLoopSlotBridge : VS::Event::ScriptSetLoopCounter;
  SkipOpcodes()[0xEA] = NormalOpcodes()[0xEA] =
      scenario.guarded ? LoopBackSlotBridge : VS::Event::ScriptLoopBackward;
  SkipOpcodes()[0xE1] = NormalOpcodes()[0xE1] = VS::Event::ScriptYieldFrame;
  SkipOpcodes()[0xE3] = NormalOpcodes()[0xE3] = VS::Event::CommandSetTickSpeed;
  SkipOpcodes()[0xE6] = NormalOpcodes()[0xE6] =
      VS::Event::CommandStopScriptContext;
  event::LiveScriptVm().SetThreadCursor(0, start);
  return start;
}

void CheckLoopResult(std::uint8_t counter, std::uint8_t remaining,
                     bool finished) {
  CHECK(event::LiveScriptVm().LoopCounter(counter) == remaining);
  CHECK(VS::State::tickSpeed == (finished ? 4 : 2));
}

event::ScriptLocation PrepareCachedScenario(int skip, bool guarded,
                                            std::uint8_t operand) {
  const auto start = MountScript({InSlot(0xE7, {0x46, 0xFF, 1}),
                                  InSlot(0xE8, {0x47, operand, 3, 0}),
                                  InSlot(0xE3, {0xF1, 4}), Slot(0xF0)});
  event::LiveScriptExecution().skip = static_cast<event::CutsceneSkip>(skip);
  VS::State::tickSpeed = 2;
  SkipOpcodes()[0xE7] = NormalOpcodes()[0xE7] =
      guarded ? CacheSlotBridge : VS::Event::ScriptCacheFlagValue;
  SkipOpcodes()[0xE8] = NormalOpcodes()[0xE8] =
      guarded ? CachedBranchSlotBridge : VS::Event::ScriptBranchOnCachedFlag;
  SkipOpcodes()[0xE3] = NormalOpcodes()[0xE3] = VS::Event::CommandSetTickSpeed;
  SkipOpcodes()[0xF0] = NormalOpcodes()[0xF0] =
      VS::Event::CommandStopScriptContext;
  event::LiveScriptVm().SetThreadCursor(0, start);
  return start;
}

void CheckCachedOutcome(int value, bool equal) {
  CHECK(static_cast<std::uint8_t>(event::LiveScriptVm().CachedFlag()) == value);
  CHECK(VS::State::tickSpeed == (equal ? 2 : 4));
}

// Thread 0 starts thread 3 at index 1 (a two frame wait) and jumps to index 4
// to wait for it.
event::ScriptLocation PrepareContextScenario(int skip, bool guarded) {
  const auto start =
      MountScript({InSlot(0xE4, {0xF5, 3, 4, 0}), InSlot(0xE2, {0xF0, 2}),
                   Slot(0xE6), Slot(0xE6), InSlot(0xE5, {0xF4, 3}),
                   InSlot(0xE3, {0xF1, 4}), Slot(0xE6)});
  event::LiveScriptExecution().skip = static_cast<event::CutsceneSkip>(skip);
  VS::State::tickSpeed = 2;
  SkipOpcodes()[0xE4] = NormalOpcodes()[0xE4] =
      guarded ? StartContextSlotBridge : VS::Event::CommandStartScriptContext;
  SkipOpcodes()[0xE5] = NormalOpcodes()[0xE5] =
      guarded ? WaitContextSlotBridge : VS::Event::CommandWaitScriptContext;
  SkipOpcodes()[0xE6] = NormalOpcodes()[0xE6] =
      guarded ? StopContextSlotBridge : VS::Event::CommandStopScriptContext;
  SkipOpcodes()[0xE2] = NormalOpcodes()[0xE2] = VS::Event::CommandWaitFrames;
  SkipOpcodes()[0xE3] = NormalOpcodes()[0xE3] = VS::Event::CommandSetTickSpeed;
  auto& host = event::LiveScriptVm();
  host.SetWaitFrames(3, 0);
  host.SetThreadCursor(0, start);
  return start;
}

event::ScriptLocation PrepareContextRelease(int operand, bool guarded) {
  const auto start =
      MountScript({InSlot(0xE5, {0xF4, static_cast<std::uint8_t>(operand)}),
                   Slot(0xE6), Slot(0xE6)});
  NormalOpcodes()[0xE5] =
      guarded ? WaitContextSlotBridge : VS::Event::CommandWaitScriptContext;
  NormalOpcodes()[0xE6] = VS::Event::CommandStopScriptContext;
  auto& host = event::LiveScriptVm();
  const event::ScriptLocation target{start.region, 2, start.generation};
  for (int thread = 0; thread < event::kScriptThreadCount; ++thread) {
    host.SetThreadCursor(thread, target);
  }
  host.SetThreadCursor(0, start);
  return start;
}

void CheckThreadCursorMatches(int thread, event::ScriptLocation expected) {
  CHECK(event::LiveScriptVm().ThreadCursor(thread) == expected);
}

struct WaitScenario {
  int skip;
  int thread;
  bool guarded;
  int duration;
};

void CheckWaitSnapshot(event::ScriptLocation start, int thread, int remaining,
                       bool waiting) {
  auto& host = event::LiveScriptVm();
  CHECK(host.WaitFrames(thread) == remaining);
  CHECK(host.ThreadCursor(thread) ==
        (waiting ? start : event::ScriptLocation{}));
  CHECK(VS::State::tickSpeed == (waiting ? 2 : 4));
}

void CheckWaitDispatch(int thread) {
  CHECK_FALSE(event::ExecuteLiveScriptThread(thread));
}

void CheckUnreleasedWait(event::ScriptLocation start, int thread) {
  auto& host = event::LiveScriptVm();
  CHECK_FALSE(event::ExecuteLiveScriptThread(thread));
  CHECK(host.WaitFrames(thread) == 0);
  CHECK(host.ThreadCursor(thread) == start);
}

void CheckUnchangedTickSpeed() { CHECK(VS::State::tickSpeed == 2); }

void CheckLoopScenario(LoopScenario scenario) {
  const LiveVmFixture fixture;
  const auto start = PrepareLoopScenario(scenario);
  const event::ScriptLocation back{start.region, 2, start.generation};
  CheckWaitDispatch(0);
  CheckThreadCursorMatches(0, back);
  CheckLoopResult(scenario.counter, scenario.initial, false);
  const int iterations = scenario.initial == 0 ? 256 : scenario.initial;
  for (int iteration = 0; iteration < iterations; ++iteration) {
    const auto remaining =
        static_cast<std::uint8_t>(scenario.initial - iteration - 1);
    CheckWaitDispatch(0);
    CheckThreadCursorMatches(0,
                             remaining == 0 ? event::ScriptLocation{} : back);
    CheckLoopResult(scenario.counter, remaining, remaining == 0);
  }
}

void CheckWaitScenario(WaitScenario scenario) {
  const LiveVmFixture fixture;
  const auto start = MountScript(
      {InSlot(0xE2, {0xF0, static_cast<std::uint8_t>(scenario.duration)}),
       InSlot(0xE3, {0xF1, 4}), Slot(0xF0)});
  event::LiveScriptExecution().skip =
      static_cast<event::CutsceneSkip>(scenario.skip);
  VS::State::tickSpeed = 2;
  SkipOpcodes()[0xE2] = NormalOpcodes()[0xE2] =
      scenario.guarded ? WaitSlotBridge : VS::Event::CommandWaitFrames;
  SkipOpcodes()[0xE3] = NormalOpcodes()[0xE3] =
      scenario.guarded ? TickSlotBridge : VS::Event::CommandSetTickSpeed;
  SkipOpcodes()[0xF0] = NormalOpcodes()[0xF0] =
      VS::Event::CommandStopScriptContext;
  auto& host = event::LiveScriptVm();
  host.SetWaitFrames(scenario.thread, 0);
  host.SetThreadCursor(scenario.thread, start);
  CheckWaitDispatch(scenario.thread);
  CheckWaitSnapshot(start, scenario.thread, scenario.duration, true);
  if (scenario.duration == 0) {
    for (int frame = 0; frame < 3; ++frame) {
      CheckUnreleasedWait(start, scenario.thread);
    }
    CheckUnchangedTickSpeed();
    return;
  }
  for (int remaining = scenario.duration - 1; remaining >= 0; --remaining) {
    CheckWaitDispatch(scenario.thread);
    CheckWaitSnapshot(start, scenario.thread, remaining, remaining != 0);
  }
}

// A program whose dialog line 0, frame style 9 and vibration pattern 7 carry
// `tag`.
std::shared_ptr<const event::ScriptProgram> TaggedDataProgram(
    std::uint8_t tag) {
  auto program = std::make_shared<event::ScriptProgram>();
  program->commands = {Slot(0xF0)};
  program->dialog = {VS::Core::String::DialogText(
      3, {VS::Core::String::DialogOp::kGlyph, tag})};
  VS::Menu::FrameDefinition frame;
  frame.base_vertices = tag;
  program->frame_styles[0] = frame;
  VS::Input::VibrationSteps vibration;
  vibration.motors[0].end_level = tag;
  program->vibrations[7] = vibration;
  return program;
}

// `program` is the TaggedDataProgram of `tag`.
void CheckDataTag(const event::ScriptProgram& program, std::uint8_t tag) {
  const auto line = event::ProgramDialogLine(program, 0);
  REQUIRE(line);
  CHECK(std::ranges::equal(*line,
                           VS::Core::String::DialogText(
                               3, {VS::Core::String::DialogOp::kGlyph, tag})));
  const VS::Menu::FrameDefinition* frame = event::ProgramFrameStyle(program, 9);
  REQUIRE(frame != nullptr);
  CHECK(frame->base_vertices == tag);
  const VS::Input::VibrationSteps* pattern =
      event::ProgramVibration(program, 7);
  REQUIRE(pattern != nullptr);
  CHECK(pattern->motors[0].end_level == tag);
}

void CheckDataError(
    const std::expected<std::shared_ptr<const event::ScriptProgram>,
                        event::ScriptSourceError>& data,
    event::ScriptSourceError error) {
  REQUIRE_FALSE(data.has_value());
  if (!data) {
    CHECK(data.error() == error);
  }
}

bool nestedFinished = false;
event::ScriptFlow NestedJump(const event::ScriptInstruction& instruction,
                             event::ScriptVmHost& host) {
  nestedFinished = !event::ExecuteLiveScriptThread(1);
  return event::ScriptJumpForward(instruction, host);
}

event::ScriptFlow ReplaceTracedScript(const event::ScriptInstruction&,
                                      event::ScriptVmHost&) {
  return event::ScriptFlow::JumpTo(MountScript({Slot(0xE6)}));
}

void MarkRoomStopPending() {
  auto& host = event::LiveScriptVm();
  host.SetRoomChangeState(3);
  host.SetPhase(event::PlaybackPhase::kRunning);
  host.SetStartConfirmed(true);
  VS::State::SetLiveScriptFlag(32, 0x55);
  VS::State::SetLiveScriptFlag(0xA9, 0x66);
}

void CheckRoomEntryState(event::PlaybackPhase phase, std::int16_t change,
                         bool confirmed) {
  auto& host = event::LiveScriptVm();
  CHECK(host.RoomChangeState() == change);
  CHECK(host.Phase() == phase);
  CHECK(host.StartConfirmed() == confirmed);
  CHECK(event::hasRoomEntryScript == 1);
}

void CheckContinuingRoomSources(std::uint64_t main_generation,
                                std::uint64_t door_generation) {
  const auto room = event::LiveRoomScriptSections();
  REQUIRE(room);
  if (room) {
    CHECK(room->EntryProgram() == nullptr);
  }
  CheckMountedTags({0x11}, main_generation);
  CHECK(event::LeaseLiveScriptSource(event::ScriptRegion::kDoorEvents)
            .value()
            .Generation() == door_generation);
}

struct MountedRoomSources {
  std::weak_ptr<const event::RoomEventSections> room;
  std::uint64_t main_generation;
  std::uint64_t door_generation;
};

MountedRoomSources ImportTestRoomSources() {
  auto entry = test_support::TaggedScript({0x11});
  const auto doors = test_support::DoorScripts({{0x22}});
  VS::State::SetLiveScriptFlag(32, 0x7F);
  REQUIRE(event::ImportLiveRoomScripts({.entry_script = &entry,
                                        .door_scripts = doors,
                                        .first_entry = true}) ==
          event::RoomEventLoadResult::kReady);
  CHECK(VS::State::LiveScriptFlag(32) == 0x7F);
  const auto main_generation =
      event::LeaseLiveScriptSource(event::ScriptRegion::kEventScript)
          .value()
          .Generation();
  entry.instructions.front().arguments[0] = 0x99;
  CheckMountedTags({0x11}, main_generation);
  REQUIRE(event::LiveScriptVm().BindRoomDoorSource(0));
  const auto door_generation =
      event::LeaseLiveScriptSource(event::ScriptRegion::kDoorEvents)
          .value()
          .Generation();
  return {event::LiveRoomScriptSections(), main_generation, door_generation};
}

// The tags of the room's door entry `entry` (empty without a script).
Bytes DoorTags(const event::RoomEventSections& room, std::size_t entry) {
  const event::ScriptProgram* program = room.DoorProgram(entry);
  return program != nullptr ? test_support::ScriptTags(*program) : Bytes{};
}

// The live room's door entries 0 and 1 hold tag 0x22 and 0x33; entry 2 has
// no script to bind.
void CheckLiveDoorScripts(const event::RoomEventSections& room) {
  CHECK(DoorTags(room, 0) == Bytes{0x22});
  CHECK(DoorTags(room, 1) == Bytes{0x33});
  CHECK_FALSE(room.HasDoorScript(2));
  CHECK_FALSE(event::LiveScriptVm().BindRoomDoorSource(2));
}

std::size_t countedWaits = 0;
event::ScriptFlow CountWait(const event::ScriptInstruction&,
                            event::ScriptVmHost&) {
  ++countedWaits;
  return event::ScriptFlow::Of(event::ScriptFlowKind::kAdvance);
}

// A room entry script the import refuses: its first opcode is undefined.
content::RoomEventScript InvalidEntryScript() {
  auto script = test_support::TaggedScript({0x55});
  script.instructions.front().opcode = 0xFC;
  return script;
}

// Checks the live room holds `triggers` and the door scripts
// CheckLiveDoorScripts names.
void CheckLiveRoomSections(std::span<const content::RoomTrigger> triggers) {
  const auto room = event::LiveRoomScriptSections();
  REQUIRE(room);
  if (!room) return;
  CHECK(std::ranges::equal(room->Triggers(), triggers));
  CheckLiveDoorScripts(*room);
}
}  // namespace

TEST_CASE("Production room event boundary publishes exact owned script sources",
          "[event-vm-live][room-triggers]") {
  LiveRoomFixture fixture;
  auto entry = test_support::TaggedScript({0x55, 0x66});
  const std::vector triggers{test_support::Trigger({}, 9)};
  const auto doors = test_support::DoorScripts({{0x22}, {0x33}});
  const auto loaded = event::LoadLiveRoomEventSections({.triggers = triggers,
                                                        .entry_script = &entry,
                                                        .door_scripts = doors,
                                                        .first_entry = true});
  REQUIRE(loaded);
  CHECK(*loaded == event::RoomEventLoadResult::kReady);
  const auto source =
      event::LeaseLiveScriptSource(event::ScriptRegion::kEventScript);
  REQUIRE(source);
  REQUIRE(source->Program() != nullptr);
  const Bytes tags{0x55, 0x66};
  CHECK(test_support::ScriptTags(*source->Program()) == tags);
  entry.instructions.front().arguments[0] = 0;
  CHECK(test_support::ScriptTags(*source->Program()) == tags);
  CheckLiveRoomSections(triggers);
  event::FreeLiveRoomScripts();
  CHECK(test_support::ScriptTags(*source->Program()) == tags);
}

TEST_CASE("Native immediate flag arithmetic matches actual safe original cases",
          "[event-vm-live][event-differential]") {
  CompareFlagCorpus(false);
}

TEST_CASE("Native flag pair arithmetic matches actual safe original cases",
          "[event-vm-live][event-differential]") {
  CompareFlagCorpus(true);
}

TEST_CASE(
    "Original flag differential detects planted operator target and operand "
    "mutants",
    "[event-vm-live][event-differential]") {
  FlagDifferentialFixture fixture;
  const FlagComparison sample{32, 33, 5, 3, 0, false};
  REQUIRE(CompareFrozenFlagOperation(sample));
  for (int mutation = 1; mutation <= 3; ++mutation) {
    CHECK_FALSE(CompareFrozenFlagOperation(sample, mutation));
  }
}

TEST_CASE("Flag branches compare high bytes as unsigned like the original ASM",
          "[event-vm-live][event-branch-differential]") {
  FlagDifferentialFixture fixture;
  VS::State::SetLiveScriptFlag(32, 0x80);
  VS::State::SetLiveScriptFlag(33, 0x7F);
  const event::ScriptInstruction immediate{
      test_support::CommandFromBytes({0x40, 0, 0x80, 0x7F, 6, 0}), {}, 0};
  const event::ScriptInstruction pair{
      test_support::CommandFromBytes({0x41, 0, 0x80, 33, 6, 0}), {}, 0};
  const auto expected = event::ScriptFlow::Branch(6);
  CHECK(event::ScriptBranchOnFlagImmediate(immediate, event::LiveScriptVm()) ==
        expected);
  CHECK(event::ScriptBranchOnFlagPair(pair, event::LiveScriptVm()) == expected);
}

TEST_CASE("Native immediate flag branches match actual bounded original cases",
          "[event-vm-live][event-branch-differential]") {
  CompareFlagBranchCorpus(false);
}

TEST_CASE("Native flag pair branches match actual bounded original cases",
          "[event-vm-live][event-branch-differential]") {
  CompareFlagBranchCorpus(true);
}

TEST_CASE("Native cached flag branches match all original byte pairs",
          "[event-vm-live][event-branch-differential]") {
  const LiveVmFixture vm;
  FlagDifferentialFixture fixture;
  std::array<std::uint64_t, 2> fingerprints{0xCBF29CE484222325,
                                            0xCBF29CE484222325};
  for (int value = 0; value < 256; ++value) {
    for (int operand = 0; operand < 256; ++operand) {
      REQUIRE(CompareFrozenCachedBranch(static_cast<std::uint8_t>(value),
                                        static_cast<std::uint8_t>(operand),
                                        &fingerprints));
    }
  }
  CHECK(fingerprints[0] == fingerprints[1]);
  CHECK(fingerprints[0] == 0xA21BEE19C943E325);
}

TEST_CASE(
    "Original branch differential detects comparison target and operand "
    "mutants",
    "[event-vm-live][event-branch-differential]") {
  FlagDifferentialFixture fixture;
  const FlagComparison sample{32, 33, 0x80, 0x7F, 0, false};
  REQUIRE(CompareFrozenFlagBranch(sample, 6));
  for (int mutation = 1; mutation <= 3; ++mutation) {
    CHECK_FALSE(CompareFrozenFlagBranch(sample, 6, mutation));
  }
}

TEST_CASE("Native loop counter stores match all safe original byte values",
          "[event-vm-live][event-loop-differential]") {
  CompareLoopCorpus(true);
}

TEST_CASE("Native loop back matches original byte wraps and signed targets",
          "[event-vm-live][event-loop-differential]") {
  CompareLoopCorpus(false);
}

TEST_CASE("Original loop differential detects counter value and target mutants",
          "[event-vm-live][event-loop-differential]") {
  const LiveVmFixture fixture;
  REQUIRE(CompareFrozenLoop(3, 7, true));
  for (int mutation = 1; mutation <= 2; ++mutation) {
    CHECK_FALSE(CompareFrozenLoop(3, 7, true, mutation));
  }
  REQUIRE(CompareFrozenLoop(3, 7, false));
  for (int mutation = 1; mutation <= 3; ++mutation) {
    CHECK_FALSE(CompareFrozenLoop(3, 7, false, mutation));
  }
}

TEST_CASE("Native control bindings preserve normal and skip yield behavior",
          "[event-vm-live][control-opcode]") {
  for (const int skip : {0, 2}) {
    for (const bool guarded : {false, true}) {
      const LiveVmFixture fixture;
      const auto start = MountScript({Slot(0xE0), Slot(0xE1), Slot(0xF0)});
      event::LiveScriptExecution().skip =
          static_cast<event::CutsceneSkip>(skip);
      SkipOpcodes()[0xE0] = NormalOpcodes()[0xE0] =
          guarded ? NoOperationSlotBridge : VS::Event::ScriptNoOperation;
      SkipOpcodes()[0xE1] = NormalOpcodes()[0xE1] =
          guarded ? YieldSlotBridge : VS::Event::ScriptYieldFrame;
      SkipOpcodes()[0xF0] = NormalOpcodes()[0xF0] =
          VS::Event::CommandStopScriptContext;
      auto& host = event::LiveScriptVm();
      host.SetThreadCursor(0, start);
      CHECK_FALSE(event::ExecuteLiveScriptThread(0));
      CHECK(host.ThreadCursor(0) ==
            event::ScriptLocation{start.region, 2, start.generation});
      CHECK_FALSE(event::ExecuteLiveScriptThread(0));
      CHECK_FALSE(host.ThreadCursor(0).Present());
    }
  }
}

TEST_CASE("Native control opcode handlers are registered for dispatch",
          "[event-vm-live][control-opcode]") {
  for (const auto& entry : kControlEntries) {
    CAPTURE(entry.address);
    CHECK(Registered(entry.handler));
  }
}

namespace {
// The room opcode adapters with their original handlers' addresses.
constexpr auto kRoomControlEntries = std::to_array<ControlEntry>({
    {0x800B9770, VS::Event::ScriptSetGimmickVisibility},
    {0x800B979C, VS::Event::ScriptOverrideDepthCueDistance},
    {0x800B97E4, VS::Event::ScriptSetRoomLightingMode},
    {0x800B9818, VS::Event::ScriptShowGeometryGroup},
    {0x800B983C, VS::Event::ScriptHideGeometryGroup},
    {0x800B9860, VS::Event::ScriptSwapGeometryGroupFlags},
    {0x800B988C, VS::Event::ScriptSetCollisionTileMode},
    {0x800BA288, VS::Event::ScriptAdjustGeometryDepthBias},
    {0x800B9F28, VS::Event::ScriptSetRoomBackgroundVisible},
    {0x800B9F4C, VS::Event::ScriptLoadRoomBackground},
    {0x800B9F70, VS::Event::ScriptWaitForRoomBackground},
    {0x800B9F90, VS::Event::ScriptFreeRoomBackground},
    {0x800BA218, VS::Event::ScriptSetBackgroundOffset},
    {0x800BA264, VS::Event::ScriptSetFirstPersonView},
    {0x800BA2B4, VS::Event::ScriptSetBackgroundParallax},
    {0x800B9FC0, VS::Event::ScriptSetEnvironmentParticles},
    {0x800BA0E4, VS::Event::ScriptSetParticleVariationEnabled},
    {0x800BA108, VS::Event::ScriptMuteEnvironmentSound},
    {0x800BA194, VS::Event::ScriptControlRoomAnimation},
});

// Restores the draw mode, the texture LOD preserve flag and the room clip
// state the lighting and depth cue opcodes write.
struct RoomOpcodeStateFixture {
  int draw_mode = VS::Field::roomGeometryDrawMode;
  std::uint8_t preserve_lod = event::isScriptBackdropEnabled;
  VS::Render::RoomClipState clip = VS::Render::LiveRoomClipState();

  RoomOpcodeStateFixture() = default;
  ~RoomOpcodeStateFixture() {
    VS::Field::roomGeometryDrawMode = draw_mode;
    event::isScriptBackdropEnabled = preserve_lod;
    VS::Render::LiveRoomClipState() = clip;
  }
  RoomOpcodeStateFixture(const RoomOpcodeStateFixture&) = delete;
  RoomOpcodeStateFixture& operator=(const RoomOpcodeStateFixture&) = delete;
  RoomOpcodeStateFixture(RoomOpcodeStateFixture&&) = delete;
  RoomOpcodeStateFixture& operator=(RoomOpcodeStateFixture&&) = delete;
};

// The commands of original code `code`: each opcode takes its catalog length,
// the last one what remains.
std::vector<Command> CommandsFromCode(const Bytes& code) {
  std::vector<Command> commands;
  for (std::size_t at = 0; at < code.size();) {
    const auto length = std::min<std::size_t>(
        static_cast<std::size_t>(std::max(event::OpcodeSize(code[at]), 1)),
        code.size() - at);
    commands.push_back(
        test_support::CommandFromBytes(std::span{code}.subspan(at, length)));
    at += length;
  }
  return commands;
}

void RunRoomScript(const Bytes& code) {
  const auto start = MountScript(CommandsFromCode(code));
  NormalOpcodes()[0x61] = VS::Event::ScriptOverrideDepthCueDistance;
  NormalOpcodes()[0x62] = VS::Event::ScriptSetRoomLightingMode;
  NormalOpcodes()[0xF0] = VS::Event::CommandStopScriptContext;
  auto& host = event::LiveScriptVm();
  host.SetThreadCursor(0, start);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK_FALSE(host.ThreadCursor(0).Present());
}
}  // namespace

TEST_CASE("Native room opcode handlers are registered for dispatch",
          "[event][script][room-commands][event-vm-live]") {
  for (const auto& entry : kRoomControlEntries) {
    CAPTURE(entry.address);
    CHECK(Registered(entry.handler));
  }
}

TEST_CASE("Native room bindings keep a scripted LOD depth and draw mode",
          "[event][script][room-commands][event-vm-live]") {
  const LiveVmFixture fixture;
  const RoomOpcodeStateFixture room;
  VS::Field::roomGeometryDrawMode = 0;
  event::isScriptBackdropEnabled = 0;
  VS::Render::LiveRoomClipState().lod_depth = 100;
  RunRoomScript({0x62, 0x81, 0x61, 0x34, 0x82, 0xF0});
  CHECK(VS::Field::roomGeometryDrawMode == 0x81);
  CHECK(event::isScriptBackdropEnabled == 0xFF);
  CHECK(VS::Render::LiveRoomClipState().lod_depth == 0x234);
}

TEST_CASE("Native depth cue binding releases the LOD depth unchanged",
          "[event][script][room-commands][event-vm-live]") {
  const LiveVmFixture fixture;
  const RoomOpcodeStateFixture room;
  event::isScriptBackdropEnabled = 0xFF;
  VS::Render::LiveRoomClipState().lod_depth = 100;
  RunRoomScript({0x61, 0xFF, 0x7F, 0xF0});
  CHECK(event::isScriptBackdropEnabled == 0);
  CHECK(VS::Render::LiveRoomClipState().lod_depth == 100);
}

namespace {
// Restores the tiled background and the first-person view the background
// opcodes write, starting each test with no background reads or layout.
struct BackgroundOpcodeStateFixture {
  VS::Field::RoomBackgroundState background =
      VS::Field::LoadLiveRoomBackgroundState();
  int first_person = VS::Field::isFirstPersonViewEnabled;

  BackgroundOpcodeStateFixture() {
    auto live = VS::Field::LoadLiveRoomBackgroundState();
    live.texture_uploaded = 0;
    live.layout.reset();
    VS::Field::StoreLiveRoomBackgroundState(live);
  }
  ~BackgroundOpcodeStateFixture() {
    VS::Field::StoreLiveRoomBackgroundState(background);
    VS::Field::isFirstPersonViewEnabled = first_person;
  }
  BackgroundOpcodeStateFixture(const BackgroundOpcodeStateFixture&) = delete;
  BackgroundOpcodeStateFixture& operator=(const BackgroundOpcodeStateFixture&) =
      delete;
  BackgroundOpcodeStateFixture(BackgroundOpcodeStateFixture&&) = delete;
  BackgroundOpcodeStateFixture& operator=(BackgroundOpcodeStateFixture&&) =
      delete;
};

// Binds the background opcodes in both tables.
event::ScriptLocation MountBackgroundScript(const Bytes& code) {
  const auto start = MountScript(CommandsFromCode(code));
  const std::array bindings{
      std::pair<std::uint8_t, Handler>{
          0x73, VS::Event::ScriptSetRoomBackgroundVisible},
      std::pair<std::uint8_t, Handler>{0x75,
                                       VS::Event::ScriptWaitForRoomBackground},
      std::pair<std::uint8_t, Handler>{0x76,
                                       VS::Event::ScriptFreeRoomBackground},
      std::pair<std::uint8_t, Handler>{0x7B,
                                       VS::Event::ScriptSetBackgroundOffset},
      std::pair<std::uint8_t, Handler>{0x7C,
                                       VS::Event::ScriptSetFirstPersonView},
      std::pair<std::uint8_t, Handler>{0x7E,
                                       VS::Event::ScriptSetBackgroundParallax},
      std::pair<std::uint8_t, Handler>{0xF0,
                                       VS::Event::CommandStopScriptContext},
  };
  for (const auto& [opcode, handler] : bindings) {
    NormalOpcodes()[opcode] = handler;
    SkipOpcodes()[opcode] = handler;
  }
  event::LiveScriptVm().SetThreadCursor(0, start);
  return start;
}
}  // namespace

TEST_CASE("Native background bindings store visibility offset and parallax",
          "[event][script][room-commands][room-background][event-vm-live]") {
  const LiveVmFixture fixture;
  const BackgroundOpcodeStateFixture background;
  VS::Field::isTiledBackgroundEnabled = 0;
  VS::Field::isFirstPersonViewEnabled = 1;
  static_cast<void>(
      MountBackgroundScript({0x73, 0x80, 0x7B, 0x00, 0x80, 0xFF, 0x7F, 0x7E,
                             0xE0, 0x20, 0x00, 0x7C, 0x02, 0xF0}));
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK_FALSE(event::LiveScriptVm().ThreadCursor(0).Present());
  CHECK(VS::Field::isTiledBackgroundEnabled == 0x80);
  CHECK(VS::Field::backgroundOffsetX == -32768);
  CHECK(VS::Field::backgroundOffsetY == 0x7FFF);
  CHECK(VS::Field::backgroundParallaxScaleXFixed12 == -4096);
  CHECK(VS::Field::backgroundParallaxScaleYFixed12 == 4096);
  CHECK(VS::Field::isFirstPersonViewEnabled == 0);
}

TEST_CASE("Native background release yields only while skipping",
          "[event][script][room-commands][room-background][event-vm-live]") {
  for (const char skip : {char{0}, char{2}}) {
    CAPTURE(static_cast<int>(skip));
    const LiveVmFixture fixture;
    const BackgroundOpcodeStateFixture background;
    VS::Field::isTiledBackgroundEnabled = 1;
    event::LiveScriptExecution().skip = static_cast<event::CutsceneSkip>(skip);
    const auto start = MountBackgroundScript({0x76, 0x73, 0x05, 0xF0});
    auto& host = event::LiveScriptVm();
    CHECK_FALSE(event::ExecuteLiveScriptThread(0));
    if (skip == 2) {
      // The release yielded before the visibility opcode ran.
      CHECK(VS::Field::isTiledBackgroundEnabled == 0);
      CHECK(host.ThreadCursor(0) == event::ScriptLocation{start.region,
                                                          start.index + 1,
                                                          start.generation});
      CHECK_FALSE(event::ExecuteLiveScriptThread(0));
    }
    CHECK(VS::Field::isTiledBackgroundEnabled == 5);
    CHECK_FALSE(host.ThreadCursor(0).Present());
  }
}

TEST_CASE("Native background wait holds without a pending load",
          "[event][script][room-commands][room-background][event-vm-live]") {
  const LiveVmFixture fixture;
  const BackgroundOpcodeStateFixture background;
  const auto start = MountBackgroundScript({0x75, 0xF0});
  auto& host = event::LiveScriptVm();
  for (int frame = 0; frame < 3; ++frame) {
    CHECK_FALSE(event::ExecuteLiveScriptThread(0));
    CHECK(host.ThreadCursor(0) == start);
  }
}

namespace {
// The fade, display and palette opcode adapters with their original
// handlers' addresses.
constexpr auto kScreenControlEntries = std::to_array<ControlEntry>({
    {0x800B9A40, VS::Event::ScriptFadeOutAndWait},
    {0x800B9A94, VS::Event::ScriptFadeIn},
    {0x800B9AC4, VS::Event::ScriptSetWipeAngle},
    {0x800B9AE8, VS::Event::ScriptConfigureScreenTransition},
    {0x800B9B18, VS::Event::ScriptSetRoomDisplayFlags},
    {0x800B9BF8, VS::Event::ScriptWaitForScreenTransition},
    {0x800B9C18, VS::Event::ScriptTogglePaletteHook},
    {0x800B9C58, VS::Event::ScriptTransformPalettes},
});

// Restores the screen transition and the palette animation the screen
// opcodes write.
struct ScreenOpcodeStateFixture {
  VS::Field::RoomTransitionState transition =
      VS::Field::LoadLiveRoomTransition();
  VS::Render::PaletteAnimation palette = VS::Render::LivePaletteAnimation();

  ScreenOpcodeStateFixture() = default;
  ~ScreenOpcodeStateFixture() {
    VS::Field::StoreLiveRoomTransition(transition);
    const_cast<VS::Render::PaletteAnimation&>(
        VS::Render::LivePaletteAnimation()) = palette;
  }
  ScreenOpcodeStateFixture(const ScreenOpcodeStateFixture&) = delete;
  ScreenOpcodeStateFixture& operator=(const ScreenOpcodeStateFixture&) = delete;
  ScreenOpcodeStateFixture(ScreenOpcodeStateFixture&&) = delete;
  ScreenOpcodeStateFixture& operator=(ScreenOpcodeStateFixture&&) = delete;
};

void SetTransitionStep(VS::Field::TransitionStep step) {
  auto state = VS::Field::LoadLiveRoomTransition();
  state.screen.step = static_cast<std::uint32_t>(step);
  VS::Field::StoreLiveRoomTransition(state);
}

// Mounts a script whose screen opcodes use the native bindings and points
// thread 0 at it.
void MountScreenScript(const Bytes& code) {
  const auto start = MountScript(CommandsFromCode(code));
  NormalOpcodes()[0x69] = VS::Event::ScriptFadeOutAndWait;
  NormalOpcodes()[0x6B] = VS::Event::ScriptSetWipeAngle;
  NormalOpcodes()[0x6C] = VS::Event::ScriptConfigureScreenTransition;
  NormalOpcodes()[0x6E] = VS::Event::ScriptWaitForScreenTransition;
  NormalOpcodes()[0x70] = VS::Event::ScriptTransformPalettes;
  NormalOpcodes()[0xF0] = VS::Event::CommandStopScriptContext;
  event::LiveScriptVm().SetThreadCursor(0, start);
}
}  // namespace

TEST_CASE("Native screen opcode handlers are registered for dispatch",
          "[event][script][screen-commands][event-vm-live]") {
  for (const auto& entry : kScreenControlEntries) {
    CAPTURE(entry.address);
    CHECK(Registered(entry.handler));
  }
}

TEST_CASE("Native transition style bindings set the live screen transition",
          "[event][script][screen-commands][event-vm-live]") {
  const LiveVmFixture fixture;
  const ScreenOpcodeStateFixture screen;
  MountScreenScript({0x6C, 2, 3, 4, 0x6B, 9, 0xF0});
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK_FALSE(event::LiveScriptVm().ThreadCursor(0).Present());
  const auto state = VS::Field::LoadLiveRoomTransition().screen;
  CHECK(state.effect == 2);
  CHECK(state.speed == 3);
  CHECK(state.wipe_angle == 144);
}

TEST_CASE("Native fade-out binding starts the live fade and holds",
          "[event][script][screen-commands][event-vm-live]") {
  const LiveVmFixture fixture;
  const ScreenOpcodeStateFixture screen;
  SetTransitionStep(VS::Field::TransitionStep::kIdle);
  MountScreenScript({0x69, 1, 2, 3, 0xF0});
  auto& host = event::LiveScriptVm();
  const auto start = host.ThreadCursor(0);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK(host.ThreadCursor(0) == start);
  const auto state = VS::Field::LoadLiveRoomTransition().screen;
  CHECK(state.step ==
        static_cast<std::uint32_t>(VS::Field::TransitionStep::kFadeOut));
  CHECK(state.effect == 1);
  CHECK(state.speed == 2);
  CHECK(state.wipe_angle == 48);
}

TEST_CASE("Native fade-out binding holds until the covered screen",
          "[event][script][screen-commands][event-vm-live]") {
  const LiveVmFixture fixture;
  const ScreenOpcodeStateFixture screen;
  SetTransitionStep(VS::Field::TransitionStep::kFadeOut);
  MountScreenScript({0x69, 1, 2, 3, 0xF0});
  auto& host = event::LiveScriptVm();
  const auto start = host.ThreadCursor(0);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK(host.ThreadCursor(0) == start);
  CHECK(VS::Field::LoadLiveRoomTransition().screen.step ==
        static_cast<std::uint32_t>(VS::Field::TransitionStep::kFadeOut));
  SetTransitionStep(VS::Field::TransitionStep::kFadedOut);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK_FALSE(host.ThreadCursor(0).Present());
}

TEST_CASE("Native transition wait binding holds while a transition runs",
          "[event][script][screen-commands][event-vm-live]") {
  const LiveVmFixture fixture;
  const ScreenOpcodeStateFixture screen;
  SetTransitionStep(VS::Field::TransitionStep::kFadeIn);
  MountScreenScript({0x6E, 0xF0});
  auto& host = event::LiveScriptVm();
  const auto start = host.ThreadCursor(0);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK(host.ThreadCursor(0) == start);
  SetTransitionStep(VS::Field::TransitionStep::kIdle);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK_FALSE(host.ThreadCursor(0).Present());
}

TEST_CASE("Native palette binding transforms the live background colours",
          "[event][script][screen-commands][event-vm-live]") {
  const LiveVmFixture fixture;
  const ScreenOpcodeStateFixture screen;
  VS::Render::SetLiveClutAnimationEnabled(1);
  const VS::Render::PaletteAnimation before =
      VS::Render::LivePaletteAnimation();
  const auto refused = VS::Render::RefusedLivePaletteRequestCount();
  // Target 3 does nothing, then target 2 runs a 16-frame background transform.
  MountScreenScript({0x70, 0x30, 0, 0, 4, 0x10, 0x10, 0x10, 0x70, 0x20, 0, 0, 4,
                     0x10, 0x10, 0x10, 0xF0});
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK_FALSE(event::LiveScriptVm().ThreadCursor(0).Present());
  CHECK(VS::Render::LivePaletteAnimation().background != before.background);
  CHECK(VS::Render::LivePaletteAnimation().tints == before.tints);
  CHECK(VS::Render::RefusedLivePaletteRequestCount() == refused);
}

namespace {
// The splash opcode adapters with their original handlers' addresses.
constexpr auto kSplashControlEntries = std::to_array<ControlEntry>({
    {0x800B6724, VS::Event::ScriptWaitForSplashFile},
    {0x800B6FD8, VS::Event::ScriptLoadSplashImage},
    {0x800B7014, VS::Event::ScriptConfigureSplashLayer},
    {0x800B70E8, VS::Event::ScriptTweenSplashLayer},
    {0x800B71C4, VS::Event::ScriptFreeSplashImage},
    {0x800B71F4, VS::Event::ScriptWaitForSplashTween},
});

// The six tween records the native array keeps.
constexpr int kSplashTweenSlots = 6;

// Starts and ends without an image set in a scoped heap, restoring the texture
// pages and the tween records.
struct SplashOpcodeStateFixture {
  struct alignas(VS::Core::Memory::kHeapUnitBytes) Arena {
    std::array<std::byte, VS::Core::Memory::kHeapUnitBytes * 4096> bytes{};
  };
  std::unique_ptr<Arena> arena = std::make_unique<Arena>();
  VS::Core::Memory::ScopedLiveGameHeap heap{arena->bytes};
  VS::Render::TexturePageTable pages = VS::Render::LiveTexturePages();
  std::array<event::SplashTween, kSplashTweenSlots> tweens{};

  SplashOpcodeStateFixture() {
    for (int slot = 0; slot < kSplashTweenSlots; ++slot) {
      tweens.at(static_cast<std::size_t>(slot)) = event::LiveSplashTween(slot);
      event::SetLiveSplashTween(slot, {});
    }
    VS::Render::ForgetLiveGimImages();
    VS::Render::InitializeLiveTexturePages();
  }
  ~SplashOpcodeStateFixture() {
    VS::Render::ForgetLiveGimImages();
    VS::Render::LiveTexturePages() = pages;
    for (int slot = 0; slot < kSplashTweenSlots; ++slot) {
      event::SetLiveSplashTween(slot,
                                tweens.at(static_cast<std::size_t>(slot)));
    }
  }
  SplashOpcodeStateFixture(const SplashOpcodeStateFixture&) = delete;
  SplashOpcodeStateFixture& operator=(const SplashOpcodeStateFixture&) = delete;
  SplashOpcodeStateFixture(SplashOpcodeStateFixture&&) = delete;
  SplashOpcodeStateFixture& operator=(SplashOpcodeStateFixture&&) = delete;
};

// Binds the splash opcodes and the stop opcode in both tables, runs thread 0
// from the script's start and returns the cursor index it stopped at, or -1
// when the script finished.
int RunSplashScript(const Bytes& code) {
  const auto start = MountScript(CommandsFromCode(code));
  constexpr std::array<std::uint8_t, 6> kOpcodes{0x0C, 0x16, 0x17,
                                                 0x18, 0x19, 0x1A};
  for (std::size_t index = 0; index < kOpcodes.size(); ++index) {
    const std::uint8_t opcode = kOpcodes.at(index);
    SkipOpcodes()[opcode] = NormalOpcodes()[opcode] =
        kSplashControlEntries.at(index).handler;
  }
  SkipOpcodes()[0xF0] = NormalOpcodes()[0xF0] =
      VS::Event::CommandStopScriptContext;
  auto& host = event::LiveScriptVm();
  host.SetThreadCursor(0, start);
  static_cast<void>(event::ExecuteLiveScriptThread(0));
  const event::ScriptLocation cursor = host.ThreadCursor(0);
  return cursor.Present() ? static_cast<int>(cursor.index) : -1;
}
}  // namespace

TEST_CASE("Native splash opcode handlers are registered for dispatch",
          "[event][script][splash][event-vm-live]") {
  for (const auto& entry : kSplashControlEntries) {
    CAPTURE(entry.address);
    CHECK(Registered(entry.handler));
  }
}

TEST_CASE("Native splash bindings load a set and wait for its file",
          "[event][script][splash][event-vm-live]") {
  const LiveVmFixture fixture;
  const SplashOpcodeStateFixture splash;
  // STAFF011.GIM (image 0) at page 25, then the file wait holds.
  CHECK(RunSplashScript({0x16, 0x00, 0x00, 25, 0x0C, 0xF0}) == 1);
  REQUIRE(VS::Render::LiveGimImagesPresent());
  CHECK(VS::Render::LiveGimImageLoading() == 1);
}

TEST_CASE("Native splash load binding refuses a negative image id",
          "[event][script][splash][event-vm-live]") {
  const LiveVmFixture fixture;
  const SplashOpcodeStateFixture splash;
  const std::uint64_t refused = VS::Render::RefusedLiveGimRequestCount();
  // 0xFFFF is image -1; without a set the file wait advances.
  CHECK(RunSplashScript({0x16, 0xFF, 0xFF, 25, 0x0C, 0xF0}) == -1);
  CHECK_FALSE(VS::Render::LiveGimImagesPresent());
  // The event host rejects the index; only the subsequent wait reaches Render.
  CHECK(VS::Render::RefusedLiveGimRequestCount() == refused + 1);
}

namespace {
// Loads image 0, then configures layer 1 with routine 1 at -256,254, scale
// 0x1000 and brightness 0x90 and starts a 30-frame easing-5 tween to 32,-32,
// scale 0x2000 and brightness 0xFF; the tween wait then holds.
void ConfigureAndTweenLayerOne() {
  REQUIRE(RunSplashScript({0x16, 0x00, 0x00, 25, 0xF0}) == -1);
  REQUIRE(VS::Render::LiveGimImagesPresent());
  event::SetLiveSplashTween(1, {.duration = 5});
  CHECK(RunSplashScript({0x17, 0x41, 0x80, 0x7F, 0x20, 0x90, 0x18, 0x10, 0xF0,
                         0x40, 0xFF, 0x45, 30, 0x1A, 0xF0}) == 2);
}
}  // namespace

TEST_CASE("Native splash configure binding places a layer",
          "[event][script][splash][event-vm-live]") {
  const LiveVmFixture fixture;
  const SplashOpcodeStateFixture splash;
  ConfigureAndTweenLayerOne();
  REQUIRE(VS::Render::LiveGimLayerPlacement(1).has_value());
  const VS::Render::GimPlacement placement =
      VS::Render::LiveGimLayerPlacement(1).value_or(VS::Render::GimPlacement{});
  CHECK(placement.offset_x == -256);
  CHECK(placement.offset_y == 254);
  CHECK(placement.scale_and_order == 0x1000);
  CHECK(placement.brightness == 0x90);
}

TEST_CASE("Native splash tween binding starts from the configured layer",
          "[event][script][splash][event-vm-live]") {
  const LiveVmFixture fixture;
  const SplashOpcodeStateFixture splash;
  ConfigureAndTweenLayerOne();
  const event::SplashTween tween = event::LiveSplashTween(1);
  // easing, elapsed, duration, then the x, y, scale and brightness starts
  // and deltas.
  CHECK(std::array<int, 11>{tween.easing_mode, tween.elapsed, tween.duration,
                            tween.start_x, tween.delta_x, tween.start_y,
                            tween.delta_y, tween.start_scale, tween.delta_scale,
                            tween.start_brightness, tween.delta_brightness} ==
        std::array<int, 11>{5, 0, 30, -256, 288, 254, -286, 0x1000, 0x1000,
                            0x90, 0x6F});
}

TEST_CASE("Native splash layer bindings advance without a set",
          "[event][script][splash][event-vm-live]") {
  const LiveVmFixture fixture;
  const SplashOpcodeStateFixture splash;
  event::SetLiveSplashTween(0, {.duration = 7});
  CHECK(RunSplashScript(
            {0x17, 0x00, 1, 2, 3, 4, 0x18, 1, 2, 3, 4, 0x00, 9, 0xF0}) == -1);
  CHECK(event::LiveSplashTween(0).duration == 7);
  CHECK_FALSE(VS::Render::LiveGimImagesPresent());
}

TEST_CASE("Native splash tween wait binding reads only the first three records",
          "[event][script][splash][event-vm-live]") {
  for (int slot = 0; slot < kSplashTweenSlots; ++slot) {
    CAPTURE(slot);
    const LiveVmFixture fixture;
    const SplashOpcodeStateFixture splash;
    event::SetLiveSplashTween(slot, {.duration = 1});
    CHECK(RunSplashScript({0x1A, 0xF0}) == (slot < 3 ? 0 : -1));
  }
}

TEST_CASE("Native splash free binding yields while a skip runs",
          "[event][script][splash][event-vm-live]") {
  for (const int skip : {0, 1, 2}) {
    CAPTURE(skip);
    const LiveVmFixture fixture;
    const SplashOpcodeStateFixture splash;
    event::LiveScriptExecution().skip = static_cast<event::CutsceneSkip>(skip);
    CHECK(RunSplashScript({0x19, 0xF0}) == (skip == 2 ? 1 : -1));
    CHECK_FALSE(VS::Render::LiveGimImagesPresent());
  }
}

namespace {
// Restores the room weather, the event weather tween and the muted
// ambience the environment opcodes write.
struct EnvironmentOpcodeStateFixture {
  VS::Field::RoomWeatherState weather = VS::Field::LoadLiveRoomWeatherState();
  event::WeatherTween tween = event::LiveWeatherTween();
  char suspended = event::isAmbientSoundSuspended;
  std::int16_t saved_sound = event::suspendedAmbientSoundId;

  EnvironmentOpcodeStateFixture() = default;
  ~EnvironmentOpcodeStateFixture() {
    VS::Field::StoreLiveRoomWeatherState(weather);
    event::StoreLiveWeatherTween(tween);
    event::isAmbientSoundSuspended = suspended;
    event::suspendedAmbientSoundId = saved_sound;
  }
  EnvironmentOpcodeStateFixture(const EnvironmentOpcodeStateFixture&) = delete;
  EnvironmentOpcodeStateFixture& operator=(
      const EnvironmentOpcodeStateFixture&) = delete;
  EnvironmentOpcodeStateFixture(EnvironmentOpcodeStateFixture&&) = delete;
  EnvironmentOpcodeStateFixture& operator=(EnvironmentOpcodeStateFixture&&) =
      delete;
};

// Binds the particle, variation and mute opcodes in both tables.
void RunEnvironmentScript(const Bytes& code) {
  const auto start = MountScript(CommandsFromCode(code));
  const std::array bindings{
      std::pair<std::uint8_t, Handler>{
          0x77, VS::Event::ScriptSetEnvironmentParticles},
      std::pair<std::uint8_t, Handler>{
          0x78, VS::Event::ScriptSetParticleVariationEnabled},
      std::pair<std::uint8_t, Handler>{0x7A,
                                       VS::Event::ScriptMuteEnvironmentSound},
      std::pair<std::uint8_t, Handler>{0xF0,
                                       VS::Event::CommandStopScriptContext},
  };
  for (const auto& [opcode, handler] : bindings) {
    NormalOpcodes()[opcode] = handler;
    SkipOpcodes()[opcode] = handler;
  }
  auto& host = event::LiveScriptVm();
  host.SetThreadCursor(0, start);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK_FALSE(host.ThreadCursor(0).Present());
}
}  // namespace

TEST_CASE("Native environment bindings restore the muted ambience",
          "[event][script][environment-commands][event-vm-live]") {
  const LiveVmFixture fixture;
  const EnvironmentOpcodeStateFixture environment;
  auto weather = VS::Field::LoadLiveRoomWeatherState();
  weather.ambient_sound_id = 0x55;
  weather.intensity = 0;
  weather.variation_enabled = 1;
  VS::Field::StoreLiveRoomWeatherState(weather);
  event::isAmbientSoundSuspended = 1;
  event::suspendedAmbientSoundId = -1;
  // Muting again keeps the saved sound, then the restore and the variation
  // write the room weather.
  RunEnvironmentScript({0x7A, 0x01, 0x78, 0x03, 0x7A, 0x00, 0xF0});
  const auto after = VS::Field::LoadLiveRoomWeatherState();
  CHECK(after.ambient_sound_id == -1);
  CHECK(after.variation_enabled == 2);
  CHECK(event::isAmbientSoundSuspended == 0);
  CHECK(event::suspendedAmbientSoundId == -1);
}

TEST_CASE("Native environment particle binding starts the event tween",
          "[event][script][environment-commands][event-vm-live]") {
  const LiveVmFixture fixture;
  const EnvironmentOpcodeStateFixture environment;
  auto weather = VS::Field::LoadLiveRoomWeatherState();
  weather.ambient_sound_id = -1;
  VS::Field::StoreLiveRoomWeatherState(weather);
  event::StoreLiveWeatherTween({.elapsed = 4,
                                .wind_direction = 100,
                                .wind_strength = 700,
                                .intensity = 9});
  RunEnvironmentScript({0x77, 0x23, 0xF0, 0x10, 30, 0xF0});
  const auto tween = event::LiveWeatherTween();
  CHECK(tween.elapsed == 0);
  CHECK(tween.duration == 30);
  CHECK(tween.start_intensity == 9);
  CHECK(tween.delta_intensity == -6);
  CHECK(tween.start_wind_strength == 700);
  CHECK(tween.delta_wind_strength == -124);
  CHECK(tween.start_wind_direction == 100);
  CHECK(tween.delta_wind_direction == -356);
}

TEST_CASE("Native wait bindings preserve countdown and tick resume state",
          "[event-vm-live][control-opcode]") {
  for (const int skip : {0, 2}) {
    for (const int thread : {0, 3}) {
      for (const bool guarded : {false, true}) {
        for (const int duration : {0, 1, 2, 255}) {
          CheckWaitScenario({skip, thread, guarded, duration});
        }
      }
    }
  }
}

TEST_CASE("Native tick binding preserves the existing byte selector policy",
          "[event-vm-live][control-opcode]") {
  for (const bool guarded : {false, true}) {
    for (int operand = 0; operand < 256; ++operand) {
      const LiveVmFixture fixture;
      const auto start =
          MountScript({InSlot(0xE3, {0xF1, static_cast<std::uint8_t>(operand)}),
                       Slot(0xF0)});
      VS::State::tickSpeed = 2;
      NormalOpcodes()[0xE3] =
          guarded ? TickSlotBridge : VS::Event::CommandSetTickSpeed;
      NormalOpcodes()[0xF0] = VS::Event::CommandStopScriptContext;
      auto& host = event::LiveScriptVm();
      host.SetThreadCursor(0, start);
      CHECK_FALSE(event::ExecuteLiveScriptThread(0));
      CHECK_FALSE(host.ThreadCursor(0).Present());
      CHECK(VS::State::tickSpeed == (operand == 4 ? 4 : 2));
    }
  }
}

TEST_CASE("Native context bindings preserve embedded child scheduling",
          "[event-vm-live][control-opcode]") {
  for (const int skip : {0, 2}) {
    for (const bool guarded : {false, true}) {
      const LiveVmFixture fixture;
      const auto start = PrepareContextScenario(skip, guarded);
      const event::ScriptLocation caller{start.region, 4, start.generation};
      const event::ScriptLocation child{start.region, 1, start.generation};
      CheckWaitDispatch(0);
      CheckThreadCursorMatches(0, caller);
      CheckThreadCursorMatches(3, child);
      for (const int remaining : {2, 1, 0}) {
        CheckWaitDispatch(3);
        CheckWaitDispatch(0);
        CheckWaitSnapshot(child, 3, remaining, remaining != 0);
        CheckThreadCursorMatches(
            0, remaining != 0 ? caller : event::ScriptLocation{});
      }
    }
  }
}

TEST_CASE("Native context wait bindings preserve all encoded release selectors",
          "[event-vm-live][control-opcode]") {
  for (const bool guarded : {false, true}) {
    for (int operand = 0; operand < 256; ++operand) {
      const LiveVmFixture fixture;
      const auto start = PrepareContextRelease(operand, guarded);
      const event::ScriptLocation target{start.region, 2, start.generation};
      CheckWaitDispatch(0);
      const bool released = (operand & 0x80) != 0;
      CheckThreadCursorMatches(0, released ? event::ScriptLocation{} : start);
      for (int thread = 1; thread < event::kScriptThreadCount; ++thread) {
        const bool cleared = released && thread == (operand & 3);
        CheckThreadCursorMatches(thread,
                                 cleared ? event::ScriptLocation{} : target);
      }
    }
  }
}

TEST_CASE("Native cached bindings preserve byte boundaries and branch targets",
          "[event-vm-live][control-opcode]") {
  for (const int skip : {0, 2}) {
    for (const bool guarded : {false, true}) {
      for (const int value : {0, 127, 128, 255}) {
        for (const bool equal : {false, true}) {
          const LiveVmFixture fixture;
          FlagDifferentialFixture flags;
          const auto operand =
              static_cast<std::uint8_t>(equal ? value : value ^ 1);
          PrepareCachedScenario(skip, guarded, operand);
          VS::State::SetLiveScriptFlag(511, static_cast<std::uint8_t>(value));
          CheckWaitDispatch(0);
          CheckThreadCursorMatches(0, {});
          CheckCachedOutcome(value, equal);
        }
      }
    }
  }
}

TEST_CASE("Frozen cached oracle rejects cache byte operand and target mutants",
          "[event-vm-live][event-branch-differential]") {
  const LiveVmFixture fixture;
  FlagDifferentialFixture flags;
  REQUIRE(CompareFrozenCachedBranch(128, 128));
  for (int mutation = 1; mutation <= 3; ++mutation) {
    CHECK_FALSE(CompareFrozenCachedBranch(128, 128, nullptr, mutation));
  }
}

TEST_CASE("Native loop bindings preserve wrapping countdown and frame yield",
          "[event-vm-live][control-opcode]") {
  for (const int skip : {0, 2}) {
    for (const bool guarded : {false, true}) {
      for (const int counter : {0, 15}) {
        for (const int initial : {0, 1, 2, 255}) {
          CheckLoopScenario({skip, guarded, static_cast<std::uint8_t>(counter),
                             static_cast<std::uint8_t>(initial)});
        }
      }
    }
  }
}

TEST_CASE("Native loop sentinel never touches the bounded counter bank",
          "[event-vm-live][control-opcode]") {
  for (const bool guarded : {false, true}) {
    const LiveVmFixture fixture;
    auto& host = event::LiveScriptVm();
    for (int counter = 0; counter < event::kLoopCounterCount; ++counter) {
      host.SetLoopCounter(counter, 0x55);
    }
    const auto start = PrepareLoopScenario({2, guarded, 0xFF, 7});
    const event::ScriptLocation back{start.region, 2, start.generation};
    for (int frame = 0; frame < 3; ++frame) {
      CheckWaitDispatch(0);
      CheckThreadCursorMatches(0, back);
      for (int counter = 0; counter < event::kLoopCounterCount; ++counter) {
        CheckLoopResult(static_cast<std::uint8_t>(counter), 0x55, false);
      }
    }
  }
}

TEST_CASE("Native arithmetic bindings preserve all operations and aliasing",
          "[event-vm-live][control-opcode]") {
  for (const int skip : {0, 2}) {
    for (const bool guarded : {false, true}) {
      for (const bool pair : {false, true}) {
        for (const bool alias : {false, true}) {
          CheckAllLiveFlagOperations({skip, guarded, pair, alias});
        }
      }
    }
  }
}

TEST_CASE("Native arithmetic bindings keep R3000 zero divisor byte results",
          "[event-vm-live][control-opcode]") {
  for (const bool guarded : {false, true}) {
    for (const bool pair : {false, true}) {
      for (const std::uint8_t operation : {0x30, 0x40}) {
        CheckLiveFlagOperation({1023, 511, 255, 0, operation, pair}, guarded,
                               0);
      }
    }
  }
}

TEST_CASE("Native flag branch bindings preserve all unsigned comparison modes",
          "[event-vm-live][control-opcode]") {
  for (const int skip : {0, 2}) {
    for (const bool guarded : {false, true}) {
      for (const bool pair : {false, true}) {
        for (const bool alias : {false, true}) {
          CheckLiveBranchOperations({skip, guarded, pair, alias});
        }
      }
    }
  }
}

TEST_CASE("Native shared jump binding reaches earlier and later targets",
          "[event-vm-live][control-opcode]") {
  for (const int skip : {0, 2}) {
    for (const bool guarded : {false, true}) {
      for (const std::uint32_t target : {0U, 15U, 31U, 35U, 49U, 63U}) {
        CheckNativeJumpTarget(target, guarded, skip);
      }
    }
  }
}

TEST_CASE("Native button yields match all original mask and byte pairs",
          "[event-vm-live][event-button-differential]") {
  const LiveVmFixture fixture;
  std::array<std::uint64_t, 2> fingerprints{0xCBF29CE484222325,
                                            0xCBF29CE484222325};
  for (int mask = 0; mask < 256; ++mask) {
    for (int value = 0; value < 256; ++value) {
      REQUIRE(CompareFrozenButtonWait(
          {static_cast<std::uint8_t>(mask), 0, 17,
           0xA5CD0000U | static_cast<std::uint32_t>(value), mask & 3, false},
          fingerprints));
    }
  }
  CHECK(fingerprints[0] == fingerprints[1]);
  CHECK(fingerprints[0] == 0x45DB1AECCD72B51C);
}

TEST_CASE("Native button timeouts match every original halfword counter",
          "[event-vm-live][event-button-differential]") {
  const LiveVmFixture fixture;
  std::array<std::uint64_t, 2> fingerprints{0xCBF29CE484222325,
                                            0xCBF29CE484222325};
  for (int remaining = 0; remaining < 65536; ++remaining) {
    for (const bool pressed : {false, true}) {
      REQUIRE(CompareFrozenButtonWait(
          {4, 255,
           static_cast<std::int16_t>(static_cast<std::uint16_t>(remaining)),
           0xA5CD0000U | (pressed ? 4U : 0U), remaining & 3, true},
          fingerprints));
    }
  }
  CHECK(fingerprints[0] == fingerprints[1]);
  CHECK(fingerprints[0] == 0x3E94AE9F58CCF5A6);
}

TEST_CASE("Native button timeouts match original initialization for every byte",
          "[event-vm-live][event-button-differential]") {
  const LiveVmFixture fixture;
  std::array<std::uint64_t, 2> fingerprints{0xCBF29CE484222325,
                                            0xCBF29CE484222325};
  for (int duration = 0; duration < 256; ++duration) {
    for (const std::uint32_t buttons : {0U, 4U, 255U}) {
      REQUIRE(
          CompareFrozenButtonWait({4, static_cast<std::uint8_t>(duration), 0,
                                   0xA5CD0000U | buttons, duration & 3, true},
                                  fingerprints));
    }
  }
  CHECK(fingerprints[0] == fingerprints[1]);
  CHECK(fingerprints[0] == 0x482D3AE966711625);
}

TEST_CASE(
    "Original button wait differential detects mask counter and clear mutants",
    "[event-vm-live][event-button-differential]") {
  const LiveVmFixture fixture;
  for (const auto& sample : {ButtonWaitSample{4, 3, 3, 0xA5CD0004U, 0, false},
                             ButtonWaitSample{4, 3, 3, 0xA5CD0004U, 3, true}}) {
    std::array<std::uint64_t, 2> fingerprints{0xCBF29CE484222325,
                                              0xCBF29CE484222325};
    CHECK_FALSE(CompareFrozenButtonWait(sample, fingerprints, 1));
  }
  std::array<std::uint64_t, 2> fingerprints{0xCBF29CE484222325,
                                            0xCBF29CE484222325};
  CHECK_FALSE(CompareFrozenButtonWait({4, 3, 3, 0xA5CD0000U, 1, true},
                                      fingerprints, 2));
  CHECK_FALSE(CompareFrozenButtonWait({4, 3, 1, 0xA5CD0004U, 2, true},
                                      fingerprints, 3));
}

TEST_CASE("Native button yield bindings preserve pressed masks and cursors",
          "[event-vm-live][control-opcode]") {
  for (const int skip : {0, 2}) {
    for (const bool guarded : {false, true}) {
      CheckLiveYieldMasks(guarded, skip);
    }
  }
}

TEST_CASE(
    "Native button timeout bindings preserve initialization and consumption",
    "[event-vm-live][control-opcode]") {
  for (const int skip : {0, 2}) {
    for (const bool guarded : {false, true}) {
      for (int thread = 0; thread < 4; ++thread) {
        CheckLiveTimeoutCounters(guarded, skip, thread);
      }
    }
  }
}

TEST_CASE("Native easing configuration matches every original packed byte",
          "[event-vm-live][event-easing-differential]") {
  const LiveVmFixture fixture;
  std::array<std::uint64_t, 2> fingerprints{0xCBF29CE484222325,
                                            0xCBF29CE484222325};
  for (int operand = 0; operand < 256; ++operand) {
    REQUIRE(
        CompareFrozenEasing(static_cast<std::uint8_t>(operand), fingerprints));
  }
  CHECK(fingerprints[0] == fingerprints[1]);
  CHECK(fingerprints[0] == 0x9DB56A489D7AD325);
}

TEST_CASE("Original easing differential detects slot family and sign mutants",
          "[event-vm-live][event-easing-differential]") {
  const LiveVmFixture fixture;
  for (const std::uint8_t mutation : {0x40, 0x10, 0x08}) {
    std::array<std::uint64_t, 2> fingerprints{0xCBF29CE484222325,
                                              0xCBF29CE484222325};
    CHECK_FALSE(CompareFrozenEasing(0x8D, fingerprints, mutation));
  }
}

TEST_CASE("Native easing configuration bindings preserve all encoded slots",
          "[event-vm-live][control-opcode]") {
  for (const int skip : {0, 2}) {
    for (const bool guarded : {false, true}) {
      CheckLiveEasingConfiguration(guarded, skip);
    }
  }
}

TEST_CASE("Native timer configuration bindings publish bounded timer records",
          "[event-vm-live][control-opcode]") {
  for (const int skip : {0, 2}) {
    for (const bool guarded : {false, true}) {
      CheckTimerConfigurationMatrix(guarded, skip);
    }
  }
}

TEST_CASE(
    "Native timer configuration bindings refuse invalid selectors before "
    "callbacks",
    "[event-vm-live][control-opcode]") {
  for (const bool guarded : {false, true}) {
    CheckLiveTimerConfiguration({2, 0, 0x01020300U, false, guarded, 0});
    CheckLiveTimerConfiguration({255, 0, 0x01020300U, false, guarded, 2});
    CheckLiveTimerConfiguration({0, 4, 0x01020300U, false, guarded, 0});
    CheckLiveTimerConfiguration({0, 255, 0x01020300U, false, guarded, 2});
    CheckLiveTimerConfiguration({255, 255, 0x01020300U, true, guarded, 0});
  }
}

TEST_CASE("Native timer configuration selects the original modes and scopes",
          "[event-vm-live][control-opcode]") {
  const LiveVmFixture fixture;
  const FlagDifferentialFixture flags;
  const auto start =
      MountScript({InSlot(0xE9, {0x5A, 1, 3, 1, 0, 0, 0}), Slot(0xE6)});
  NormalOpcodes()[0xE9] = VS::Event::ScriptConfigureTimer;
  NormalOpcodes()[0xE6] = VS::Event::CommandStopScriptContext;
  VS::State::sceneTimer = {};
  event::LiveScriptVm().SetThreadCursor(0, start);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  // Mode selector 1 counts down (battleTimerModes[1] == 2) and reset scope
  // selector 3 is battleTimerLifetimes[3] == 3
  // (src/BATTLE/BATTLE.PRG/4DEA8.c:2390).
  CHECK(VS::State::sceneTimer.mode == 2);
  CHECK(VS::State::sceneTimer.reset_scope == 3);
}

TEST_CASE("Native file wait bindings advance without a pending event file",
          "[event-vm-live][control-opcode]") {
  for (const int skip : {0, 2}) {
    for (const bool guarded : {false, true}) {
      for (const bool refused_load : {false, true}) {
        CheckLiveFileWait(guarded, skip, refused_load);
      }
    }
  }
}

TEST_CASE("Native chained load bindings discard the buffer of a refused load",
          "[event-vm-live][control-opcode]") {
  for (const int skip : {0, 2}) {
    for (const bool guarded : {false, true}) {
      CheckLiveChainedLoad(guarded, skip);
    }
  }
}

TEST_CASE("Native finish bindings report completion and restore field ticks",
          "[event-vm-live][control-opcode]") {
  for (const int skip : {0, 2}) {
    for (const bool guarded : {false, true}) {
      CheckLiveFinishEvent(guarded, skip);
    }
  }
}

TEST_CASE("Native invalid opcode bindings preserve diagnostic continuation",
          "[event-vm-live][control-opcode]") {
  for (const bool guarded : {false, true}) {
    const LiveVmFixture fixture;
    const auto start =
        MountScript({Slot(0xE9), InSlot(0xE3, {0xF1, 4}), Slot(0xE6)});
    NormalOpcodes()[0xE9] = guarded ? InvalidOpcodeSlotBridge
                                    : VS::Event::ScriptReportInvalidOpcode;
    NormalOpcodes()[0xE3] = VS::Event::CommandSetTickSpeed;
    NormalOpcodes()[0xE6] = VS::Event::CommandStopScriptContext;
    VS::State::tickSpeed = 2;
    event::LiveScriptVm().SetThreadCursor(0, start);
    CHECK_FALSE(event::ExecuteLiveScriptThread(0));
    CHECK_FALSE(event::LiveScriptVm().ThreadCursor(0).Present());
    CHECK(VS::State::tickSpeed == 4);
  }
}

TEST_CASE(
    "Native special bindings preserve force and undefined selector "
    "continuation",
    "[event-vm-live][control-opcode]") {
  for (const int skip : {0, 2}) {
    for (const bool guarded : {false, true}) {
      for (const std::uint8_t selector : {2, 18, 255}) {
        CheckLiveSpecialSelector(guarded, skip, selector);
      }
    }
  }
}

TEST_CASE(
    "Native special bindings retain timer and chained ownership callbacks",
    "[event-vm-live][control-opcode]") {
  for (const int skip : {0, 2}) {
    for (const bool guarded : {false, true}) {
      CheckLiveSpecialTimer(guarded, skip);
      CheckLiveSpecialDiscard(guarded, skip);
    }
  }
}

TEST_CASE("Native playback queries preserve every phase and start latch",
          "[event-vm-live][event-query]") {
  const LiveVmFixture fixture;
  auto& host = event::LiveScriptVm();
  for (int phase = 0; phase < 256; ++phase) {
    event::playbackPhase = static_cast<std::uint8_t>(phase);
    for (const bool confirmed : {false, true}) {
      event::isStartConfirmed = static_cast<std::uint8_t>(confirmed);
      CHECK(static_cast<int>(event::EventPlaybackState(host)) == phase);
      CHECK(event::RequestEventStart(host) == 1);
      CHECK(host.StartConfirmed() == (confirmed || phase == 1));
    }
  }
}

TEST_CASE("Native pending selectors preserve source and halfword bits",
          "[event-vm-live][event-query]") {
  const LiveVmFixture fixture;
  auto& host = event::LiveScriptVm();
  for (int source = 0; source < 16; ++source) {
    for (const int id : {0, 1, 0xFFF, 0x1000, 0x7FFF, 0x8000, 0xFFFF}) {
      event::eventSource = static_cast<std::uint16_t>(source);
      event::eventId =
          static_cast<std::int16_t>(static_cast<std::uint16_t>(id));
      CHECK(static_cast<std::uint16_t>(event::PendingEventSelector(host)) ==
            static_cast<std::uint16_t>((source << 12) | id));
    }
  }
}

TEST_CASE("Native actor reference adapter preserves slot and special selectors",
          "[event-vm-live][event-actor-reference]") {
  const LiveVmFixture fixture;
  const auto symbols = VS::Content::ModuleSymbols();
  CHECK(
      content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG", 0x800BFE50) ==
      reinterpret_cast<const void*>(&event::ResolveLiveScriptActorReference));
  for (int reference = 0x1000; reference < 65536; ++reference) {
    const int expected = (reference >> 12) == 1 ? reference & 31 : reference;
    CHECK(event::ResolveLiveScriptActorReference(
              static_cast<std::uint16_t>(reference)) == expected);
  }
}

TEST_CASE("Native queue helper refuses an event file the data store lacks",
          "[event-vm-live][event-queue-init]") {
  for (const auto destination :
       {event::EventBuffer::kScript, event::EventBuffer::kChained}) {
    const LiveVmFixture fixture;
    const content::DataStore::ScopedOverride no_data;
    const auto start =
        MountScript({test_support::CommandFromBytes({0xF0, 0x55})});
    auto& host = event::LiveScriptVm();
    host.SetEventId(1);
    if (destination == event::EventBuffer::kChained) {
      REQUIRE(host.AllocateChainedEventBuffer());
    }
    CHECK_FALSE(event::QueueEventScriptLoad(destination, host));
    CHECK(host.EventFile() == event::EventFileStatus::kNone);
    host.ReleaseEventFile();
    CHECK_FALSE(host.AdoptChainedEvent());
    CheckMountedTags({0x55}, start.generation);
  }
}

namespace {
void CheckInitializedLiveScriptState(event::ScriptVmHost& host) {
  CHECK(host.EventFile() == event::EventFileStatus::kNone);
  CHECK(host.Phase() == event::PlaybackPhase::kIdle);
  CHECK_FALSE(host.StartConfirmed());
  CHECK_FALSE(host.MainThreadFinished());
  CHECK_FALSE(host.ChainedEventLoaded());
  CHECK_FALSE(host.SubroutineReturn().Present());
  // Initialization discarded the chained buffer.
  CHECK(host.AllocateChainedEventBuffer());
}

void CheckInitializedLiveThread(event::ScriptVmHost& host, int thread) {
  CHECK_FALSE(host.ThreadCursor(thread).Present());
  CHECK(host.WaitFrames(thread) == 0);
}
}  // namespace

TEST_CASE("Native opcode initialization cancels staging and resets all threads",
          "[event-vm-live][event-queue-init]") {
  const LiveVmFixture fixture;
  const content::DataStore::ScopedOverride no_data;
  const auto start = MountScript({Slot(0xF0)});
  auto& host = event::LiveScriptVm();
  REQUIRE(host.AllocateChainedEventBuffer());
  host.SetPhase(event::PlaybackPhase::kRunning);
  host.SetStartConfirmed(true);
  host.SetMainThreadFinished(true);
  host.SetChainedEventLoaded(true);
  host.SetSubroutineReturn(start);
  for (int thread = 0; thread < 4; ++thread) {
    host.SetThreadCursor(thread, start);
    host.SetWaitFrames(thread, 17);
  }
  REQUIRE(event::InitializeLiveScriptOpcodeTable());
  CheckInitializedLiveScriptState(host);
  for (int thread = 0; thread < 4; ++thread) {
    CheckInitializedLiveThread(host, thread);
  }
}

namespace {
struct InterpolationEntrySample {
  int mode = 0;
  int frame = 0;
  int duration = 0;
};

void CheckRetainedInterpolationEntry(InterpolationEntrySample sample,
                                     event::ScriptVmHost& host) {
  const auto curve_mode = static_cast<std::int16_t>(sample.mode);
  const auto curve_frame = static_cast<std::int16_t>(sample.frame);
  const auto curve_duration = static_cast<std::int16_t>(sample.duration);
  CHECK(VS::Event::EvaluateInterpolationCurveEntry(curve_mode, curve_frame,
                                                   curve_duration) ==
        event::EvaluateInterpolationCurve(curve_mode, curve_frame,
                                          curve_duration, host));
}
}  // namespace

TEST_CASE("Retained interpolation entry resolves and matches the typed core",
          "[event-vm-live][event-native-entries]") {
  const LiveVmFixture fixture;
  auto& host = event::LiveScriptVm();
  const auto symbols = VS::Content::ModuleSymbols();
  CHECK(
      content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG", 0x800BFEBC) ==
      reinterpret_cast<const void*>(
          &VS::Event::EvaluateInterpolationCurveEntry));
  for (int slot = 0; slot < 4; ++slot) {
    host.SetCustomEasingCurve(slot,
                              {.family = static_cast<std::uint8_t>(slot),
                               .power = static_cast<std::int8_t>(slot - 2)});
  }
  for (const int mode : {-1, 0, 1, 2, 3, 4, 5, 6, 7, 8}) {
    for (const int frame : {-1, 0, 1, 3, 30, 100}) {
      for (const int duration : {0, 2, 30}) {
        CheckRetainedInterpolationEntry({mode, frame, duration}, host);
      }
    }
  }
}

TEST_CASE(
    "Retained room trigger entry preserves typed status and direct requests",
    "[event-vm-live][event-native-entries]") {
  const LiveVmFixture fixture;
  auto& host = event::LiveScriptVm();
  const auto symbols = VS::Content::ModuleSymbols();
  CHECK(
      content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG", 0x800BEC58) ==
      reinterpret_cast<const void*>(
          &VS::Event::EvaluateRoomEventTriggersEntry));
  for (int phase = 0; phase < 5; ++phase) {
    host.SetPhase(static_cast<event::PlaybackPhase>(phase));
    CHECK(VS::Event::EvaluateRoomEventTriggersEntry(0xFF, 0, nullptr, 0) ==
          (phase == 0 ? 0 : 2));
  }
  CHECK(VS::Event::EvaluateRoomEventTriggersEntry(0x40, 0x1234, nullptr, 0) ==
        1);
  CHECK(host.EventId() == 0x1234);
  CHECK(host.Source() == event::EventSource::kEventFile);
  CHECK(host.Phase() == event::PlaybackPhase::kRequested);
  CHECK(event::isDirectEventRequest == 1);
}

TEST_CASE("Native button store bindings preserve selectors and input bytes",
          "[event-vm-live][control-opcode]") {
  for (const int skip : {0, 2}) {
    for (const bool guarded : {false, true}) {
      for (const int operand :
           {0, 511, 1023, 0x7FFF, 0x8000, 0x81FF, 0x83FF, 0xFFFF}) {
        CheckLiveButtonStore(operand, guarded, skip);
      }
    }
  }
}

TEST_CASE("Native cutscene begin bindings preserve music bits and forced yield",
          "[event-vm-live][control-opcode]") {
  for (const int skip : {0, 2}) {
    for (const bool guarded : {false, true}) {
      CheckLiveCutsceneBegin(guarded, skip);
    }
  }
}

TEST_CASE("Native cutscene end bindings preserve skip snapshots and targets",
          "[event-vm-live][control-opcode]") {
  for (const bool guarded : {false, true}) {
    for (const int previous : {0, 1, 2, 3, 128, 255}) {
      for (const std::uint32_t target : {0U, 31U, 35U, 63U}) {
        CheckLiveCutsceneEnd({previous, target, guarded, true});
      }
      CheckLiveCutsceneEnd({previous, 0, guarded, false});
    }
  }
}

TEST_CASE("Native saved return binding preserves missing and stale locations",
          "[event-vm-live][control-opcode]") {
  for (const bool guarded : {false, true}) {
    for (const int mode : {0, 1, 2}) {
      const LiveVmFixture fixture;
      const auto start =
          MountScript({Slot(0xE8), InSlot(0xE3, {0xF1, 4}), Slot(0xE6)});
      NormalOpcodes()[0xE8] = guarded ? NativeReturnSlotBridge
                                      : VS::Event::ScriptReturnToSavedAddress;
      NormalOpcodes()[0xE3] = VS::Event::CommandSetTickSpeed;
      NormalOpcodes()[0xE6] = VS::Event::CommandStopScriptContext;
      VS::State::tickSpeed = 2;
      auto& host = event::LiveScriptVm();
      if (mode != 0) {
        host.SetSubroutineReturn(
            {start.region, 2, start.generation + (mode == 2 ? 1 : 0)});
      }
      host.SetThreadCursor(0, start);
      CHECK_FALSE(event::ExecuteLiveScriptThread(0));
      CHECK_FALSE(host.ThreadCursor(0).Present());
      CHECK(VS::State::tickSpeed == (mode == 0 ? 4 : 2));
    }
  }
}

namespace {
// A jump at index 0 over the stop at index 1 to the stop at index 2.
std::vector<Command> JumpOverScript() {
  return {test_support::CommandFromBytes({0x42, 2, 0}), Slot(0xF0), Slot(0xF0)};
}
}  // namespace

TEST_CASE("Live VM dispatch carries typed jumps without pointer results",
          "[event-vm-live]") {
  const LiveVmFixture fixture;
  const auto start = MountScript(JumpOverScript());
  observations = 0;
  NormalOpcodes()[0x42] = ObserveJump;
  NormalOpcodes()[0xF0] = ObserveStop;
  event::LiveScriptVm().SetThreadCursor(0, start);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK(observations == 2);
  CHECK(observed[0] == start);
  CHECK(observed[1] ==
        event::ScriptLocation{start.region, 2, start.generation});
  CHECK_FALSE(event::LiveScriptVm().ThreadCursor(0).Present());
}

TEST_CASE("Live VM routes the original control handler through typed dispatch",
          "[event-vm-live]") {
  const LiveVmFixture fixture;
  const auto start = MountScript(JumpOverScript());
  observations = 0;
  NormalOpcodes()[0x42] = VS::Event::ScriptJumpForward;
  NormalOpcodes()[0xF0] = ObserveStop;
  event::LiveScriptVm().SetThreadCursor(0, start);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  REQUIRE(observations == 1);
  CHECK(observed[0] ==
        event::ScriptLocation{start.region, 2, start.generation});
}

TEST_CASE("Live VM selects typed control handlers from the skip table",
          "[event-vm-live]") {
  const LiveVmFixture fixture;
  const auto start = MountScript(JumpOverScript());
  observations = 0;
  event::LiveScriptExecution().skip = event::CutsceneSkip::kSkipping;
  NormalOpcodes()[0x42] = MalformedJump;
  SkipOpcodes()[0x42] = VS::Event::ScriptJumpForward;
  SkipOpcodes()[0xF0] = ObserveStop;
  event::LiveScriptVm().SetThreadCursor(0, start);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  REQUIRE(observations == 1);
  CHECK(observed[0] ==
        event::ScriptLocation{start.region, 2, start.generation});
}

TEST_CASE("Live VM original loop handler obeys the bounded counter contract",
          "[event-vm-live]") {
  const LiveVmFixture fixture;
  const auto start = MountScript({InSlot(0xE1, {0x49, 20, 7}), Slot(0xF0)});
  observations = 0;
  auto& counters = event::LiveScriptExecution().loop_counters;
  std::ranges::fill(counters, 0x55);
  NormalOpcodes()[0xE1] = VS::Event::ScriptSetLoopCounter;
  NormalOpcodes()[0xF0] = ObserveStop;
  event::LiveScriptVm().SetThreadCursor(0, start);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK(std::ranges::all_of(counters,
                            [](std::uint8_t count) { return count == 0x55; }));
  CHECK(observations == 1);
}

TEST_CASE("Live VM original return handler uses the owned native location",
          "[event-vm-live]") {
  const LiveVmFixture fixture;
  const auto start = MountScript({Slot(0xE1), Slot(0xF3), Slot(0xF0)});
  observations = 0;
  NormalOpcodes()[0xE1] = VS::Event::ScriptReturnToSavedAddress;
  NormalOpcodes()[0xF3] = ObserveStop;
  NormalOpcodes()[0xF0] = ObserveStop;
  auto& host = event::LiveScriptVm();
  host.SetSubroutineReturn({start.region, 2, start.generation});
  host.SetThreadCursor(0, start);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  REQUIRE(observations == 1);
  CHECK(observed[0] ==
        event::ScriptLocation{start.region, 2, start.generation});
}

TEST_CASE("Legacy easing entry reads the native owned custom curve",
          "[event-vm-live]") {
  const LiveVmFixture fixture;
  event::LiveScriptVm().SetCustomEasingCurve(0, {0, 1});
  CHECK(VS::Event::EvaluateInterpolationCurveEntry(4, 1, 2) == 1024);
}

TEST_CASE("Live VM stops a thread on a malformed jump or unregistered opcode",
          "[event-vm-live]") {
  for (const bool registered : {true, false}) {
    const LiveVmFixture fixture;
    const auto start =
        MountScript({test_support::CommandFromBytes({0x42, 0, 0})});
    NormalOpcodes()[0x42] = registered ? MalformedJump : nullptr;
    event::LiveScriptVm().SetThreadCursor(0, start);
    CHECK_FALSE(event::ExecuteLiveScriptThread(0));
    CHECK_FALSE(event::LiveScriptVm().ThreadCursor(0).Present());
  }
}

namespace {
// Runs thread 0 until its stop opcode is observed; returns the frames taken.
int FramesUntilStop() {
  observations = 0;
  int frames = 0;
  while (observations == 0 && frames < 16) {
    CHECK_FALSE(event::ExecuteLiveScriptThread(0));
    ++frames;
  }
  return frames;
}

// Puts every thread mid-script with all execution state in use.
void DirtyLiveExecution(const event::ScriptLocation& start) {
  auto& host = event::LiveScriptVm();
  auto& execution = event::LiveScriptExecution();
  for (int thread = 0; thread < event::kScriptThreadCount; ++thread) {
    host.SetThreadCursor(thread, start);
  }
  host.SetSubroutineReturn(start);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  REQUIRE(execution.wait_frames[0] != 0);
  execution.loop_counters.fill(3);
  execution.cached_flag = 5;
  execution.skip = event::CutsceneSkip::kSkipping;
  execution.skip_forced = true;
  execution.stops_music_on_skip = true;
  execution.main_thread_finished = true;
  host.SetPhase(event::PlaybackPhase::kRunning);
  REQUIRE(event::LiveCutsceneSkipping());
}

void CheckLiveCursorsCancelled() {
  const auto& host = event::LiveScriptVm();
  for (int thread = 0; thread < event::kScriptThreadCount; ++thread) {
    CHECK_FALSE(host.ThreadCursor(thread).Present());
  }
  CHECK_FALSE(host.SubroutineReturn().Present());
  CHECK(host.Phase() == event::PlaybackPhase::kIdle);
}

void CheckLiveExecutionCancelled() {
  const auto& execution = event::LiveScriptExecution();
  CHECK(std::ranges::all_of(execution.wait_frames,
                            [](std::int16_t wait) { return wait == 0; }));
  CHECK(std::ranges::all_of(execution.loop_counters,
                            [](std::uint8_t count) { return count == 0; }));
  CHECK(execution.cached_flag == 0);
  CHECK(execution.skip == event::CutsceneSkip::kNone);
  CHECK_FALSE(execution.skip_forced);
  CHECK_FALSE(execution.stops_music_on_skip);
  CHECK_FALSE(execution.main_thread_finished);
  CHECK_FALSE(event::LiveCutsceneSkipping());
}
}  // namespace

TEST_CASE("Live VM cancellation stops every thread and clears its state",
          "[event-vm-live][session-reset][issue-59]") {
  const LiveVmFixture fixture;
  const auto start = MountScript({InSlot(0xE2, {0xF0, 4}), Slot(0xF0)});
  NormalOpcodes()[0xE2] = event::CommandWaitFrames;
  NormalOpcodes()[0xF0] = ObserveStop;
  auto& host = event::LiveScriptVm();
  host.SetThreadCursor(0, start);
  const int fresh_frames = FramesUntilStop();
  REQUIRE(observations == 1);
  REQUIRE(fresh_frames > 1);
  DirtyLiveExecution(start);

  event::CancelLiveScriptExecution();

  CheckLiveCursorsCancelled();
  CheckLiveExecutionCancelled();
  CHECK(event::UpdateLiveEventPlayback() == 0);
  CheckMountedGeneration(start.generation);

  // Re-entry runs the still-mounted script as a fresh execution: the
  // cancelled wait does not carry over.
  host.SetThreadCursor(0, start);
  CHECK(FramesUntilStop() == fresh_frames);
  CHECK(observed[0] ==
        event::ScriptLocation{start.region, 1, start.generation});
}

TEST_CASE("Live VM reset cancels execution and unmounts its sources",
          "[event-vm-live][session-reset][issue-59]") {
  const LiveVmFixture fixture;
  const auto start = MountScript({InSlot(0xE2, {0xF0, 4}), Slot(0xF0)});
  auto& host = event::LiveScriptVm();
  auto& execution = event::LiveScriptExecution();
  host.SetThreadCursor(1, start);
  execution.wait_frames[1] = 9;
  execution.skip = event::CutsceneSkip::kSkippable;
  host.SetPhase(event::PlaybackPhase::kRunning);

  event::ResetLiveScriptRuntime();

  CHECK_FALSE(host.ThreadCursor(1).Present());
  CHECK(execution.wait_frames[1] == 0);
  CHECK(execution.skip == event::CutsceneSkip::kNone);
  CHECK(host.Phase() == event::PlaybackPhase::kIdle);
  CHECK_FALSE(event::LeaseLiveScriptSource(event::ScriptRegion::kEventScript));
}

TEST_CASE("Live VM data leases retain their program across rebinding and reset",
          "[event-vm-live][script-sources]") {
  const LiveVmFixture fixture;
  auto& host = event::LiveScriptVm();
  std::weak_ptr<const event::ScriptProgram> old_lifetime;
  host.SetScriptData(test_support::MountLiveEventScript(TaggedDataProgram(0x11),
                                                        &old_lifetime));
  auto lease = event::LeaseLiveScriptData().value();
  std::weak_ptr<const event::ScriptProgram> new_lifetime;
  host.SetScriptData(test_support::MountLiveEventScript(TaggedDataProgram(0x44),
                                                        &new_lifetime));
  CheckDataTag(*event::LeaseLiveScriptData().value(), 0x44);
  event::ResetLiveScriptRuntime();
  CHECK(new_lifetime.expired());
  CHECK_FALSE(old_lifetime.expired());
  CheckDataTag(*lease, 0x11);
  lease.reset();
  CHECK(old_lifetime.expired());
}

TEST_CASE("Live VM data access rejects absent data and invalid indices",
          "[event-vm-live][script-sources]") {
  const LiveVmFixture fixture;
  CheckDataError(event::LeaseLiveScriptData(),
                 event::ScriptSourceError::kMissingOwner);
  const auto program = TaggedDataProgram(0x11);
  CHECK_FALSE(event::ProgramDialogLine(*program, 1).has_value());
  for (const int style :
       {-1, event::kTextBoxFrameStyleFirst - 1,
        event::kTextBoxFrameStyleFirst + 1, event::kTextBoxFrameStyleCount}) {
    CHECK(event::ProgramFrameStyle(*program, style) == nullptr);
  }
  for (const int pattern : {-1, 6, event::kVibrationPatternSlots}) {
    CHECK(event::ProgramVibration(*program, pattern) == nullptr);
  }
}

TEST_CASE("Live VM data bindings reject stale and out of range locations",
          "[event-vm-live][script-sources]") {
  const LiveVmFixture fixture;
  auto& host = event::LiveScriptVm();
  const auto location =
      test_support::MountLiveEventScript(TaggedDataProgram(0x11));
  host.SetScriptData(location);
  const auto lease = event::LeaseLiveScriptData().value();
  auto stale = location;
  ++stale.generation;
  auto past_end = location;
  past_end.index = 1;
  for (const auto& rejected : {stale, past_end, event::ScriptLocation{}}) {
    host.SetScriptData(location);
    REQUIRE(event::LeaseLiveScriptData());
    host.SetScriptData(rejected);
    CheckDataError(event::LeaseLiveScriptData(),
                   event::ScriptSourceError::kMissingOwner);
  }
  CheckDataTag(*lease, 0x11);
}

TEST_CASE("Live VM restores the outer typed invocation after nested dispatch",
          "[event-vm-live][diagnostics][event-dispatch]") {
  const LiveVmFixture fixture;
  SceneLogCapture capture;
  const auto start = MountScript(
      {test_support::CommandFromBytes({0x42, 1, 0}), Slot(0xF0), Slot(0xF0)});
  observations = 0;
  nestedFinished = false;
  NormalOpcodes()[0x42] = NestedJump;
  NormalOpcodes()[0xF0] = ObserveStop;
  auto& host = event::LiveScriptVm();
  host.SetThreadCursor(0, start);
  host.SetThreadCursor(1, {start.region, 2, start.generation});
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK(nestedFinished);
  CHECK(observations == 2);
  CHECK(observed[0] ==
        event::ScriptLocation{start.region, 2, start.generation});
  CHECK(observed[1] ==
        event::ScriptLocation{start.region, 1, start.generation});
  CHECK_FALSE(host.ThreadCursor(0).Present());
  CHECK_FALSE(host.ThreadCursor(1).Present());
  CheckNestedTrace(capture);
}

TEST_CASE(
    "Production dispatch traces normal and skipped commands without changing "
    "execution",
    "[event-vm-live][diagnostics][event-dispatch]") {
  for (const bool enabled : {false, true}) {
    for (const bool skip : {false, true}) {
      CAPTURE(enabled, skip);
      const LiveVmFixture fixture;
      SceneLogCapture capture(enabled);
      const auto start = PrepareTraceDispatch(skip);
      CHECK_FALSE(event::ExecuteLiveScriptThread(0));
      CHECK(VS::State::tickSpeed == 4);
      CHECK_FALSE(event::LiveScriptVm().ThreadCursor(0).Present());
      if (enabled) {
        CheckDispatchTrace(capture, start, skip);
      } else {
        CheckTracePairs(capture, 0);
      }
    }
  }
}

TEST_CASE("Production dispatch pairs repeated waits with their typed results",
          "[event-vm-live][diagnostics][event-dispatch]") {
  const LiveVmFixture fixture;
  SceneLogCapture capture;
  const auto start = MountScript({InSlot(0xE2, {0xF0, 2}), Slot(0xE6)});
  NormalOpcodes()[0xE2] = event::CommandWaitFrames;
  NormalOpcodes()[0xE6] = event::CommandStopScriptContext;
  event::LiveScriptExecution().wait_frames[0] = 0;
  event::LiveScriptVm().SetThreadCursor(0, start);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK(event::LiveScriptVm().ThreadCursor(0) == start);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK(event::LiveScriptVm().ThreadCursor(0) == start);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK_FALSE(event::LiveScriptVm().ThreadCursor(0).Present());
  CheckTracePairs(capture, 4);
  const std::array flows{"wait", "wait", "advance", "thread_finished"};
  for (std::size_t index = 0; index < flows.size(); ++index) {
    CHECK(nlohmann::json::parse(capture.results[index]).at("flow") ==
          flows[index]);
  }
}

namespace {
// Checks the trace snapshots the jump's arguments under the generation it
// ran in, and its result targets the replacement source.
void CheckReplacedSourceTrace(const SceneLogCapture& capture,
                              event::ScriptLocation start) {
  CheckTracePairs(capture, 2);
  const auto before = nlohmann::json::parse(capture.commands[0]);
  const auto after = nlohmann::json::parse(capture.commands[1]);
  CHECK(before.at("op") == "jump");
  CHECK(before.at("arguments") == nlohmann::json({{"target", 0x1234}}));
  CHECK(before.at("generation") == start.generation);
  CHECK(after.at("generation") == start.generation + 1);
  CHECK(before.at("index") == 0);
  const auto result = nlohmann::json::parse(capture.results[0]);
  CHECK(result.at("flow") == "jump_to");
  CHECK(result.at("target") ==
        nlohmann::json({{"region", "event_script"},
                        {"index", 0},
                        {"generation", start.generation + 1}}));
}
}  // namespace

TEST_CASE("Dispatch snapshots arguments before a script source is replaced",
          "[event-vm-live][diagnostics][event-dispatch]") {
  const LiveVmFixture fixture;
  SceneLogCapture capture;
  std::weak_ptr<const event::ScriptProgram> lifetime;
  const auto start = MountScript(
      {test_support::CommandFromBytes({0x42, 0x34, 0x12})}, &lifetime);
  NormalOpcodes()[0x42] = ReplaceTracedScript;
  NormalOpcodes()[0xE6] = event::CommandStopScriptContext;
  event::LiveScriptVm().SetThreadCursor(0, start);
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK(lifetime.expired());
  CheckReplacedSourceTrace(capture, start);
}

TEST_CASE("Live room import owns entry data and preserves ongoing room scripts",
          "[event-vm-live][room-triggers][script-sources]") {
  const LiveRoomFixture fixture;
  const auto mounted = ImportTestRoomSources();
  event::roomChangeState = 1;
  const auto ignored_entry = InvalidEntryScript();
  const auto next_doors = test_support::DoorScripts({{0x33}});
  REQUIRE(event::ImportLiveRoomScripts(
              {.entry_script = &ignored_entry, .door_scripts = next_doors}) ==
          event::RoomEventLoadResult::kContinuingEvent);
  CHECK(VS::State::LiveScriptFlag(32) == 0);
  CheckRoomEntryState(event::PlaybackPhase::kIdle, 2, false);
  const std::weak_ptr new_room = event::LiveRoomScriptSections();
  CheckContinuingRoomSources(mounted.main_generation, mounted.door_generation);
  event::FreeLiveRoomScripts();
  CHECK_FALSE(event::LiveRoomScriptSections());
  CHECK(new_room.expired());
  CHECK_FALSE(mounted.room.expired());
  event::ResetLiveScriptRuntime();
  CHECK(mounted.room.expired());
}

TEST_CASE("Live room import rejects invalid entry before changing state",
          "[event-vm-live][room-triggers][script-sources]") {
  const LiveRoomFixture fixture;
  const auto entry = test_support::TaggedScript({0x11});
  REQUIRE(event::ImportLiveRoomScripts({.entry_script = &entry}) ==
          event::RoomEventLoadResult::kReady);
  const auto room = event::LiveRoomScriptSections();
  const auto generation =
      event::LeaseLiveScriptSource(event::ScriptRegion::kEventScript)
          .value()
          .Generation();
  MarkRoomStopPending();
  const auto invalid = InvalidEntryScript();
  const auto refused = event::ImportLiveRoomScripts({.entry_script = &invalid});
  REQUIRE_FALSE(refused.has_value());
  if (!refused) {
    CHECK(refused.error().reason == event::RoomEventRefusal::kEntryScript);
  }
  CHECK(event::LiveRoomScriptSections() == room);
  CheckMountedTags({0x11}, generation);
  CheckRoomEntryState(event::PlaybackPhase::kRunning, 3, true);
  CHECK(VS::State::LiveScriptFlag(32) == 0x55);
  CHECK(VS::State::LiveScriptFlag(0xA9) == 0x66);
}

TEST_CASE("Live room import commits stop transitions and accepts empty rooms",
          "[event-vm-live][room-triggers][script-sources]") {
  const LiveRoomFixture fixture;
  std::weak_ptr<const event::ScriptProgram> previous;
  const auto old_source = MountScript({Slot(0xF0)}, &previous);
  MarkRoomStopPending();
  const auto entry = test_support::TaggedScript({0x22});
  REQUIRE(event::ImportLiveRoomScripts({.entry_script = &entry}) ==
          event::RoomEventLoadResult::kReady);
  CHECK(previous.expired());
  CheckMountedTags({0x22}, old_source.generation + 1);
  CheckRoomEntryState(event::PlaybackPhase::kIdle, 0, false);
  CHECK(VS::State::LiveScriptFlag(32) == 0);
  CHECK(VS::State::LiveScriptFlag(0xA9) == 0);
  REQUIRE(event::ImportLiveRoomScripts({}) ==
          event::RoomEventLoadResult::kReady);
  const auto empty = event::LiveRoomScriptSections();
  REQUIRE(empty);
  CHECK(std::make_tuple(
            empty->Triggers().empty(), empty->EntryProgram() == nullptr,
            empty->HasDoorScript(0)) == std::make_tuple(true, true, false));
  CHECK(event::hasRoomEntryScript == 0);
  CheckMountedTags({0x22}, old_source.generation + 1);
}

TEST_CASE("Live room import runs an entry script past the original size limit",
          "[event-vm-live][room-triggers][script-sources]") {
  const LiveRoomFixture fixture;
  constexpr std::size_t kWaits = 5000;
  const auto entry = test_support::ScriptOfInstructions(kWaits, 0x55);
  REQUIRE(event::ImportLiveRoomScripts({.entry_script = &entry}) ==
          event::RoomEventLoadResult::kReady);
  CHECK(event::hasRoomEntryScript == 1);
  std::uint64_t generation = 0;
  {
    const auto source =
        event::LeaseLiveScriptSource(event::ScriptRegion::kEventScript);
    REQUIRE(source);
    REQUIRE(source->Program() != nullptr);
    CHECK(source->Program()->commands.size() == kWaits + 1);
    generation = source->Generation();
  }
  countedWaits = 0;
  NormalOpcodes()[test_support::kTagOpcode] = CountWait;
  NormalOpcodes()[test_support::kEndOpcode] = event::CommandStopScriptContext;
  auto& host = event::LiveScriptVm();
  host.SetThreadCursor(0, {event::ScriptRegion::kEventScript, 0, generation});
  CHECK_FALSE(event::ExecuteLiveScriptThread(0));
  CHECK(countedWaits == kWaits);
  CHECK_FALSE(host.ThreadCursor(0).Present());
}

namespace {
// Plays event file `id` of the open store through the production phases: the
// starting phase queues its program, the loading phase releases it to the
// main thread, which then runs to its end.
void PlayEventFile(std::int16_t id) {
  auto& host = event::LiveScriptVm();
  host.SetSource(event::EventSource::kEventFile);
  host.SetEventId(id);
  host.SetPhase(event::PlaybackPhase::kStarting);
  CHECK(event::UpdateLiveEventPlayback() == 2);
  REQUIRE(host.Phase() == event::PlaybackPhase::kLoading);
  CHECK(host.EventFile() == event::EventFileStatus::kReady);
  CHECK(event::UpdateLiveEventPlayback() == 2);
  REQUIRE(host.Phase() == event::PlaybackPhase::kRunning);
  CHECK(event::ExecuteLiveScriptThread(0));
}
}  // namespace

// The edit demonstration of #202: event 404 (EVENT/0404.EVT) assigns 0 to
// flag 166 and finishes. Its JSON, edited to assign 7, plays through the
// production event file path with no EVT bytes and writes 7.
TEST_CASE("An edited event file plays its new value through production",
          "[event-vm-live][event-script][extract]") {
  const auto models = test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  const auto& extracted = test_support::ExtractedSharedStore(*models);
  const auto original = nlohmann::json::parse(test_support::ReadTestFile(
      extracted.Root() / content::EventPath("event-0404")));
  const auto source = test_support::ReadTestFile(extracted.Root() / "disc" /
                                                 "EVENT" / "0404.EVT");
  constexpr int kFlag = 166;
  REQUIRE(original.at(nlohmann::json::json_pointer(
              "/script/instructions/0/flag")) == kFlag);
  REQUIRE(original.at(nlohmann::json::json_pointer(
              "/script/instructions/0/operand")) == 0);
  const int saved = VS::State::LiveScriptFlag(kFlag);
  for (const int operand : {0, 7}) {
    CAPTURE(operand);
    auto document = original;
    document["script"]["instructions"][0]["operand"] = operand;
    const test_support::ScratchDataRoot root("event-edit");
    test_support::PublishEvent(root, document, source);
    const LiveVmFixture fixture;
    VS::State::SetLiveScriptFlag(kFlag, 0x55);
    PlayEventFile(404);
    CHECK(VS::State::LiveScriptFlag(kFlag) == operand);
  }
  VS::State::SetLiveScriptFlag(kFlag, saved);
}
// The native event can pass what the EVT form holds: 20,000 additions after
// the assignment make the event larger than the 65,535 bytes its header's
// offsets reach, and production still plays every one.
TEST_CASE("An event file past the original byte form plays through production",
          "[event-vm-live][event-script][extract]") {
  const auto models = test_support::ExtractedModels();
  if (!models) SKIP("Extracted Native/data is unavailable");
  const auto& extracted = test_support::ExtractedSharedStore(*models);
  auto document = nlohmann::json::parse(test_support::ReadTestFile(
      extracted.Root() / content::EventPath("event-0404")));
  const auto source = test_support::ReadTestFile(extracted.Root() / "disc" /
                                                 "EVENT" / "0404.EVT");
  constexpr int kFlag = 166;
  constexpr std::size_t kAdditions = 20'000;
  auto& instructions = document["script"]["instructions"];
  const nlohmann::json addition{{"op", "apply_flag_operation_immediate"},
                                {"operation", "add"},
                                {"flag", kFlag},
                                {"operand", 1}};
  instructions.insert(instructions.begin() + 1, kAdditions, addition);
  const auto text = document.dump(2);
  const auto parsed =
      content::ParseEventDocument(std::as_bytes(std::span(text)), "edited");
  REQUIRE(parsed);
  CHECK_FALSE(
      content::EncodeEventScriptBytes(parsed->script, nullptr, "edited"));
  const int saved = VS::State::LiveScriptFlag(kFlag);
  {
    const test_support::ScratchDataRoot root("event-edit");
    test_support::PublishEvent(root, document, source);
    const LiveVmFixture fixture;
    PlayEventFile(404);
    CHECK(VS::State::LiveScriptFlag(kFlag) ==
          static_cast<int>(kAdditions % 256));
  }
  VS::State::SetLiveScriptFlag(kFlag, saved);
}

// The authored event of #624: event 600 has no EVT on the disc and its
// document names no source. Its file alone registers it, and production plays
// it by id.
TEST_CASE("An authored event without a disc source plays through production",
          "[event-vm-live][event-script]") {
  constexpr std::int16_t kEvent = 600;
  constexpr int kFlag = 166;
  constexpr int kValue = 9;
  auto document = nlohmann::json::parse(content::FormatEventDocument(
      {.id = content::EventId(kEvent), .origin = std::nullopt, .script = {}}));
  REQUIRE_FALSE(document.contains("source"));
  const nlohmann::json assign{{"op", "apply_flag_operation_immediate"},
                              {"operation", "assign"},
                              {"flag", kFlag},
                              {"operand", kValue}};
  const nlohmann::json finish{{"op", "finish_event"}};
  document["script"]["instructions"] = nlohmann::json::array({assign, finish});
  const int saved = VS::State::LiveScriptFlag(kFlag);
  {
    const test_support::ScratchDataRoot root("event-authored");
    test_support::PublishAuthoredEvent(root, document);
    const LiveVmFixture fixture;
    VS::State::SetLiveScriptFlag(kFlag, 0x55);
    PlayEventFile(kEvent);
    CHECK(VS::State::LiveScriptFlag(kFlag) == kValue);
  }
  VS::State::SetLiveScriptFlag(kFlag, saved);
}
