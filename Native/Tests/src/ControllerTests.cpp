#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include "Battle/Action.hpp"
#include "Battle/ActionFlow.hpp"
#include "Boot/SessionLive.hpp"
#include "Content/ModuleData.hpp"
#include "Core/Log.hpp"
#include "Field/CameraLive.hpp"
#include "Field/GameMode.hpp"
#include "Input/Actions.hpp"
#include "Input/Controller.hpp"
#include "Input/ControllerLive.hpp"
#include "Input/Pad.hpp"
#include "Input/Settings.hpp"
#include "Items/GearShortcuts.hpp"
#include "Render/Camera.hpp"
#include "Render/FrameProjection.hpp"
#include "State/Timers.hpp"
#include "TestSupport/ActorRecordTableScope.hpp"

namespace {
namespace Input = VS::Input;
using Input::ControllerKind;
using Input::ControllerPort;
using Input::DeviceSettings;
using Input::Motor;
using Input::PadConnection;
using Input::PadInfoQuery;
using Input::SoundOutput;
using Input::Vibration;
using Calls = std::vector<std::string>;
using MotorCommands = std::array<std::uint8_t, Input::kMotorCount>;

// Routes log records to `observer` for the scope's life.
struct LogScope {
  VS::Core::LogObserver previous;
  explicit LogScope(VS::Core::LogObserver observer)
      : previous(VS::Core::SetLogObserver(std::move(observer))) {}
  ~LogScope() { VS::Core::SetLogObserver(std::move(previous)); }
  LogScope(const LogScope&) = delete;
  LogScope& operator=(const LogScope&) = delete;
  LogScope(LogScope&&) = delete;
  LogScope& operator=(LogScope&&) = delete;
};

// Records the input channel's warnings into `warnings` while it lives.
LogScope RecordInputWarnings(std::vector<std::string>& warnings) {
  return LogScope([&warnings](const VS::Core::LogRecord& record) {
    if (record.level == VS::Core::LogLevel::Warn && record.channel == "input") {
      warnings.emplace_back(record.message);
    }
  });
}

// Reads the live settings after storing bytes the devices never write.
DeviceSettings ReadInexactDeviceSettings() {
  VS::Input::LiveSettings().mono_sound = 2;
  VS::Input::LiveSettings().vibration_on = 7;
  return Input::LiveDeviceSettings();
}

std::size_t Index(ControllerPort port) {
  return static_cast<std::size_t>(port);
}

// Records every pad request; each port answers from its fields.
class FakeHost final : public Input::ControllerHost {
 public:
  struct Port {
    ControllerKind kind = ControllerKind::kDigital;
    std::int32_t extended_id = 0;
    std::int32_t mode_offset = 0;
    PadConnection connection = PadConnection::kStable;
    bool aligns = true;
    Input::PadSample sample{.connected = true,
                            .analog = false,
                            .buttons = 0,
                            .left_stick = {},
                            .right_stick = {}};
  };

  std::array<Port, Input::kControllerPortCount> ports{};
  Calls calls;

  std::int32_t QueryMode(ControllerPort port, PadInfoQuery query) override {
    Record("query", port, std::to_string(static_cast<std::int32_t>(query)));
    const Port& answers = ports.at(Index(port));
    switch (query) {
      case PadInfoQuery::kCurrentId:
        return static_cast<std::int32_t>(answers.kind);
      case PadInfoQuery::kCurrentExtendedId:
        return answers.extended_id;
      case PadInfoQuery::kCurrentModeOffset:
        return answers.mode_offset;
    }
    return 0;
  }

  void SetMainMode(ControllerPort port, std::int32_t mode_offset,
                   std::uint8_t lock) override {
    Record("main-mode", port,
           std::to_string(mode_offset) + " " + std::to_string(lock));
  }

  PadConnection ConnectionState(ControllerPort port) override {
    Record("state", port);
    return ports.at(Index(port)).connection;
  }

  void RegisterMotorCommands(ControllerPort port) override {
    Record("register", port);
  }

  bool AlignMotors(ControllerPort port) override {
    Record("align", port);
    return ports.at(Index(port)).aligns;
  }

  Input::PadSample Sample(ControllerPort port) override {
    Record("sample", port);
    return ports.at(Index(port)).sample;
  }

 private:
  void Record(const char* request, ControllerPort port,
              const std::string& detail = {}) {
    std::string call = std::string(request) + " " + std::to_string(Index(port));
    if (!detail.empty()) {
      call += " " + detail;
    }
    calls.push_back(call);
  }
};

// A connected pad's report: held buttons and both sticks.
Input::PadSample Sample(std::uint32_t held, Input::AnalogStick left = {},
                        Input::AnalogStick right = {}) {
  return {.connected = true,
          .analog = true,
          .buttons = static_cast<std::uint16_t>(held),
          .left_stick = left,
          .right_stick = right};
}

bool ReportsButtons(ControllerKind kind) {
  constexpr std::array kSilent{ControllerKind::kMouse, ControllerKind::kNegcon,
                               ControllerKind::kKonamiGun,
                               ControllerKind::kNamcoGun};
  return std::ranges::find(kSilent, kind) == kSilent.end();
}

void CheckCentred(const Input::AnalogStick& stick) {
  CHECK(stick.x == Input::kStickCenter);
  CHECK(stick.y == Input::kStickCenter);
}

constexpr std::uint32_t kButtonL2 = 1U << 0U;
constexpr std::uint32_t kButtonR2 = 1U << 1U;
constexpr std::uint32_t kButtonL1 = 1U << 2U;
constexpr std::uint32_t kButtonR1 = 1U << 3U;
constexpr std::uint32_t kButtonCross = 1U << 6U;
constexpr std::uint32_t kButtonSelect = 1U << 8U;
constexpr std::uint32_t kButtonR3 = 1U << 10U;
constexpr std::uint32_t kButtonStart = 1U << 11U;
constexpr std::uint32_t kButtonUp = 1U << 12U;
constexpr std::uint32_t kButtonRight = 1U << 13U;
constexpr std::uint32_t kButtonDown = 1U << 14U;
constexpr std::uint32_t kButtonLeft = 1U << 15U;
constexpr std::uint32_t SoftResetButtons() {
  return kButtonStart | kButtonSelect | kButtonR1 | kButtonR2 | kButtonL1 |
         kButtonL2;
}
constexpr std::uint32_t kSoftReset = SoftResetButtons();

// Both motor streams (bytes 1 and 3) end at their first step.
constexpr std::array<std::uint8_t, 5> kStepPattern{3, 0, 0, 0, 0};

// One frame of UpdateControllers with only the first port connected.
struct Frames {
  FakeHost host;
  Input::ControllerState state;
  DeviceSettings settings{.sound_output = SoundOutput::kMono,
                          .vibration = Vibration::kOff};
  Input::ControllerFrameOptions options;

  Frames() {
    host.ports[1].sample.connected = false;
    for (Input::ControllerPortState& port : state.ports) {
      port.connected = true;
    }
  }

  Input::ControllerFrame Run(std::uint32_t held, Input::AnalogStick left = {},
                             Input::AnalogStick right = {}) {
    host.ports[0].sample = Sample(held, left, right);
    return Input::UpdateControllers(state, settings, host, options);
  }
};

std::span<const std::byte> Bytes(std::span<const std::uint8_t> values) {
  return std::as_bytes(values);
}

// Starts the step pattern in slot 1 for owner 0x80 and slot 2 for 0x10.
void StartBothSlots(Input::VibrationState& vibration) {
  Input::StartVibrationPattern(vibration, Bytes(kStepPattern), 1, 0x80);
  Input::StartVibrationPattern(vibration, Bytes(kStepPattern), 2, 0x10);
}

// Steps both states for 16 frames, checking `actual` drives the motors as
// `expected` does.
void CheckSameMotorFrames(Input::VibrationState& expected,
                          Input::VibrationState& actual) {
  Input::ControllerPortState expected_port;
  Input::ControllerPortState actual_port;
  for (int frame = 0; frame < 16; ++frame) {
    CAPTURE(frame);
    CHECK(Input::UpdateVibrationPatterns(expected, expected_port,
                                         Vibration::kOn) == 0);
    CHECK(Input::UpdateVibrationPatterns(actual, actual_port, Vibration::kOn) ==
          0);
    CHECK(actual.motor_levels == expected.motor_levels);
    CHECK(actual_port.motor_commands == expected_port.motor_commands);
    CHECK(actual.slots[0].active == expected.slots[0].active);
  }
}

// Saves and restores every legacy global the Live binding writes.
struct LiveControllerGlobals {
  std::array<VS::Input::ControllerPortState, 2> ports =
      VS::Input::LiveControllerState().ports;
  std::array<std::uint32_t, Input::kButtonCount> held_frames =
      VS::Input::LiveControllerState().buttons.held_ticks;
  Input::VibrationState vibration = Input::LiveVibrationState();
  std::uint32_t released = VS::Input::LiveControllerState().buttons.released;
  VS::Input::StickPositions sticks = VS::Input::LiveControllerState().sticks;
  std::uint32_t repeat = VS::Input::LiveControllerState().buttons.repeat;
  std::uint32_t previous = VS::Input::LiveControllerState().buttons.previous;
  std::uint32_t pressed = VS::Input::LiveControllerState().buttons.pressed;
  std::uint32_t held = VS::Input::LiveControllerState().buttons.held;
  VS::Input::Settings settings = VS::Input::LiveSettings();
  int tick_speed = VS::State::tickSpeed;
  bool soft_reset = VS::Boot::LiveSessionState().soft_reset.enabled;

  LiveControllerGlobals(const LiveControllerGlobals&) = delete;
  LiveControllerGlobals& operator=(const LiveControllerGlobals&) = delete;
  LiveControllerGlobals(LiveControllerGlobals&&) = delete;
  LiveControllerGlobals& operator=(LiveControllerGlobals&&) = delete;
  LiveControllerGlobals() = default;

  ~LiveControllerGlobals() {
    Input::ResetLivePadLinks();
    VS::Input::LiveControllerState().ports = ports;
    VS::Input::LiveControllerState().buttons.held_ticks = held_frames;
    Input::LiveVibrationState() = vibration;
    VS::Input::LiveControllerState().buttons.released = released;
    VS::Input::LiveControllerState().sticks = sticks;
    VS::Input::LiveControllerState().buttons.repeat = repeat;
    VS::Input::LiveControllerState().buttons.previous = previous;
    VS::Input::LiveControllerState().buttons.pressed = pressed;
    VS::Input::LiveControllerState().buttons.held = held;
    VS::Input::LiveSettings() = settings;
    VS::State::tickSpeed = tick_speed;
    VS::Boot::LiveSessionState().soft_reset.enabled = soft_reset;
  }
};

// Runs live frames at normal speed from a cleared button history.
void PrepareLiveControllers() {
  VS::State::tickSpeed = 1;
  VS::Boot::LiveSessionState().soft_reset.enabled = false;
  VS::Input::LiveControllerState().buttons.previous = 0;
  std::ranges::fill(VS::Input::LiveControllerState().buttons.held_ticks, 0U);
  Input::ResetLivePadLinks();
}

// Feeds an analog first pad with its left stick at (200, 100) and no second.
void FeedLivePad(std::uint32_t held) {
  VS::Input::PadState pad;
  pad.analog = true;
  pad.held = held;
  pad.sticks.lx = 200;
  pad.sticks.ly = 100;
  pad.sticks.rx = 128;
  pad.sticks.ry = 128;
  Input::SubmitLivePad(ControllerPort::kFirst, pad, true);
  Input::SubmitLivePad(ControllerPort::kSecond, {}, false);
}
}  // namespace

TEST_CASE("The battle stick dead zone keeps its original thresholds",
          "[input-controller][input]") {
  constexpr std::array<std::int32_t, 7> kAxes{0, 63, 64, 128, 191, 192, 255};
  constexpr std::array<std::int32_t, 7> kOffsets{-64, -1, 0, 0, 0, 0, 63};
  for (std::size_t index = 0; index < kAxes.size(); ++index) {
    CAPTURE(kAxes[index]);
    CHECK(Input::MapStickDeadZone(kAxes[index]) == kOffsets[index]);
  }
}

TEST_CASE("Invalidating controller connections keeps the rest of each port",
          "[input-controller][input]") {
  Input::ControllerPorts ports{};
  for (Input::ControllerPortState& port : ports) {
    port.connected = true;
    port.mode_lock = 2;
    port.motor_commands = {1, 2};
  }
  Input::InvalidateControllerConnections(ports);
  for (const Input::ControllerPortState& port : ports) {
    CHECK_FALSE(port.connected);
    CHECK(port.mode_lock == 2);
    CHECK(port.motor_commands == MotorCommands{1, 2});
  }
}

TEST_CASE("Unlocking the analog mode switch needs an extended first pad",
          "[input-controller][input]") {
  FakeHost host;
  Input::ControllerPorts ports{};
  ports[1].connected = true;
  Input::UnlockAnalogModeSwitch(ports, host);
  CHECK_FALSE(ports[1].connected);
  CHECK(host.calls == Calls{"query 0 2"});

  host.calls.clear();
  host.ports[0].extended_id = 7;
  Input::UnlockAnalogModeSwitch(ports, host);
  CHECK(host.calls == Calls{"query 0 2", "main-mode 0 1 2"});
}

TEST_CASE("Configuring actuators unlocks extended pads and clears motors",
          "[input-controller][input]") {
  FakeHost host;
  host.ports[1].extended_id = 7;
  host.ports[1].mode_offset = 1;
  Input::ControllerPortState state;
  state.motor_commands = {9, 9};
  Input::ConfigureControllerActuators(state, ControllerPort::kSecond, host);
  CHECK(state.extended_id == 7);
  CHECK(state.mode_lock == 2);
  CHECK(state.motor_commands == MotorCommands{0, 0});
  CHECK(host.calls == Calls{"query 1 2", "query 1 3", "main-mode 1 1 2",
                            "register 1", "align 1"});
}

TEST_CASE("Configuring actuators keeps the digital small motor byte",
          "[input-controller][input]") {
  FakeHost host;
  // main.c:8471 stores the extended ID in a byte, so 0x100 reads as none.
  host.ports[0].extended_id = GENERATE(0, 0x100);
  host.ports[0].aligns = false;
  Input::ControllerPortState state;
  state.mode_lock = 5;
  state.motor_commands = {9, 9};
  Input::ConfigureControllerActuators(state, ControllerPort::kFirst, host);
  CHECK(state.extended_id == 0);
  CHECK(state.mode_lock == 5);
  CHECK(state.motor_commands == MotorCommands{0x40, 0});
  CHECK(host.calls == Calls{"query 0 2", "register 0", "align 0"});
}

TEST_CASE("An empty port centres the sticks and reports no buttons",
          "[input-controller][input]") {
  FakeHost host;
  Input::ControllerPortState state;
  state.kind = ControllerKind::kAnalogPad;
  state.button_bits = 0x12;
  state.left_stick = {.x = 1, .y = 2};
  state.right_stick = {.x = 3, .y = 4};
  Input::PadSample sample = Sample(kButtonCross);
  sample.connected = false;
  CHECK(Input::ReadControllerPort(state, ControllerPort::kSecond, sample,
                                  host) == 0);
  CheckCentred(state.left_stick);
  CheckCentred(state.right_stick);
  CHECK(state.kind == ControllerKind::kAnalogPad);
  CHECK(state.button_bits == 0x12);
  CHECK(host.calls.empty());
}

TEST_CASE("Reading a port reports buttons for pad kinds",
          "[input-controller][input]") {
  const auto kind = static_cast<ControllerKind>(GENERATE(range(0, 8)));
  CAPTURE(static_cast<int>(kind));
  FakeHost host;
  host.ports[1].kind = kind;
  Input::ControllerPortState state;
  const std::uint32_t buttons = Input::ReadControllerPort(
      state, ControllerPort::kSecond, Sample(kButtonLeft | 0x41), host);
  // main.c:8510: the inverted word keeps its upper sixteen bits set.
  const std::uint32_t expected = ReportsButtons(kind) ? 0xFFFF8041U : 0U;
  CHECK(buttons == expected);
  CHECK(state.button_bits == (expected & 0xFFU));
  CHECK(state.kind == kind);
  CHECK(host.calls == Calls{"query 1 1", "query 1 1"});
}

TEST_CASE("Analog kinds report both sticks from their sample",
          "[input-controller][input]") {
  const auto kind = static_cast<ControllerKind>(GENERATE(4, 5, 7));
  CAPTURE(static_cast<int>(kind));
  FakeHost host;
  host.ports[0].kind = kind;
  Input::ControllerPortState state;
  state.left_stick = {.x = 1, .y = 1};
  state.right_stick = {.x = 1, .y = 1};
  Input::ReadControllerPort(state, ControllerPort::kFirst,
                            Sample(0, {.x = 10, .y = 20}, {.x = 30, .y = 40}),
                            host);
  if (kind == ControllerKind::kDigital) {
    CheckCentred(state.left_stick);
    CheckCentred(state.right_stick);
    return;
  }
  CHECK(state.left_stick.x == 10);
  CHECK(state.left_stick.y == 20);
  CHECK(state.right_stick.x == 30);
  CHECK(state.right_stick.y == 40);
}

TEST_CASE("Controller connection follows the libpad state machine",
          "[input-controller][input]") {
  struct Case {
    bool connected;
    PadConnection connection;
    bool aligns;
    bool connected_after;
    Calls calls;
  };
  const std::array<Case, 6> cases{{
      {true, PadConnection::kStable, true, true, {"state 0"}},
      {true, PadConnection::kFindPad, true, false, {"state 0", "register 0"}},
      {false,
       PadConnection::kDisconnected,
       true,
       false,
       {"state 0", "register 0"}},
      {false,
       PadConnection::kFindCtp1,
       true,
       true,
       {"state 0", "register 0", "query 0 2", "register 0", "align 0"}},
      {false,
       PadConnection::kStable,
       false,
       false,
       {"state 0", "register 0", "align 0"}},
      {false,
       PadConnection::kStable,
       true,
       true,
       {"state 0", "register 0", "align 0", "query 0 2", "register 0",
        "align 0"}},
  }};
  for (std::size_t index = 0; index < cases.size(); ++index) {
    CAPTURE(index);
    const Case& example = cases.at(index);
    FakeHost host;
    host.ports[0].connection = example.connection;
    host.ports[0].aligns = example.aligns;
    Input::ControllerPortState state;
    state.connected = example.connected;
    Input::UpdateControllerConnection(state, ControllerPort::kFirst, host);
    CHECK(state.connected == example.connected_after);
    CHECK(host.calls == example.calls);
  }
}

TEST_CASE("Motor commands keep the digital small motor byte",
          "[input-controller][input]") {
  Input::ControllerPortState state;
  Input::SetMotorCommand(state, Motor::kSmall, 1);
  CHECK(Input::MotorCommand(state, Motor::kSmall) == 0x40);
  Input::SetMotorCommand(state, Motor::kLarge, 0xC0);
  CHECK(Input::MotorCommand(state, Motor::kLarge) == 0xC0);
  state.extended_id = 7;
  Input::SetMotorCommand(state, Motor::kSmall, 1);
  CHECK(Input::MotorCommand(state, Motor::kSmall) == 1);
  CHECK(state.motor_commands == MotorCommands{1, 0xC0});
}

TEST_CASE("Starting a pattern resets the first idle slot's envelopes",
          "[input-controller][input]") {
  const auto pattern = Bytes(kStepPattern);
  Input::VibrationState vibration;
  vibration.slots[0].envelopes[0] = {.active = true,
                                     .level = 5,
                                     .step = 1,
                                     .target = 6,
                                     .cursor = 9,
                                     .remaining = 4};
  CHECK(Input::StartVibrationPattern(vibration, pattern, 0xFF, 0x12345) == 1);
  const Input::VibrationSlot& first = vibration.slots[0];
  CHECK(first.active);
  CHECK(first.owner == 0x2345);
  CHECK(first.pattern.Bytes().data() == pattern.data());
  CHECK(first.envelopes[0].cursor == 1);
  CHECK(first.envelopes[1].cursor == 3);
  CHECK(first.envelopes[0].remaining == 0);
  CHECK(first.envelopes[0].level == 0);
}

TEST_CASE("Starting a pattern takes a free slot or the requested one",
          "[input-controller][input]") {
  const auto pattern = Bytes(kStepPattern);
  Input::VibrationState vibration;
  CHECK(Input::StartVibrationPattern(vibration, pattern, 0xFF, 0) == 1);
  CHECK(Input::StartVibrationPattern(vibration, pattern, 0xFF, 0) == 2);
  CHECK(Input::StartVibrationPattern(vibration, pattern, 0xFF, 0) == 0);
  CHECK(Input::StartVibrationPattern(vibration, pattern, 2, 0x80) == 2);
  CHECK(vibration.slots[1].owner == 0x80);
  CHECK(Input::StartVibrationPattern(vibration, pattern, 0, 0) == 0);
  CHECK(Input::StartVibrationPattern(vibration, pattern, 3, 0) == 0);
  CHECK(Input::StartVibrationPattern(vibration, {}, 1, 0) == 0);
}

TEST_CASE("Stopping a vibration slot clears only that slot",
          "[input-controller][input]") {
  Input::VibrationState vibration;
  StartBothSlots(vibration);
  vibration.slots[0].envelopes[1].level = 7;
  CHECK(Input::StopVibrationPatterns(vibration, 1, 0x10) == 1);
  CHECK_FALSE(vibration.slots[0].active);
  CHECK(vibration.slots[0].pattern.Bytes().empty());
  CHECK(vibration.slots[0].envelopes[1].level == 0);
  CHECK(vibration.slots[1].active);
  CHECK(Input::StopVibrationPatterns(vibration, 3, 0) == 0);
  CHECK(vibration.slots[1].active);
}

TEST_CASE("Stopping every pattern clears the owner's slots or all of them",
          "[input-controller][input]") {
  Input::VibrationState vibration;
  StartBothSlots(vibration);
  CHECK(Input::StopVibrationPatterns(vibration, 0, 0x10) == 1);
  CHECK(vibration.slots[0].active);
  CHECK_FALSE(vibration.slots[1].active);
  StartBothSlots(vibration);
  CHECK(Input::StopVibrationPatterns(vibration, 0, 0) == 1);
  CHECK_FALSE(vibration.slots[0].active);
  CHECK_FALSE(vibration.slots[1].active);
}

TEST_CASE("Clearing pausing and resuming refuse unknown vibration slots",
          "[input-controller][input]") {
  const std::uint32_t slot_id = GENERATE(0U, 3U, 0xFFU, 0xFFFFFFFFU);
  CAPTURE(slot_id);
  Input::VibrationState vibration;
  vibration.slots[0].active = true;
  const Input::VibrationState before = vibration;
  CHECK(Input::ClearVibrationSlot(vibration, slot_id) == 0);
  CHECK(Input::PauseVibrationSlot(vibration, slot_id) == 0);
  CHECK(Input::ResumeVibrationSlot(vibration, slot_id) == 0);
  CHECK(vibration.slots[0].active == before.slots[0].active);
  CHECK(vibration.slots[1].active == before.slots[1].active);
}

TEST_CASE("Pausing and resuming one slot keeps its pattern",
          "[input-controller][input]") {
  const auto pattern = Bytes(kStepPattern);
  Input::VibrationState vibration;
  Input::StartVibrationPattern(vibration, pattern, 2, 0);
  CHECK(Input::PauseVibrationSlot(vibration, 2) == 2);
  CHECK_FALSE(vibration.slots[1].active);
  CHECK(vibration.slots[1].pattern.Bytes().data() == pattern.data());
  CHECK(Input::ResumeVibrationSlot(vibration, 2) == 2);
  CHECK(vibration.slots[1].active);
}

TEST_CASE("Pausing and resuming every pattern take a slot or zero",
          "[input-controller][input]") {
  Input::VibrationState vibration;
  StartBothSlots(vibration);
  CHECK(Input::PauseVibrationPatterns(vibration, 4) == 0);
  CHECK(Input::PauseVibrationPatterns(vibration, 0) == 1);
  CHECK_FALSE(vibration.slots[0].active);
  CHECK_FALSE(vibration.slots[1].active);
  CHECK(Input::ResumeVibrationPatterns(vibration, 1) == 1);
  CHECK(vibration.slots[0].active);
  CHECK_FALSE(vibration.slots[1].active);
  CHECK(Input::ResumeVibrationPatterns(vibration, 0) == 1);
  CHECK(vibration.slots[1].active);
}

TEST_CASE("Owned vibration patterns follow copied and paused slot state",
          "[input-controller][input]") {
  const auto pattern = Bytes(kStepPattern);
  auto storage = std::make_shared<const Input::VibrationPattern::Storage>(
      pattern.begin(), pattern.end());
  const std::weak_ptr<const Input::VibrationPattern::Storage> lifetime =
      storage;
  Input::VibrationState state;
  REQUIRE(Input::StartOwnedVibrationPattern(state, storage, 1, 2) == 1);
  storage.reset();
  Input::VibrationState snapshot = state;
  CHECK(Input::ClearVibrationSlot(state, 1) == 1);
  CHECK_FALSE(lifetime.expired());
  CHECK(Input::PauseVibrationSlot(snapshot, 1) == 1);
  CHECK_FALSE(lifetime.expired());
  CHECK(Input::ResumeVibrationSlot(snapshot, 1) == 1);
  CHECK(snapshot.slots[0].pattern.Bytes().front() == std::byte{3});
  CHECK(Input::ClearVibrationSlot(snapshot, 1) == 1);
  CHECK(lifetime.expired());
}

TEST_CASE("Owned vibration releases storage on reset or natural completion",
          "[input-controller][input]") {
  const bool reset = GENERATE(false, true);
  const auto pattern = Bytes(kStepPattern);
  auto storage = std::make_shared<const Input::VibrationPattern::Storage>(
      pattern.begin(), pattern.end());
  const std::weak_ptr<const Input::VibrationPattern::Storage> lifetime =
      storage;
  Input::VibrationState state;
  REQUIRE(Input::StartOwnedVibrationPattern(state, storage, 1, 2) == 1);
  storage.reset();
  Input::ControllerPorts ports{};
  if (reset) {
    Input::ResetVibrationPatterns(state, ports);
  } else {
    CHECK(Input::UpdateVibrationPatterns(state, ports[0], Vibration::kOn) == 0);
  }
  CHECK_FALSE(state.slots[0].active);
  CHECK(state.slots[0].pattern.Bytes().empty());
  CHECK(lifetime.expired());
}

TEST_CASE("Owned and borrowed vibration produce the same motor frames",
          "[input-controller][input]") {
  const std::array<std::uint8_t, 11> data{5, 2, 1, 0, 0, 2, 128, 2, 128, 0, 0};
  const auto pattern = Bytes(data);
  const auto storage = std::make_shared<const Input::VibrationPattern::Storage>(
      pattern.begin(), pattern.end());
  Input::VibrationState borrowed;
  Input::VibrationState owned;
  REQUIRE(Input::StartVibrationPattern(borrowed, pattern, 1, 2) == 1);
  REQUIRE(Input::StartOwnedVibrationPattern(owned, storage, 1, 2) == 1);
  Input::ControllerPortState borrowed_port;
  Input::ControllerPortState owned_port;
  for (int frame = 0; frame < 16; ++frame) {
    CAPTURE(frame);
    CHECK(Input::UpdateVibrationPatterns(borrowed, borrowed_port,
                                         Vibration::kOn) == 0);
    CHECK(Input::UpdateVibrationPatterns(owned, owned_port, Vibration::kOn) ==
          0);
    CHECK(owned.motor_levels == borrowed.motor_levels);
    CHECK(owned_port.motor_commands == borrowed_port.motor_commands);
    CHECK(owned.slots[0].active == borrowed.slots[0].active);
  }
}

TEST_CASE("Typed vibration steps play as their byte streams",
          "[input-controller][input]") {
  // Small stream: two frames at 1, ending at 3. Large stream: four frames
  // from 2 towards 0, two frames from 0 towards 5, ending at 5.
  const std::array<std::uint8_t, 11> data{5, 2, 1, 0, 3, 4, 2, 2, 0, 0, 5};
  Input::VibrationSteps steps;
  steps.motors[0].steps = {{.frames = 2, .level = 1}};
  steps.motors[0].end_level = 3;
  steps.motors[1].steps = {{.frames = 4, .level = 2},
                           {.frames = 2, .level = 0}};
  steps.motors[1].end_level = 5;
  auto storage = std::make_shared<const Input::VibrationSteps>(steps);
  const std::weak_ptr<const Input::VibrationSteps> lifetime = storage;
  Input::VibrationState bytes;
  Input::VibrationState typed;
  REQUIRE(Input::StartVibrationPattern(bytes, Bytes(data), 1, 2) == 1);
  REQUIRE(Input::StartOwnedVibrationSteps(typed, std::move(storage), 1, 2) ==
          1);
  CheckSameMotorFrames(bytes, typed);
  CHECK_FALSE(typed.slots[0].active);
  CHECK(lifetime.expired());
  CHECK(Input::StartOwnedVibrationSteps(typed, nullptr, 1, 2) == 0);
}

TEST_CASE("Starting a view of owned vibration retains its storage",
          "[input-controller][input]") {
  const auto [destination, offset] =
      GENERATE(Catch::Generators::table<std::uint32_t, std::size_t>(
          {{1, 0}, {1, 2}, {2, 0}, {2, 2}}));
  const auto pattern = Bytes(kStepPattern);
  Input::VibrationPattern::Storage data(offset, std::byte{0});
  data.insert(data.end(), pattern.begin(), pattern.end());
  data.resize(data.size() + 2);
  auto storage = std::make_shared<const Input::VibrationPattern::Storage>(data);
  const std::weak_ptr<const Input::VibrationPattern::Storage> lifetime =
      storage;
  Input::VibrationState state;
  REQUIRE(Input::StartOwnedVibrationPattern(state, storage, 1, 2) == 1);
  const auto view =
      state.slots[0].pattern.Bytes().subspan(offset, pattern.size());
  REQUIRE(Input::StartVibrationPattern(state, view, destination, 2) ==
          destination);
  if (destination != 1) {
    CHECK(Input::ClearVibrationSlot(state, 1) == 1);
  }
  storage.reset();
  REQUIRE_FALSE(lifetime.expired());
  const auto& started = state.slots[destination - 1].pattern;
  CHECK(started.Bytes().data() == view.data());
  CHECK(started.Bytes().size() == view.size());
  Input::ControllerPortState port;
  CHECK(Input::UpdateVibrationPatterns(state, port, Vibration::kOn) == 0);
  CHECK(lifetime.expired());
}

TEST_CASE("Resetting vibration disconnects the ports and clears the slots",
          "[input-controller][input]") {
  Input::VibrationState vibration;
  Input::StartVibrationPattern(vibration, Bytes(kStepPattern), 1, 0);
  vibration.slots[0].envelopes[0].level = 3;
  vibration.slots[1].envelopes[1].level = 4;
  Input::ControllerPorts ports{};
  ports[0].connected = true;
  ports[1].connected = true;
  Input::ResetVibrationPatterns(vibration, ports);
  CHECK_FALSE(ports[0].connected);
  CHECK_FALSE(ports[1].connected);
  for (const Input::VibrationSlot& slot : vibration.slots) {
    CHECK_FALSE(slot.active);
    CHECK(slot.pattern.Bytes().empty());
    CHECK(slot.envelopes[0].level == 0);
    CHECK(slot.envelopes[1].level == 0);
  }
}

TEST_CASE("Motor intensity rounds toward zero before its byte is taken",
          "[input-controller][input]") {
  CHECK(Input::RoundMotorIntensityTowardZero(0) == 0);
  CHECK(Input::RoundMotorIntensityTowardZero(0x1234) == 0x1234);
  CHECK(Input::RoundMotorIntensityTowardZero(-1) == 0xFE);
  CHECK(Input::RoundMotorIntensityTowardZero(-0x100) == -1);
  CHECK((Input::RoundMotorIntensityTowardZero(-0x1FF) >> 8) == -1);
}

TEST_CASE("Vibration envelopes step the small motor and ramp the large one",
          "[input-controller][input]") {
  // Small stream at byte 1: two frames at 1. Large stream at byte 5: four
  // frames from 2 towards 0, then two frames at 0.
  constexpr std::array<std::uint8_t, 11> kPattern{5, 2, 1, 0, 0, 4,
                                                  2, 2, 0, 0, 0};
  Input::VibrationState vibration;
  Input::StartVibrationPattern(vibration, Bytes(kPattern), 1, 0);
  Input::ControllerPortState port;
  port.extended_id = 7;
  constexpr std::array<std::array<std::int32_t, 2>, 7> kLevels{
      {{256, 384}, {256, 256}, {0, 128}, {0, 0}, {0, 0}, {0, 0}, {0, 0}}};
  constexpr std::array<MotorCommands, 7> kCommands{
      {{1, 1}, {1, 1}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}}};
  constexpr std::array<bool, 7> kPlaying{true, true, true, true,
                                         true, true, false};
  for (std::size_t tick = 0; tick < kLevels.size(); ++tick) {
    CAPTURE(tick);
    CHECK(Input::UpdateVibrationPatterns(vibration, port, Vibration::kOn) == 0);
    CHECK(vibration.motor_levels == kLevels.at(tick));
    CHECK(port.motor_commands == kCommands.at(tick));
    CHECK(vibration.slots[0].active == kPlaying.at(tick));
  }
  CHECK(vibration.slots[0].pattern.Bytes().empty());
}

TEST_CASE("The vibration mix clamps and leaves motors alone when disabled",
          "[input-controller][input]") {
  constexpr std::array<std::uint8_t, 7> kPattern{3, 0, 0, 9, 0xFF, 0, 0};
  Input::VibrationState vibration;
  Input::StartVibrationPattern(vibration, Bytes(kPattern), 1, 0);
  Input::StartVibrationPattern(vibration, Bytes(kPattern), 2, 0);
  Input::ControllerPortState port;
  port.extended_id = 7;
  port.motor_commands = {5, 6};
  CHECK(Input::UpdateVibrationPatterns(vibration, port, Vibration::kOff) == 0);
  CHECK(vibration.motor_levels == std::array<std::int32_t, 2>{0, 0xFF00});
  CHECK(port.motor_commands == MotorCommands{5, 6});
  CHECK(Input::UpdateVibrationPatterns(vibration, port, Vibration::kOn) == 0);
  CHECK(port.motor_commands == MotorCommands{0, 0xFF});
}

TEST_CASE("Pattern reads outside the pattern count and read as zero",
          "[input-controller][input]") {
  // The large stream starts past the end and the small one has no level.
  constexpr std::array<std::uint8_t, 2> kPattern{3, 4};
  Input::VibrationState vibration;
  Input::StartVibrationPattern(vibration, Bytes(kPattern), 1, 0);
  Input::ControllerPortState port;
  CHECK(Input::UpdateVibrationPatterns(vibration, port, Vibration::kOn) == 4);
  const Input::VibrationSlot& slot = vibration.slots[0];
  CHECK(slot.envelopes[0].active);
  CHECK(slot.envelopes[0].remaining == 3);
  CHECK_FALSE(slot.envelopes[1].active);
  CHECK(vibration.motor_levels == std::array<std::int32_t, 2>{0, 0});
  // The ended stream reads its terminating step again on every tick.
  CHECK(Input::UpdateVibrationPatterns(vibration, port, Vibration::kOn) == 2);
}

TEST_CASE("Paused and patternless slots do not drive the motors",
          "[input-controller][input]") {
  constexpr std::array<std::uint8_t, 5> kPattern{3, 0, 0, 2, 0x80};
  Input::VibrationState vibration;
  Input::StartVibrationPattern(vibration, Bytes(kPattern), 1, 0);
  Input::PauseVibrationSlot(vibration, 1);
  vibration.slots[1].active = true;
  Input::ControllerPortState port;
  Input::UpdateVibrationPatterns(vibration, port, Vibration::kOn);
  CHECK(vibration.motor_levels == std::array<std::int32_t, 2>{0, 0});
  CHECK_FALSE(vibration.slots[1].active);
  CHECK(vibration.slots[0].envelopes[1].remaining == 0);
  CHECK(port.motor_commands == MotorCommands{0x40, 0});
}

TEST_CASE("Presets start in a free slot owned by the preset player",
          "[input-controller][input]") {
  // Two listed presets: the first at byte 12, the second past the end.
  constexpr std::array<std::uint8_t, 17> kPresets{2, 0, 0, 0, 12, 0, 0, 0, 200,
                                                  0, 0, 0, 3, 0,  0, 2, 0};
  const auto presets = Bytes(kPresets);
  Input::VibrationState vibration;
  const auto first = Input::PlayVibrationPreset(vibration, presets, 0);
  REQUIRE(first.has_value());
  CHECK(*first == 1);
  CHECK(vibration.slots[0].pattern.Bytes().data() ==
        presets.subspan(12).data());
  CHECK(vibration.slots[0].owner == Input::kPresetVibrationOwner);
  CHECK(Input::PlayVibrationPreset(vibration, presets, 0).value_or(0) == 2);
  CHECK(Input::PlayVibrationPreset(vibration, presets, 0).value_or(9) == 0);
  CHECK(Input::PlayVibrationPreset(vibration, presets, 1).error() ==
        Input::VibrationPresetError::kPatternOutsideData);
  CHECK(Input::PlayVibrationPreset(vibration, presets, 2).error() ==
        Input::VibrationPresetError::kNotListed);
  CHECK(Input::PlayVibrationPreset(vibration, presets, -1).error() ==
        Input::VibrationPresetError::kNegativeIndex);
}

TEST_CASE("Preset directories outside their data are refused",
          "[input-controller][input]") {
  constexpr std::array<std::uint8_t, 8> kPresets{5, 0, 0, 0, 0, 0, 0, 0};
  Input::VibrationState vibration;
  CHECK(Input::PlayVibrationPreset(vibration, Bytes(kPresets), 1).error() ==
        Input::VibrationPresetError::kDirectoryOutsideData);
  CHECK(Input::PlayVibrationPreset(vibration, {}, 0).error() ==
        Input::VibrationPresetError::kDirectoryOutsideData);
  CHECK_FALSE(vibration.slots[0].active);
  for (const auto error : {Input::VibrationPresetError::kNotListed,
                           Input::VibrationPresetError::kNegativeIndex,
                           Input::VibrationPresetError::kDirectoryOutsideData,
                           Input::VibrationPresetError::kPatternOutsideData}) {
    CHECK(std::string(Input::VibrationPresetErrorName(error)).size() > 0);
  }
}

TEST_CASE("Controller updates combine both ports into held and pressed buttons",
          "[input-controller][input]") {
  Frames frames;
  frames.host.ports[1].sample = Sample(1U);
  CHECK(frames.Run(kButtonCross) == Input::ControllerFrame::kContinue);
  const Input::ButtonState& buttons = frames.state.buttons;
  CHECK(buttons.held == (kButtonCross | 1U << 16U));
  CHECK(buttons.pressed == buttons.held);
  CHECK(buttons.repeat == buttons.held);
  CHECK(buttons.released == 0);
  frames.Run(kButtonCross);
  CHECK(buttons.pressed == 0);
  CHECK(buttons.held_ticks[6] == 2);
  CHECK(buttons.held_ticks[16] == 2);
  CHECK(frames.host.calls.front() == "sample 0");
}

TEST_CASE("Controller updates report buttons released since the last frame",
          "[input-controller][input]") {
  Frames frames;
  frames.host.ports[1].sample = Sample(1U);
  frames.Run(kButtonCross);
  frames.host.ports[1].sample.connected = false;
  frames.Run(0);
  const Input::ButtonState& buttons = frames.state.buttons;
  CHECK(buttons.released == (kButtonCross | 1U << 16U));
  CHECK(buttons.held == 0);
  CHECK(buttons.held_ticks[6] == 0);
  CHECK(buttons.held_ticks[16] == 0);
  CHECK(buttons.previous == 0);
}

TEST_CASE("Held buttons repeat every fourth tick after twenty ticks",
          "[input-controller][input]") {
  const std::uint32_t tick_speed = GENERATE(1U, 2U, 3U);
  CAPTURE(tick_speed);
  Frames frames;
  frames.options.tick_speed = tick_speed;
  std::vector<std::uint32_t> repeats;
  for (std::uint32_t frame = 1; frame <= 40 / tick_speed; ++frame) {
    frames.Run(kButtonCross);
    if ((frames.state.buttons.repeat & kButtonCross) != 0) {
      repeats.push_back(frame * tick_speed);
    }
  }
  const std::array<std::vector<std::uint32_t>, 3> expected{{
      {1, 20, 24, 28, 32, 36, 40},
      {2, 20, 24, 28, 32, 36, 40},
      {3, 24, 36},
  }};
  CHECK(repeats == expected.at(tick_speed - 1));
}

TEST_CASE("The first analog pad's sticks press directions and R3",
          "[input-controller][input]") {
  Frames frames;
  frames.host.ports[0].kind = ControllerKind::kAnalogPad;
  frames.Run(0, {.x = 16, .y = 240}, {.x = 32, .y = 224});
  CHECK(frames.state.buttons.held == 0);
  CHECK(frames.state.sticks.left.x == 16);
  CHECK(frames.state.sticks.right.y == 224);
  frames.Run(0, {.x = 15, .y = 241}, {.x = 32, .y = 225});
  CHECK(frames.state.buttons.held == (kButtonLeft | kButtonDown | kButtonR3));
  frames.Run(0, {.x = 241, .y = 15}, {.x = 31, .y = 128});
  CHECK(frames.state.buttons.held == (kButtonRight | kButtonUp | kButtonR3));

  frames.host.ports[0].kind = ControllerKind::kAnalogStick;
  frames.Run(0, {.x = 0, .y = 0}, {.x = 0, .y = 0});
  CHECK(frames.state.buttons.held == 0);
  CheckCentred(frames.state.sticks.left);
  CheckCentred(frames.state.sticks.right);
  CHECK(frames.state.ports[0].left_stick.x == 0);
}

TEST_CASE("Armor sets require a fresh hold, not a tap or a held repeat",
          "[input-controller][gear]") {
  VS::Items::GearShortcuts gear;
  const auto mode = GENERATE("on", "walk");
  REQUIRE(gear.Configure({}, false, mode));
  CHECK_FALSE(gear.HoldArmor(kButtonR2, kButtonR2, 2));
  CHECK_FALSE(gear.HoldArmor(0, 0, 2));
  CHECK_FALSE(gear.HoldArmor(kButtonR2, kButtonR2, 2));
  CHECK(gear.HoldArmor(kButtonR2, 0, 16));
  CHECK_FALSE(gear.HoldArmor(kButtonR2, 0, 16));
  CHECK_FALSE(gear.HoldArmor(0, 0, 2));
}

TEST_CASE("Walking, reset and interrupted input cancel a pending armor hold",
          "[input-controller][gear]") {
  VS::Items::GearShortcuts gear;
  REQUIRE(gear.Configure({}, false, "walk"));
  for (auto chord : {kButtonR2 | kButtonRight, kSoftReset}) {
    CHECK_FALSE(gear.HoldArmor(kButtonR2, kButtonR2, 8));
    CHECK_FALSE(gear.HoldArmor(chord, chord & ~kButtonR2, 2));
    CHECK_FALSE(gear.HoldArmor(kButtonR2, 0, 16));
  }
  gear.HoldArmor(kButtonR2, kButtonR2, 2);
  gear.Reset();
  CHECK_FALSE(gear.HoldArmor(kButtonR2, 0, 16));
}

TEST_CASE("Releasing R2 cancels before a simultaneous armor slot press",
          "[input-controller][gear]") {
  const LiveControllerGlobals saved;
  auto& gear = VS::Items::LiveGear();
  auto previous = std::exchange(gear, VS::Items::GearShortcuts{});
  gear.picking = true;
  auto& buttons = Input::LiveControllerState().buttons;
  buttons = {.held = Input::R2 | Input::R1, .pressed = Input::R1};
  CHECK(VS::Items::UpdateLiveArmorPicker());
  CHECK(gear.operation == VS::Items::ArmorOperation::kRename);
  buttons = {.held = Input::Square,
             .pressed = Input::Square,
             .released = Input::R2 | Input::R1};
  CHECK_FALSE(VS::Items::UpdateLiveArmorPicker());
  CHECK_FALSE(gear.rename_requested);
  gear = std::move(previous);
}

TEST_CASE("A soft reset needs the whole combination completed this frame",
          "[input-controller][input]") {
  Frames frames;
  CHECK(frames.Run(kSoftReset) == Input::ControllerFrame::kContinue);
  frames.options.soft_reset_enabled = true;
  CHECK(frames.Run(kSoftReset) == Input::ControllerFrame::kContinue);
  CHECK(frames.Run(kSoftReset & ~kButtonStart) ==
        Input::ControllerFrame::kContinue);
  CHECK(frames.settings.sound_output == SoundOutput::kMono);
  CHECK(frames.Run(kSoftReset) == Input::ControllerFrame::kSoftReset);
  // The reset restores the device defaults: stereo with vibration on.
  CHECK(frames.settings == DeviceSettings{});
  CHECK(frames.state.buttons.held == kSoftReset);
  frames.settings = {.sound_output = SoundOutput::kMono,
                     .vibration = Vibration::kOff};
  CHECK(frames.Run(kSoftReset | kButtonCross) ==
        Input::ControllerFrame::kContinue);
}

TEST_CASE("Device settings decode the record's bytes as the devices apply them",
          "[input-controller][input]") {
  // Sound_SetSpeakerMode (src/SLUS_010.40/25AC.c:451) plays mono for 1 only;
  // vs_main_setVibrateParams (src/SLUS_010.40/main.c:1653) drives the motors
  // for any nonzero byte. Other bytes decode but are not exact.
  const auto [mono, vibration, expected, exact] =
      GENERATE(table<int, int, DeviceSettings, bool>({
          {0, 1, {SoundOutput::kStereo, Vibration::kOn}, true},
          {1, 0, {SoundOutput::kMono, Vibration::kOff}, true},
          {2, 0, {SoundOutput::kStereo, Vibration::kOff}, false},
          {0, 2, {SoundOutput::kStereo, Vibration::kOn}, false},
          {0xFF, 0xFF, {SoundOutput::kStereo, Vibration::kOn}, false},
      }));
  VS::Input::Settings record{};
  record.mono_sound = static_cast<std::uint8_t>(mono);
  record.vibration_on = static_cast<std::uint8_t>(vibration);
  const Input::DecodedDeviceSettings decoded =
      Input::DecodeDeviceSettings(record);
  CHECK(decoded.settings == expected);
  CHECK(decoded.exact == exact);
  // Encoding writes the bytes that decode exactly to the same settings.
  Input::EncodeDeviceSettings(decoded.settings, record);
  CHECK(record.mono_sound <= 1);
  CHECK(record.vibration_on <= 1);
  const Input::DecodedDeviceSettings again =
      Input::DecodeDeviceSettings(record);
  CHECK(again.settings == expected);
  CHECK(again.exact);
}

TEST_CASE("Live device settings write exact bytes",
          "[input-controller][input]") {
  const LiveControllerGlobals saved;
  Input::SetLiveDeviceSettings({});
  CHECK(VS::Input::LiveSettings().mono_sound == 0);
  CHECK(VS::Input::LiveSettings().vibration_on == 1);
  CHECK(Input::LiveDeviceSettings() == DeviceSettings{});
  Input::SetLiveDeviceSettings(
      {.sound_output = SoundOutput::kMono, .vibration = Vibration::kOff});
  CHECK(VS::Input::LiveSettings().mono_sound == 1);
  CHECK(VS::Input::LiveSettings().vibration_on == 0);
  CHECK(Input::LiveDeviceSettings() ==
        DeviceSettings{SoundOutput::kMono, Vibration::kOff});
}

TEST_CASE("Live device settings report inexact bytes once",
          "[input-controller][input]") {
  const LiveControllerGlobals saved;
  std::vector<std::string> warnings;
  const LogScope log = RecordInputWarnings(warnings);
  Input::SetLiveDeviceSettings({});
  CHECK(Input::LiveDeviceSettings() == DeviceSettings{});
  const DeviceSettings altered{.sound_output = SoundOutput::kStereo,
                               .vibration = Vibration::kOn};
  CHECK(ReadInexactDeviceSettings() == altered);
  CHECK(ReadInexactDeviceSettings() == altered);
  REQUIRE(warnings.size() == 1);
  CHECK(warnings[0].find("sound byte 2 and vibration byte 7") !=
        std::string::npos);

  // An exact read clears the report, so the same bytes are reported again.
  Input::SetLiveDeviceSettings({});
  CHECK(Input::LiveDeviceSettings() == DeviceSettings{});
  CHECK(ReadInexactDeviceSettings() == altered);
  CHECK(warnings.size() == 2);
}

TEST_CASE("Retired controller entries leave no module address bindings",
          "[input-controller][input]") {
  // No module image stores these addresses, so generated callers reach the
  // typed service only through OWNED_CALL_BINDINGS (ControllerLive.hpp).
  const unsigned address =
      GENERATE(0x80042FDCU, 0x80042FF0U, 0x80043034U, 0x800430F4U, 0x80043250U,
               0x80043388U, 0x800433B4U, 0x80043470U, 0x800434A4U, 0x80043554U,
               0x8004357CU, 0x800435DCU, 0x80043608U, 0x80043668U, 0x800436B4U,
               0x800438C8U, 0x80043940U, 0x80050118U, 0x80050190U, 0x80055C78U,
               0x80055C90U, 0x8005DFC0U, 0x8005DFDCU, 0x8005E1C0U, 0x8005E1D0U,
               0x8005E238U, 0x80060020U,
               // _actParams and vs_main_padBuffer, libpad's tables.
               0x8004A51CU, 0x8005DFF0U);
  CAPTURE(address);
  const auto symbols = VS::Content::ModuleSymbols();
  CHECK(VS::Content::ResolveModuleAddress(symbols, "SLUS_010.40", address) ==
        nullptr);
  CHECK(VS::Content::ResolveModuleAddress(symbols, "BATTLE/BATTLE.PRG",
                                          0x800C4708U) == nullptr);
}

TEST_CASE("Live controller requests refuse unknown ports motors and patterns",
          "[input-controller][input]") {
  const LiveControllerGlobals saved;
  const std::uint64_t refusals = Input::RefusedLiveControllerRequestCount();
  Input::SetLiveMotorCommand(2, 0, 0x11);
  Input::SetLiveMotorCommand(0, 2, 0x11);
  Input::SetLiveMotorCommand(-1, 0, 0x11);
  CHECK(Input::ReadLiveControllerPort(0x20) == 0);
  CHECK(Input::StartLiveVibrationPattern(nullptr, 1, 0) == 0);
  // A stream with no zero-frame step within the bound is not followed.
  const std::vector<char> unterminated(4096, 1);
  CHECK(Input::StartLiveVibrationPattern(unterminated.data(), 1, 0) == 0);
  CHECK(Input::RefusedLiveControllerRequestCount() == refusals + 6);
  CHECK_FALSE(Input::LiveVibrationState().slots[0].active);

  Input::SetLiveMotorCommand(1, 1, 0x77);
  CHECK(VS::Input::LiveControllerState().ports[1].motor_commands[1] == 0x77);
  CHECK(Input::RefusedLiveControllerRequestCount() == refusals + 6);
}

TEST_CASE("Bounded Live vibration refuses every truncated stream prefix",
          "[input-controller][input]") {
  const LiveControllerGlobals saved;
  const auto length = GENERATE(0U, 1U, 2U, 3U, 4U);
  const auto pattern = Bytes(kStepPattern);
  REQUIRE(Input::StartLiveVibrationPattern(pattern, 1, 0x80) == 1);
  auto& slot = Input::LiveVibrationState().slots[0];
  slot.envelopes[0].level = 0x70;
  const auto refusals = Input::RefusedLiveControllerRequestCount();
  CHECK(Input::StartLiveVibrationPattern(pattern.first(length), 1, 2) == 0);
  CHECK(slot.active);
  CHECK(slot.owner == 0x80);
  CHECK(slot.pattern.Bytes().data() == pattern.data());
  CHECK(slot.pattern.Bytes().size() == pattern.size());
  CHECK(slot.envelopes[0].level == 0x70);
  CHECK(Input::RefusedLiveControllerRequestCount() == refusals + 1);
}

TEST_CASE("Bounded Live vibration retains only the two complete streams",
          "[input-controller][input]") {
  const LiveControllerGlobals saved;
  // The small stream ends at byte 3; the large stream ends at byte 9.
  const std::array<std::uint8_t, 13> data{7, 1, 1, 0, 0,    0xAA, 0xAA,
                                          2, 2, 0, 0, 0xBB, 0xBB};
  const auto pattern = Bytes(data);
  REQUIRE(Input::StartLiveVibrationPattern(pattern, 1, 2) == 1);
  const auto& slot = Input::LiveVibrationState().slots[0];
  CHECK(slot.pattern.Bytes().data() == pattern.data());
  CHECK(slot.pattern.Bytes().size() == 11);
  CHECK(slot.envelopes[0].cursor == 1);
  CHECK(slot.envelopes[1].cursor == 7);
  CHECK(Input::StopLiveVibrationPatterns(1, 2) == 1);
  CHECK(slot.pattern.Bytes().empty());
}

TEST_CASE("Bounded Live vibration checks the large stream offset",
          "[input-controller][input]") {
  const LiveControllerGlobals saved;
  const auto start = GENERATE(4U, 5U, 0xFFU);
  auto data = kStepPattern;
  data[0] = static_cast<std::uint8_t>(start);
  const auto refusals = Input::RefusedLiveControllerRequestCount();
  CHECK(Input::StartLiveVibrationPattern(Bytes(data), 1, 2) == 0);
  CHECK(Input::RefusedLiveControllerRequestCount() == refusals + 1);
}

TEST_CASE(
    "Bounded Live vibration uses the real extent beyond the legacy window",
    "[input-controller][input]") {
  const LiveControllerGlobals saved;
  std::vector<std::uint8_t> data(4099, 1);
  data[data.size() - 2] = 0;
  data.back() = 0;
  const auto pattern = Bytes(data);
  REQUIRE(Input::StartLiveVibrationPattern(pattern, 1, 2) == 1);
  CHECK(Input::LiveVibrationState().slots[0].pattern.Bytes().size() ==
        data.size());
  CHECK(Input::StopLiveVibrationPatterns(1, 2) == 1);
  CHECK(Input::StartLiveVibrationPattern(
            reinterpret_cast<const char*>(data.data()), 1, 2) == 0);
}

TEST_CASE("Live controller updates publish the legacy button state",
          "[input-controller][input]") {
  const LiveControllerGlobals saved;
  PrepareLiveControllers();
  FeedLivePad(kButtonCross);
  CHECK(Input::UpdateLiveControllers() == 1);
  CHECK(VS::Input::LiveControllerState().buttons.held ==
        static_cast<int>(kButtonCross));
  CHECK(VS::Input::LiveControllerState().buttons.pressed == kButtonCross);
  CHECK(VS::Input::LiveControllerState().buttons.repeat ==
        static_cast<int>(kButtonCross));
  CHECK(VS::Input::LiveControllerState().buttons.previous ==
        static_cast<int>(kButtonCross));
  CHECK(VS::Input::LiveControllerState().buttons.held_ticks[6] == 1U);

  FeedLivePad(0);
  CHECK(Input::UpdateLiveControllers() == 1);
  CHECK(VS::Input::LiveControllerState().buttons.released ==
        static_cast<int>(kButtonCross));
  CHECK(VS::Input::LiveControllerState().buttons.held_ticks[6] == 0U);
}

TEST_CASE("Live actions report the last update's held and new buttons",
          "[input-controller][input]") {
  const LiveControllerGlobals saved;
  PrepareLiveControllers();
  const VS::Input::ActionSet cross{VS::Input::Action::kCross};
  FeedLivePad(kButtonCross);
  CHECK(Input::UpdateLiveControllers() == 1);
  CHECK(Input::LiveActions() ==
        VS::Input::ActionState{.held = cross, .pressed = cross});

  CHECK(Input::UpdateLiveControllers() == 1);
  CHECK(Input::LiveActions() ==
        VS::Input::ActionState{.held = cross, .pressed = {}});

  FeedLivePad(0);
  CHECK(Input::UpdateLiveControllers() == 1);
  CHECK(Input::LiveActions() == VS::Input::ActionState{});
}

namespace {
void MouseButton(Input::InputSystem& input, Uint8 button, bool down) {
  SDL_Event event{};
  event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
  event.button.button = button;
  input.HandleEvent(event);
}

void Drag(Input::InputSystem& input) {
  SDL_Event event{};
  event.type = SDL_EVENT_MOUSE_MOTION;
  event.motion.xrel = 6;
  event.motion.yrel = -3;
  input.HandleEvent(event);
  Input::SubmitLivePad(ControllerPort::kFirst, input.Update(), true);
}
}  // namespace

TEST_CASE(
    "Mouse drag ownership changes between character and orbit without "
    "synthetic clicks",
    "[input-controller][desktop-controls]") {
  const LiveControllerGlobals saved;
  PrepareLiveControllers();
  Input::InputSystem input;
  input.SetMouseContext(Input::MouseContext::kField);
  MouseButton(input, SDL_BUTTON_LEFT, true);
  Drag(input);
  Drag(input);
  REQUIRE(Input::UpdateLiveControllers() == 1);
  CHECK(Input::LiveMouse().turn == 12);
  CHECK_FALSE(Input::LiveMouse().move);
  MouseButton(input, SDL_BUTTON_RIGHT, true);
  Drag(input);
  REQUIRE(Input::UpdateLiveControllers() == 1);
  CHECK(Input::LiveMouse().move);
  CHECK(Input::LiveMouse().orbit);
  CHECK(Input::LiveMouse().yaw == 6);
  CHECK(Input::LiveMouse().pitch == -3);
}

TEST_CASE(
    "Mouse movement, wheel and menu edges are released at context boundaries",
    "[input-controller][desktop-controls]") {
  const LiveControllerGlobals saved;
  PrepareLiveControllers();
  Input::InputSystem input;
  input.SetMouseContext(Input::MouseContext::kField);
  MouseButton(input, SDL_BUTTON_RIGHT, true);
  SDL_Event wheel{};
  wheel.type = SDL_EVENT_MOUSE_WHEEL;
  wheel.wheel.y = 1;
  input.HandleEvent(wheel);
  const auto field = input.Update().mouse;
  CHECK_FALSE(field.move);
  CHECK(field.orbit);
  CHECK(field.zoom == -1);
  input.SetMouseContext(Input::MouseContext::kMenu);
  MouseButton(input, SDL_BUTTON_LEFT, true);
  MouseButton(input, SDL_BUTTON_LEFT, false);
  Input::SubmitLivePad(ControllerPort::kFirst, input.Update(), true);
  Input::SubmitLivePad(ControllerPort::kFirst, input.Update(), true);
  REQUIRE(Input::UpdateLiveControllers() == 1);
  CHECK(Input::LiveButtons().pressed == Input::Circle);
  CHECK_FALSE(Input::LiveMouse().move);
  REQUIRE(Input::UpdateLiveControllers() == 1);
  CHECK(Input::LiveButtons().released == Input::Circle);
}

TEST_CASE("Right drag orbits in place; both buttons move camera-forward",
          "[input-controller][desktop-controls]") {
  const LiveControllerGlobals saved;
  PrepareLiveControllers();
  Input::InputSystem input;
  input.SetMouseContext(Input::MouseContext::kField);
  MouseButton(input, SDL_BUTTON_RIGHT, true);
  CHECK(input.WantsRelativeMouse());
  Drag(input);
  REQUIRE(Input::UpdateLiveControllers() == 1);
  CHECK_FALSE(Input::LiveMouse().move);
  CHECK(Input::LiveMouse().yaw == 6);
  CHECK(Input::LiveMouse().pitch == -3);
  MouseButton(input, SDL_BUTTON_LEFT, true);
  CHECK(input.Update().mouse.move);
  MouseButton(input, SDL_BUTTON_LEFT, false);
  CHECK_FALSE(input.Update().mouse.move);
  MouseButton(input, SDL_BUTTON_RIGHT, false);
  CHECK_FALSE(input.WantsRelativeMouse());
}

TEST_CASE("Only an actual stick click zooms while the right stick orbits",
          "[modern-camera][input-controller]") {
  const LiveControllerGlobals saved;
  PrepareLiveControllers();
  Input::PadState pad;
  pad.analog = true;
  pad.sticks = {.lx = 0, .ly = 255, .rx = 255, .ry = 0};
  Input::SubmitLivePad(ControllerPort::kFirst, pad, true);
  REQUIRE(Input::UpdateLiveControllers() == 1);
  CHECK((Input::LiveButtons().held & Input::R3) != 0);
  const auto orbit = VS::Field::LiveOrbitInput();
  CHECK(orbit.horizontal == 63);
  CHECK(orbit.vertical == -64);
  CHECK(orbit.zoom == 0);
  for (const auto button : {Input::L3, Input::R3}) {
    pad.held = button;
    Input::SubmitLivePad(ControllerPort::kFirst, pad, true);
    REQUIRE(Input::UpdateLiveControllers() == 1);
    CHECK(VS::Field::LiveOrbitInput().zoom == (button == Input::L3 ? 1 : -1));
  }
}

namespace {
namespace field = VS::Field;

struct TargetOrbit {
  LiveControllerGlobals controller;
  VS::test_support::ActorRecordTableScope actors;
  field::FieldCameraState original = field::LoadLiveFieldCameraState();
  field::LiveCameraHost host{original};
  const std::uint32_t mode = host.ControlMode();
  const std::uint32_t flow = host.ActionFlowMode();
  const field::CameraControls controls = field::LiveCameraControls();
  VS::Battle::ActionState action{};
  VS::Battle::ActionState* previous = VS::Battle::actionState;

  explicit TargetOrbit(std::uint32_t phase) {
    PrepareLiveControllers();
    actors.AddActor(0);
    VS::Battle::actionState = &action;
    action.is_player_action = 1;
    host.SetControlMode(field::kControlModeAction);
    host.SetActionFlowMode(phase);
    field::LiveCameraControls() = {.modern = true};
    field::ResetModernZoom();
    auto state = original;
    state.spherical = {.values = {.yaw = 512, .pitch = -384, .distance = 1536},
                       .motion = {.zoom_mode = field::kNearZoom},
                       .preferred_distance = 1536};
    field::StoreLiveFieldCameraState(state);
  }
  ~TargetOrbit() {
    field::ResetModernZoom();
    field::LiveCameraControls() = controls;
    field::StoreLiveFieldCameraState(original);
    host.SetControlMode(mode);
    host.SetActionFlowMode(flow);
    VS::Battle::actionState = previous;
  }
  void InputFrame(std::uint32_t held) {
    Input::PadState pad;
    pad.analog = true;
    pad.held = held;
    pad.sticks = {.lx = 128, .ly = 128, .rx = 255, .ry = 0};
    Input::SubmitLivePad(ControllerPort::kFirst, pad, true);
    REQUIRE(Input::UpdateLiveControllers() == 1);
    field::LiveTrackActionCameraTarget(0);
  }
};
}  // namespace

TEST_CASE(
    "Right stick and clicks control the Modern camera during sphere selection",
    "[modern-camera][target-orbit]") {
  TargetOrbit sphere(GENERATE(field::kFlowChooseDirectTarget,
                              field::kFlowPlaceArea,
                              field::kFlowChooseAreaTarget));
  sphere.InputFrame(0);
  const auto state = field::LoadLiveFieldCameraState();
  CHECK(state.spherical.values.yaw == 449);
  CHECK(state.spherical.values.pitch == -448);
  CHECK_FALSE(field::LiveOrbitView());
  sphere.InputFrame(Input::R3);
  const auto view = field::LiveOrbitView();
  auto zoomed = field::LoadLiveFieldCameraState().spherical.values;
  CHECK(zoomed.distance == 1536);
  zoomed.distance = 1512;
  CHECK((view && view->position == field::ComputeSphericalCameraPosition(
                                       view->look_at, zoomed)));
  sphere.InputFrame(Input::L3);
  const auto restored = field::LiveOrbitView();
  const auto normal = field::LoadLiveFieldCameraState().spherical.values;
  CHECK((restored &&
         restored->position ==
             field::ComputeSphericalCameraPosition(restored->look_at, normal)));
}

TEST_CASE(
    "Enemy, committed and original camera paths ignore Modern sphere input",
    "[modern-camera][target-orbit]") {
  TargetOrbit sphere(field::kFlowChooseDirectTarget);
  SECTION("original") { field::LiveCameraControls().modern = false; }
  SECTION("enemy") { sphere.action.is_player_action = 0; }
  SECTION("committed") {
    sphere.host.SetActionFlowMode(field::kFlowActionLocked);
  }
  sphere.InputFrame(Input::R3);
  const auto angles = field::LoadLiveFieldCameraState().spherical.values;
  CHECK(angles.yaw == 512);
  CHECK(angles.pitch == -384);
  CHECK_FALSE(field::LiveOrbitView());
}

namespace {
void ZoomToShoulder() {
  FeedLivePad(Input::L3);
  REQUIRE(Input::UpdateLiveControllers() == 1);
  VS::Field::LiveUpdateCameraOrbitInput();
  const auto view = VS::Field::LiveOrbitView();
  for (int i = 0; i < 80; ++i) {
    FeedLivePad(Input::R3);
    REQUIRE(Input::UpdateLiveControllers() == 1);
    VS::Field::LiveUpdateCameraOrbitInput();
  }
  const auto close = VS::Field::LiveOrbitView();
  CHECK((view && close && view->position != close->position));
}
}  // namespace

TEST_CASE("Player zoom survives a battle action but never owns a cutscene",
          "[modern-camera][input-controller]") {
  namespace field = VS::Field;
  using Mode = field::FieldControlMode;
  const LiveControllerGlobals saved;
  PrepareLiveControllers();
  auto original = field::LoadLiveFieldCameraState();
  field::LiveCameraHost host(original);
  const auto mode = host.ControlMode();
  const auto controls = field::LiveCameraControls();
  field::LiveCameraControls().modern = true;
  host.SetControlMode(static_cast<unsigned>(Mode::kExploration));
  ZoomToShoulder();
  const auto close = field::LiveOrbitView();
  CHECK(field::LoadLiveFieldCameraState().camera == original.camera);
  host.SetControlMode(static_cast<unsigned>(Mode::kBattleAction));
  CHECK(field::LiveOrbitView() == close);
  const auto display = VS::Render::LiveFrameProjection();
  const auto distance = VS::Render::projectionDistance;
  field::ApplyLiveActionProjection(768);
  CHECK(VS::Render::projectionDistance == 768);
  CHECK(VS::Render::LiveFrameProjection() == display);
  field::ApplyLiveActionProjection(distance);
  host.SetControlMode(static_cast<unsigned>(Mode::kWeaponToggle));
  CHECK(field::LiveOrbitView() == close);
  host.SetControlMode(static_cast<unsigned>(Mode::kCutscene));
  CHECK_FALSE(field::LiveOrbitView());
  field::ResetModernZoom();
  field::LiveCameraControls() = controls;
  host.SetControlMode(mode);
  field::StoreLiveFieldCameraState(original);
}

TEST_CASE(
    "Shoulder zoom follows chest and trap focus instead of pinning Ashley",
    "[modern-camera][interaction-camera-core]") {
  namespace field = VS::Field;
  using Mode = field::FieldControlMode;
  const LiveControllerGlobals saved;
  PrepareLiveControllers();
  VS::test_support::ActorRecordTableScope actors;
  actors.AddActor(0);
  auto original = field::LoadLiveFieldCameraState();
  field::LiveCameraHost host(original);
  const auto mode = host.ControlMode();
  const auto controls = field::LiveCameraControls();
  field::LiveCameraControls().modern = true;
  host.SetControlMode(static_cast<unsigned>(Mode::kExploration));
  ZoomToShoulder();
  const auto shoulder = field::LiveOrbitView();
  auto angles = original.spherical.values;
  angles.distance = field::kShoulderDistance;
  for (auto interaction : {Mode::kChestInteraction, Mode::kTrapInteraction}) {
    host.SetControlMode(static_cast<unsigned>(interaction));
    const auto focus = field::LiveOrbitView();
    CHECK((focus && focus->look_at == original.camera.look_at));
    CHECK((focus && focus->position == field::ComputeSphericalCameraPosition(
                                           original.camera.look_at, angles)));
    CHECK(focus != shoulder);
  }
  host.SetControlMode(static_cast<unsigned>(Mode::kExploration));
  CHECK(field::LiveOrbitView() == shoulder);
  field::ResetModernZoom();
  field::LiveCameraControls() = controls;
  host.SetControlMode(mode);
  field::StoreLiveFieldCameraState(original);
}

TEST_CASE("Live controller updates publish the legacy stick and port state",
          "[input-controller][input]") {
  const LiveControllerGlobals saved;
  PrepareLiveControllers();
  FeedLivePad(0);
  CHECK(Input::UpdateLiveControllers() == 1);
  // The legacy r fields hold the physical left stick (main.c:8803).
  CHECK(VS::Input::LiveControllerState().sticks.left.x == 200);
  CHECK(VS::Input::LiveControllerState().sticks.left.y == 100);
  CHECK(VS::Input::LiveControllerState().sticks.right.x == 128);
  CHECK(VS::Input::LiveControllerState().ports[0].kind ==
        VS::Input::ControllerKind::kAnalogPad);
  CHECK(VS::Input::LiveControllerState().ports[0].connected == 1);
  CHECK(VS::Input::LiveControllerState().ports[0].left_stick.x == 200);
}

TEST_CASE("Live buttons and sticks report the last update by physical side",
          "[input-controller][input]") {
  const LiveControllerGlobals saved;
  PrepareLiveControllers();
  FeedLivePad(kButtonCross);
  CHECK(Input::UpdateLiveControllers() == 1);
  const auto buttons = Input::LiveButtons();
  CHECK(buttons.held == kButtonCross);
  CHECK(buttons.pressed == kButtonCross);
  CHECK(buttons.repeat == kButtonCross);
  CHECK(buttons.previous == kButtonCross);
  CHECK(buttons.released == 0U);
  CHECK(buttons.held_ticks[6] == 1U);
  const auto sticks = Input::LiveSticks();
  CHECK(sticks.left == Input::AnalogStick{.x = 200, .y = 100});
  CHECK(sticks.right == Input::AnalogStick{});
}

TEST_CASE("Live buttons report a release on the next update",
          "[input-controller][input]") {
  const LiveControllerGlobals saved;
  PrepareLiveControllers();
  FeedLivePad(kButtonCross);
  CHECK(Input::UpdateLiveControllers() == 1);
  FeedLivePad(0);
  CHECK(Input::UpdateLiveControllers() == 1);
  const auto buttons = Input::LiveButtons();
  CHECK(buttons.held == 0U);
  CHECK(buttons.released == kButtonCross);
  CHECK(buttons.held_ticks[6] == 0U);
}

TEST_CASE("Live ports publish physical stick sides and connection state",
          "[input-controller][input]") {
  const LiveControllerGlobals saved;
  PrepareLiveControllers();
  Input::PadState pad;
  pad.analog = true;
  pad.sticks = {.lx = 200, .ly = 100, .rx = 60, .ry = 220};
  Input::SubmitLivePad(ControllerPort::kFirst, pad, true);
  REQUIRE(Input::UpdateLiveControllers() == 1);
  const auto ports = Input::LivePorts();
  CHECK(ports[0].kind == ControllerKind::kAnalogPad);
  CHECK(ports[0].connected);
  CHECK(ports[0].left_stick == Input::AnalogStick{200, 100});
  CHECK(ports[0].right_stick == Input::AnalogStick{60, 220});
  Input::SubmitLivePad(ControllerPort::kFirst, pad, false);
  REQUIRE(Input::UpdateLiveControllers() == 1);
  CHECK(Input::LivePorts()[0].left_stick == Input::AnalogStick{});
  Input::InvalidateLiveControllerConnections();
  CHECK_FALSE(Input::LivePorts()[0].connected);
}
