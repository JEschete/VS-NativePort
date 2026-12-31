// Hand-maintained (tools/port/owned.csv).
// Owns sampled controller state, player settings, submitted pad links and
// vibration slots used by Controller.cpp.
#include "Input/ControllerLive.hpp"

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <utility>

#include "Boot/SessionLive.hpp"
#include "Core/Diagnostics.hpp"
#include "Input/Controller.hpp"
#include "Input/Settings.hpp"
#include "Input/Vibration.hpp"
#include "State/Timers.hpp"

// decomp: SLUS_010.40 _portInfo, vs_main_buttonsReleased,
// _buttonHeldFrameCount, vs_main_stickPosBuf, vs_main_buttonRepeat,
// vs_main_buttonsPreviousState, vs_main_buttonsPressed, vs_main_buttonsState
// and vs_main_settings (src/SLUS_010.40/main.c:1042), zero like the PS1 BSS.
namespace VS::Input {
namespace {
ControllerState liveController{
    .ports = {ControllerPortState{.left_stick = {0, 0}, .right_stick = {0, 0}},
              ControllerPortState{.left_stick = {0, 0}, .right_stick = {0, 0}}},
    .buttons = {},
    .sticks = {.left = {0, 0}, .right = {0, 0}},
};
Settings liveSettings;

// libpad port IDs: port index << 4.
constexpr int kPortIdShift = 4;
// Patterns are a few steps long; a stream not ended within this many bytes
// is refused rather than followed through memory.
constexpr std::size_t kMaxPatternBytes = 4096;

std::uint64_t refusedRequests = 0;
VibrationState liveVibration;

// A port's link to its pad: the submitted report, and whether the game
// registered its motor commands (PadSetAct) and the pad accepted their
// alignment (PadSetActAlign).
struct PadLink {
  PadSample sample;
  MouseInput pending_mouse{};
  MouseInput mouse{};
  std::uint32_t pending_presses = 0;
  std::uint32_t ability_presses = 0;
  bool motors_registered = false;
  bool motors_aligned = false;
};
std::array<PadLink, kControllerPortCount> padLinks;

// libpad PadInfoMode answers for a DualShock (psx-spx "Controllers"): its
// current ID is 7 in analog mode and 4 in digital mode, and its extended ID 7
// says it can switch modes and has motors.
constexpr std::int32_t kAnalogPadId = 7;
constexpr std::int32_t kDigitalPadId = 4;
constexpr std::int32_t kDualShockExtendedId = 7;
constexpr std::int32_t kAnalogModeOffset = 1;

// Reports the first occurrence and then every power of two.
bool Reportable(std::uint64_t count) noexcept {
  return (count & (count - 1)) == 0;
}

void Refused(const char* operation, const char* reason, std::int64_t value) {
  ++refusedRequests;
  if (Reportable(refusedRequests)) {
    VS::Core::Warnf(
        "input", "%s: %s (%" PRId64 "); nothing changed (refusal %" PRIu64 ")",
        operation, reason, value, refusedRequests);
  }
}

// The sound and vibration bytes last reported as not 0 or 1, so a held
// altered value is reported once rather than every tick.
std::optional<std::array<std::uint8_t, 2>> reportedInexactDevice;

void ReportInexactDeviceSettings(const DecodedDeviceSettings& decoded) {
  if (decoded.exact) {
    reportedInexactDevice.reset();
    return;
  }
  const std::array<std::uint8_t, 2> bytes{liveSettings.mono_sound,
                                          liveSettings.vibration_on};
  if (reportedInexactDevice == bytes) {
    return;
  }
  reportedInexactDevice = bytes;
  const bool mono = decoded.settings.sound_output == SoundOutput::kMono;
  const bool vibration = decoded.settings.vibration == Vibration::kOn;
  VS::Core::Warnf("input",
                  "settings sound byte %u and vibration byte %u are not 0 or "
                  "1; the devices apply %s output and vibration %s",
                  static_cast<unsigned>(bytes[0]),
                  static_cast<unsigned>(bytes[1]), mono ? "mono" : "stereo",
                  vibration ? "on" : "off");
}

int PortId(ControllerPort port) noexcept {
  return static_cast<int>(port) << kPortIdShift;
}

std::size_t PortIndex(ControllerPort port) noexcept {
  return static_cast<std::size_t>(port);
}

std::optional<ControllerPort> PortFromId(int port_id) noexcept {
  for (const ControllerPort port :
       {ControllerPort::kFirst, ControllerPort::kSecond}) {
    if (PortId(port) == port_id) {
      return port;
    }
  }
  return std::nullopt;
}

ControllerPortState LoadPort(ControllerPort port) noexcept {
  return liveController.ports[PortIndex(port)];
}

void StorePort(ControllerPort port, const ControllerPortState& state) noexcept {
  liveController.ports[PortIndex(port)] = state;
}

ControllerPorts LoadPorts() noexcept { return liveController.ports; }

void StorePorts(const ControllerPorts& ports) noexcept {
  liveController.ports = ports;
}

PadLink& LinkFor(ControllerPort port) noexcept {
  return std::span(padLinks)[PortIndex(port)];
}

// The submitted pads and the motor links in place of libpad. The registered
// motor commands are the port record's actuator bytes, read when the host
// loop asks for the rumble (LiveRumble).
class LivePadHost final : public ControllerHost {
 public:
  std::int32_t QueryMode(ControllerPort port, PadInfoQuery query) override {
    const PadSample& sample = LinkFor(port).sample;
    if (!sample.connected) {
      return 0;
    }
    switch (query) {
      case PadInfoQuery::kCurrentId:
        return sample.analog ? kAnalogPadId : kDigitalPadId;
      case PadInfoQuery::kCurrentExtendedId:
        return kDualShockExtendedId;
      case PadInfoQuery::kCurrentModeOffset:
        return sample.analog ? kAnalogModeOffset : 0;
    }
    return 0;
  }

  // The submitted pad keeps the mode its device reports.
  void SetMainMode(ControllerPort /*port*/, std::int32_t /*mode_offset*/,
                   std::uint8_t /*lock*/) override {}

  PadConnection ConnectionState(ControllerPort port) override {
    return LinkFor(port).sample.connected ? PadConnection::kStable
                                          : PadConnection::kDisconnected;
  }

  void RegisterMotorCommands(ControllerPort port) override {
    LinkFor(port).motors_registered = true;
  }

  // _actParams (main.c) assigns command byte 0 to the small motor and byte 1
  // to the large one, the alignment a DualShock accepts.
  bool AlignMotors(ControllerPort port) override {
    LinkFor(port).motors_aligned = true;
    return true;
  }

  PadSample Sample(ControllerPort port) override {
    return LinkFor(port).sample;
  }
};

// The bytes a playing pattern reads: both (frames, level) streams through
// their terminating zero-frame step (main.c:8721-8745).
std::span<const std::byte> PatternExtent(
    std::span<const std::byte> window) noexcept {
  if (window.empty()) {
    return {};
  }
  const std::array<std::size_t, kMotorCount> starts{
      1, std::to_integer<std::size_t>(window.front())};
  std::size_t end = 0;
  for (std::size_t cursor : starts) {
    while (cursor < window.size() && window.size() - cursor >= 2 &&
           window[cursor] != std::byte{0}) {
      cursor += 2;
    }
    if (cursor >= window.size() || window.size() - cursor < 2) {
      return {};
    }
    end = std::max(end, cursor + 2);
  }
  return window.first(end);
}

std::span<const std::byte> ReadVibrationPattern(
    std::span<const std::byte> pattern, std::uint32_t request) {
  if (pattern.size() > std::numeric_limits<std::uint32_t>::max()) {
    Refused("StartLiveVibrationPattern", "pattern exceeds cursor range",
            request);
    return {};
  }
  const std::span<const std::byte> extent = PatternExtent(pattern);
  if (extent.empty()) {
    Refused("StartLiveVibrationPattern", "unterminated pattern, slot request",
            request);
  }
  return extent;
}

ButtonState LoadButtons() noexcept {
  return {.previous = liveController.buttons.previous,
          .held_ticks = liveController.buttons.held_ticks};
}

void StoreControllerState(const ControllerState& state) noexcept {
  liveController = state;
}

ControllerFrame PollLiveControllers() {
  ControllerState state{
      .ports = LoadPorts(), .buttons = LoadButtons(), .sticks = {}};
  DeviceSettings device = LiveDeviceSettings();
  const ControllerFrameOptions options{
      .tick_speed = static_cast<std::uint32_t>(VS::State::tickSpeed),
      .soft_reset_enabled = VS::Boot::LiveSessionState().soft_reset.enabled,
  };
  LivePadHost host;
  auto& first = LinkFor(ControllerPort::kFirst);
  first.mouse = std::exchange(first.pending_mouse, MouseInput{});
  const auto held = first.sample.buttons;
  first.sample.buttons |= static_cast<std::uint16_t>(first.mouse.navigation);
  const ControllerFrame frame = UpdateControllers(state, device, host, options);
  first.sample.buttons = held;
  first.ability_presses = std::exchange(first.pending_presses, 0U);
  StoreControllerState(state);
  if (frame == ControllerFrame::kSoftReset) {
    SetLiveDeviceSettings(device);
  }
  return frame;
}
}  // namespace

ActionState LiveActions() noexcept {
  return {.held = ActionSet::FromPadWord(liveController.buttons.held),
          .pressed = ActionSet::FromPadWord(liveController.buttons.pressed)};
}

ButtonState LiveButtons() noexcept { return liveController.buttons; }

std::uint32_t LiveAbilityPresses() noexcept {
  return liveController.buttons.pressed |
         LinkFor(ControllerPort::kFirst).ability_presses;
}

StickPositions LiveSticks() noexcept { return liveController.sticks; }

ControllerPorts LivePorts() noexcept { return LoadPorts(); }
ControllerState& LiveControllerState() noexcept { return liveController; }
Settings& LiveSettings() noexcept { return liveSettings; }

DeviceSettings LiveDeviceSettings() {
  const DecodedDeviceSettings decoded = DecodeDeviceSettings(liveSettings);
  ReportInexactDeviceSettings(decoded);
  return decoded.settings;
}

void SetLiveDeviceSettings(DeviceSettings device) {
  EncodeDeviceSettings(device, liveSettings);
}

void SubmitLivePad(ControllerPort port, const PadState& pad, bool connected) {
  auto& link = LinkFor(port);
  auto& mouse = link.pending_mouse;
  if (!connected || pad.reset_presses || mouse.context != pad.mouse.context) {
    mouse = {};
    link.mouse = {};
  }
  if (connected && port == ControllerPort::kFirst) {
    // The controller can poll only once in several host fields. Accumulate
    // relative movement, but keep just the latest button levels.
    mouse.context = pad.mouse.context;
    mouse.move = pad.mouse.move;
    mouse.orbit = pad.mouse.orbit;
    mouse.navigation |= pad.mouse.navigation;
    const auto add = [](int a, int b) {
      constexpr int kLimit = 512;
      return std::clamp(a + std::clamp(b, -kLimit, kLimit), -kLimit, kLimit);
    };
    mouse.turn = add(mouse.turn, pad.mouse.turn);
    mouse.yaw = add(mouse.yaw, pad.mouse.yaw);
    mouse.pitch = add(mouse.pitch, pad.mouse.pitch);
    mouse.zoom = add(mouse.zoom, pad.mouse.zoom);
  }
  if (!connected || pad.reset_presses) {
    link.ability_presses = link.pending_presses = 0;
  }
  if (connected && port == ControllerPort::kFirst) {
    link.pending_presses |= pad.ability_presses;
  }
  link.sample = {
      .connected = connected,
      .analog = connected && pad.analog,
      .buttons = static_cast<std::uint16_t>(connected ? pad.held : 0U),
      .left_stick = {.x = pad.sticks.lx, .y = pad.sticks.ly},
      .right_stick = {.x = pad.sticks.rx, .y = pad.sticks.ry},
  };
}

std::uint32_t LivePadButtons() noexcept {
  return LinkFor(ControllerPort::kFirst).sample.buttons;
}

MouseInput LiveMouse() noexcept {
  return LinkFor(ControllerPort::kFirst).mouse;
}

void ResetLivePadLinks() { padLinks = {}; }

// The levels the libpad shim derived from the registered command bytes: the
// large motor's byte scaled to the full range, the small motor on or off
// (main.c:8698 vs_main_setVibrateParams writes them).
Rumble LiveRumble(ControllerPort port) {
  const PadLink& link = LinkFor(port);
  if (!link.sample.connected || !link.sample.analog ||
      !link.motors_registered || !link.motors_aligned ||
      LiveDeviceSettings().vibration == Vibration::kOff) {
    return {};
  }
  constexpr unsigned kByteToLevel = 257;
  constexpr std::uint8_t kSmallMotorOn = 1;
  const auto& commands = liveController.ports[PortIndex(port)].motor_commands;
  const std::uint8_t large = commands[static_cast<std::size_t>(Motor::kLarge)];
  const std::uint8_t small = commands[static_cast<std::size_t>(Motor::kSmall)];
  return {
      .low_frequency = static_cast<std::uint16_t>(large * kByteToLevel),
      .high_frequency = (small & kSmallMotorOn) != 0
                            ? std::numeric_limits<std::uint16_t>::max()
                            : std::uint16_t{0},
  };
}

VibrationState& LiveVibrationState() noexcept { return liveVibration; }

std::uint64_t RefusedLiveControllerRequestCount() noexcept {
  return refusedRequests;
}

void InvalidateLiveControllerConnections() {
  auto& first = LinkFor(ControllerPort::kFirst);
  first.ability_presses = first.pending_presses = 0;
  ControllerPorts ports = LoadPorts();
  InvalidateControllerConnections(ports);
  StorePorts(ports);
}

void UnlockLiveAnalogModeSwitch() {
  ControllerPorts ports = LoadPorts();
  LivePadHost host;
  UnlockAnalogModeSwitch(ports, host);
  StorePorts(ports);
}

void ConfigureLiveControllerActuators(int port_id) {
  const std::optional<ControllerPort> port = PortFromId(port_id);
  if (!port) {
    Refused("ConfigureLiveControllerActuators", "unknown port ID", port_id);
    return;
  }
  ControllerPortState state = LoadPort(*port);
  LivePadHost host;
  ConfigureControllerActuators(state, *port, host);
  StorePort(*port, state);
}

int ReadLiveControllerPort(int port_id) {
  const std::optional<ControllerPort> port = PortFromId(port_id);
  if (!port) {
    Refused("ReadLiveControllerPort", "unknown port ID", port_id);
    return 0;
  }
  ControllerPortState state = LoadPort(*port);
  LivePadHost host;
  const std::uint32_t buttons =
      ReadControllerPort(state, *port, host.Sample(*port), host);
  StorePort(*port, state);
  return static_cast<int>(buttons);
}

void UpdateLiveControllerConnection(int port_id) {
  const std::optional<ControllerPort> port = PortFromId(port_id);
  if (!port) {
    Refused("UpdateLiveControllerConnection", "unknown port ID", port_id);
    return;
  }
  ControllerPortState state = LoadPort(*port);
  LivePadHost host;
  UpdateControllerConnection(state, *port, host);
  StorePort(*port, state);
}

void SetLiveMotorCommand(int port_index, int motor, std::uint8_t command) {
  if (port_index < 0 ||
      static_cast<std::size_t>(port_index) >= kControllerPortCount) {
    Refused("SetLiveMotorCommand", "unknown port index", port_index);
    return;
  }
  if (motor < 0 || static_cast<std::size_t>(motor) >= kMotorCount) {
    Refused("SetLiveMotorCommand", "unknown motor", motor);
    return;
  }
  const auto port = static_cast<ControllerPort>(port_index);
  ControllerPortState state = LoadPort(port);
  SetMotorCommand(state, static_cast<Motor>(motor), command);
  StorePort(port, state);
}

int StartLiveVibrationPattern(std::span<const std::byte> pattern,
                              std::uint32_t request, int owner) {
  const std::span<const std::byte> extent =
      ReadVibrationPattern(pattern, request);
  if (extent.empty()) {
    return 0;
  }
  return static_cast<int>(
      StartVibrationPattern(liveVibration, extent, request, owner));
}

int StartLiveOwnedVibrationPattern(std::span<const std::byte> pattern,
                                   std::uint32_t request, int owner) {
  const std::span<const std::byte> extent =
      ReadVibrationPattern(pattern, request);
  if (extent.empty()) {
    return 0;
  }
  try {
    const auto storage = std::make_shared<const VibrationPattern::Storage>(
        extent.begin(), extent.end());
    return static_cast<int>(
        StartOwnedVibrationPattern(liveVibration, storage, request, owner));
  } catch (const std::bad_alloc&) {
    Refused("StartLiveOwnedVibrationPattern",
            "pattern allocation failed, slot request", request);
    return 0;
  }
}

int StartLiveOwnedVibrationSteps(const VibrationSteps& pattern,
                                 std::uint32_t request, int owner) {
  try {
    auto storage = std::make_shared<const VibrationSteps>(pattern);
    return static_cast<int>(StartOwnedVibrationSteps(
        liveVibration, std::move(storage), request, owner));
  } catch (const std::bad_alloc&) {
    Refused("StartLiveOwnedVibrationSteps",
            "pattern allocation failed, slot request", request);
    return 0;
  }
}

int StartLiveVibrationPattern(const char* pattern, std::uint32_t request,
                              int owner) {
  if (pattern == nullptr) {
    Refused("StartLiveVibrationPattern", "null pattern for slot request",
            request);
    return 0;
  }
  return StartLiveVibrationPattern(
      {reinterpret_cast<const std::byte*>(pattern), kMaxPatternBytes}, request,
      owner);
}

int StopLiveVibrationPatterns(std::uint32_t selector, int owner) {
  return static_cast<int>(
      StopVibrationPatterns(liveVibration, selector, owner));
}

void ResetLiveVibrationPatterns() {
  ControllerPorts ports = LoadPorts();
  ResetVibrationPatterns(liveVibration, ports);
  StorePorts(ports);
}

void UpdateLiveVibrationPatterns() {
  ControllerPortState first = LoadPort(ControllerPort::kFirst);
  const std::uint32_t outside = UpdateVibrationPatterns(
      liveVibration, first, LiveDeviceSettings().vibration);
  StorePort(ControllerPort::kFirst, first);
  if (outside != 0) {
    Refused("UpdateLiveVibrationPatterns", "pattern reads outside the pattern",
            outside);
  }
}

void PlayLiveVibrationPreset(int index) {
  const auto presets = std::as_bytes(std::span(kVibrationPresets));
  const auto started = PlayVibrationPreset(liveVibration, presets, index);
  if (!started && started.error() != VibrationPresetError::kNotListed) {
    Refused("PlayLiveVibrationPreset",
            VibrationPresetErrorName(started.error()), index);
  }
}

// main.c:8872-8876: a soft reset restarts at the title and does not return.
int UpdateLiveControllers() {
  if (PollLiveControllers() == ControllerFrame::kSoftReset) {
    VS::Boot::ResetToTitleLive();
  }
  return 1;
}
}  // namespace VS::Input
