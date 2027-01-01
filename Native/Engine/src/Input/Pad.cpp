#include "Input/Pad.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <utility>

#include "Core/Log.hpp"
#include "Input/Actions.hpp"
#include "Input/Bindings.hpp"
#include "Input/Controller.hpp"

namespace VS::Input {

namespace {

constexpr u32 kRepeatDelay = 20;
constexpr u32 kRepeatPeriod = 4;
constexpr i32 kAxisCenter = -std::numeric_limits<Sint16>::min();
constexpr int kAxisByteShift = std::numeric_limits<u8>::digits;
constexpr u8 kDpadLowThreshold = 16;
constexpr u8 kDpadHighThreshold = 241;
constexpr u32 kRumbleDurationMs = 250;
constexpr u64 kRumbleRefreshMs = 100;
constexpr Rumble kStillMotors{};
const InputSystem* promptSource = nullptr;
constexpr auto* kBackgroundHint = SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS;

bool RestoreBackgroundHint(
    const std::optional<std::string>& previous) noexcept {
  return previous ? SDL_SetHint(kBackgroundHint, previous->c_str())
                  : SDL_ResetHint(kBackgroundHint);
}

// SDL's button for each digital GamepadControl, kSouth..kBack.
constexpr std::array<SDL_GamepadButton, kGamepadButtonCount> kGamepadButtons{
    SDL_GAMEPAD_BUTTON_SOUTH,         SDL_GAMEPAD_BUTTON_EAST,
    SDL_GAMEPAD_BUTTON_WEST,          SDL_GAMEPAD_BUTTON_NORTH,
    SDL_GAMEPAD_BUTTON_DPAD_UP,       SDL_GAMEPAD_BUTTON_DPAD_DOWN,
    SDL_GAMEPAD_BUTTON_DPAD_LEFT,     SDL_GAMEPAD_BUTTON_DPAD_RIGHT,
    SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
    SDL_GAMEPAD_BUTTON_LEFT_STICK,    SDL_GAMEPAD_BUTTON_RIGHT_STICK,
    SDL_GAMEPAD_BUTTON_START,         SDL_GAMEPAD_BUTTON_BACK,
};

u8 AxisToByte(Sint16 value) {
  return static_cast<u8>((static_cast<i32>(value) + kAxisCenter) >>
                         kAxisByteShift);
}

// Encode the live part of a radial stick back into the native consumers'
// ranges (0..63 and 193..255). Applying a second dead zone would lose travel.
u8 LiveAxis(double value) {
  constexpr int kBoundary = 64;
  const auto amount = static_cast<int>(std::round(value * kBoundary));
  if (amount == 0) return Sticks::kCenter;
  const int edge = amount < 0 ? -kBoundary : kBoundary;
  return static_cast<u8>(
      std::clamp<int>(Sticks::kCenter + edge + amount, 0, UINT8_MAX));
}

std::pair<u8, u8> StickBytes(Sint16 x, Sint16 y, u32 percent) {
  if (percent == 0) return {AxisToByte(x), AxisToByte(y)};
  constexpr double kPercent = 100.0;
  const double zone = kAxisCenter * (percent / kPercent);
  const auto radius = std::hypot(x, y);
  if (radius <= zone) return {Sticks::kCenter, Sticks::kCenter};
  const double reach =
      (std::min<double>(radius, kAxisCenter) - zone) / (kAxisCenter - zone);
  return {LiveAxis(x / radius * reach), LiveAxis(y / radius * reach)};
}

bool Deflected(u8 x, u8 y) {
  return MapStickDeadZone(x) != 0 || MapStickDeadZone(y) != 0;
}

GamepadSnapshot ReadGamepad(SDL_Gamepad* pad) {
  GamepadSnapshot snapshot;
  if (!pad) return snapshot;
  for (usize index = 0; index < kGamepadButtons.size(); ++index) {
    snapshot.buttons.at(index) =
        SDL_GetGamepadButton(pad, kGamepadButtons.at(index));
  }
  snapshot.left_trigger =
      SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
  snapshot.right_trigger =
      SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
  return snapshot;
}

}  // namespace

// The SDL snapshot at the end of a pump cannot describe a tap that has
// already ended. Keep the mapped changes only until their logical field.
struct InputSystem::PhysicalEdges {
  static constexpr u32 kAbilityMask = Square | Triangle | Circle;
  struct Change {
    u64 timestamp;
    u32 before;
    u32 after;
  };
  std::deque<Change> changes;
  std::array<bool, SDL_SCANCODE_COUNT> keys{};
  GamepadSnapshot pad;
  u32 held = 0;
  bool reset = false;

  u32 Mapped(const Bindings& bindings) const {
    return (ResolveKeyboard(bindings, keys).PadWord() |
            ResolveGamepad(bindings, pad).PadWord()) &
           kAbilityMask;
  }

  bool Apply(const SDL_Event& ev, SDL_Gamepad* device) {
    switch (ev.type) {
      case SDL_EVENT_KEY_DOWN:
      case SDL_EVENT_KEY_UP:
        if (ev.key.repeat || ev.key.scancode <= SDL_SCANCODE_UNKNOWN ||
            ev.key.scancode >= SDL_SCANCODE_COUNT) {
          return false;
        }
        keys.at(ev.key.scancode) = ev.type == SDL_EVENT_KEY_DOWN;
        return true;
      case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
      case SDL_EVENT_GAMEPAD_BUTTON_UP: {
        if (!device || ev.gbutton.which != SDL_GetGamepadID(device)) {
          return false;
        }
        const auto button =
            std::ranges::find(kGamepadButtons, ev.gbutton.button);
        if (button == kGamepadButtons.end()) return false;
        pad.buttons.at(static_cast<usize>(button - kGamepadButtons.begin())) =
            ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        return true;
      }
      case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (!device || ev.gaxis.which != SDL_GetGamepadID(device)) return false;
        if (ev.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER) {
          pad.left_trigger = ev.gaxis.value;
        } else if (ev.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) {
          pad.right_trigger = ev.gaxis.value;
        } else {
          return false;
        }
        return true;
      default:
        return false;
    }
  }

  u32 TakeThrough(u64 field_end_ns, u32& raw) {
    u32 presses = 0;
    while (!changes.empty() && changes.front().timestamp <= field_end_ns) {
      const auto& edge = changes.front();
      presses |= edge.after & ~edge.before;
      changes.pop_front();
    }
    if (!changes.empty()) {
      raw = (raw & ~kAbilityMask) | changes.front().before;
    }
    return presses;
  }
};

std::string DescribeButtons(u32 mask) {
  std::string out;
  for (const Action action : kActions) {
    if ((mask & ActionBit(action)) != 0) {
      if (!out.empty()) {
        out += '+';
      }
      out += ActionName(action);
    }
  }
  return out.empty() ? "-" : out;
}

u32 ParseButtons(std::string_view names) {
  u32 mask = 0;
  while (!names.empty()) {
    const usize plus = names.find('+');
    if (const auto action = ParseAction(names.substr(0, plus))) {
      mask |= ActionBit(*action);
    }
    names = plus == std::string_view::npos ? std::string_view{}
                                           : names.substr(plus + 1);
  }
  return mask;
}

InputSystem::InputSystem() : m_edges_(std::make_unique<PhysicalEdges>()) {}
InputSystem::~InputSystem() {
  EnableDevicePrompts(false);
  CloseGamepad();
  if (m_background_pad_ && !RestoreBackgroundHint(m_previous_hint_)) {
    SDL_LogWarn(SDL_LOG_CATEGORY_INPUT, "SDL background hint restore failed");
  }
}

void InputSystem::ResetEdges() {
  m_pad_directions_ = 0;
  m_edges_->reset = true;
  m_edges_->changes.clear();
  m_edges_->keys.fill(false);
  int count = 0;
  const auto* keys = SDL_GetKeyboardState(&count);
  if (m_focused_ && keys && count > 0) {
    std::copy_n(keys,
                std::min(static_cast<usize>(count), m_edges_->keys.size()),
                m_edges_->keys.begin());
  }
  m_edges_->pad = ReadGamepad(m_pad_);
  m_edges_->held = m_edges_->Mapped(m_bindings_);
}

void InputSystem::SetBindings(Bindings bindings) {
  m_bindings_ = std::move(bindings);
  BlockHeld();
}

void InputSystem::BlockHeld() {
  ResetEdges();
  Sticks sticks;
  m_suppressed_ = SampleDevices(sticks);
  m_block_left_ = Deflected(sticks.lx, sticks.ly);
  m_block_right_ = Deflected(sticks.rx, sticks.ry);
}

std::expected<void, std::string> InputSystem::SetStickDeadZone(u32 percent) {
  constexpr u32 kMaximum = 30;
  if (percent > kMaximum) return std::unexpected("Invalid stick dead zone");
  if (m_dead_zone_ != percent) {
    m_dead_zone_ = percent;
    BlockHeld();
  }
  return {};
}

std::expected<void, std::string> InputSystem::AllowBackgroundPad(bool enabled) {
  if (enabled == m_background_pad_) return {};
  if (enabled) {
    if (const auto* value = SDL_GetHint(kBackgroundHint)) {
      m_previous_hint_ = value;
    }
    if (!SDL_SetHint(kBackgroundHint, "1")) {
      m_previous_hint_.reset();
      return std::unexpected("SDL refused background gamepad input");
    }
  } else {
    if (!RestoreBackgroundHint(m_previous_hint_)) {
      return std::unexpected("SDL background hint restore failed");
    }
    m_previous_hint_.reset();
  }
  m_background_pad_ = enabled;
  BlockHeld();
  return {};
}

bool InputSystem::ShouldPause() const {
  return m_devices_ && !m_focused_ && !(m_background_pad_ && m_pad_);
}

void InputSystem::SetFocused(bool focused) {
  if (m_focused_ == focused || !m_devices_) return;
  m_focused_ = focused;
  if (!focused) SetMouseContext(MouseContext::kOff);
  ResetEdges();
  if (focused) m_suppressed_ |= SampleKeyboard();
}

void InputSystem::SetDevicesEnabled(bool enabled) {
  if (m_devices_ == enabled) return;
  m_devices_ = enabled;
  if (!enabled) m_using_pad_ = false;
  if (!enabled) SetMouseContext(MouseContext::kOff);
  ResetEdges();
}

void InputSystem::Notify(std::string_view message) {
  if (!m_notices_) return;
  constexpr u32 kNoticeFields = 150;
  m_notice_ticks_ = kNoticeFields;
  m_notice_ = message;
}

void InputSystem::EnableControllerNotices(bool enabled) {
  m_notices_ = enabled;
  m_notice_ticks_ = 0;
  Notify(m_devices_ && m_pad_ ? "CONTROLLER CONNECTED" : "NO CONTROLLER");
}

std::string_view InputSystem::ControllerNotice() const {
  return m_notice_ticks_ ? m_notice_ : std::string_view{};
}

bool InputSystem::OpenGamepad(u32 instance_id) {
  m_pad_ = SDL_OpenGamepad(instance_id);
  if (!m_pad_) {
    VS::Core::LogWarn("input", "opening gamepad {}: {}", instance_id,
                      SDL_GetError());
    return false;
  }
  VS::Core::LogInfo("input", "gamepad connected: {}", GamepadName());
  if (m_devices_) {
    m_using_pad_ = true;
    Notify(m_seen_pad_ ? "CONTROLLER RECONNECTED" : "CONTROLLER CONNECTED");
    m_seen_pad_ = true;
  }
  ResetEdges();
  return true;
}

void InputSystem::CloseGamepad() {
  m_using_pad_ = false;
  if (m_pad_) {
    if (m_rumble_ != kStillMotors && !SDL_RumbleGamepad(m_pad_, 0, 0, 0)) {
      SDL_LogWarn(SDL_LOG_CATEGORY_INPUT, "stopping gamepad rumble: %s",
                  SDL_GetError());
    }
    SDL_CloseGamepad(m_pad_);
    m_pad_ = nullptr;
  }
  m_rumble_ = {};
  m_rumble_updated_ = 0;
  m_rumble_error_ = false;
}

void InputSystem::SetMouseContext(MouseContext context) {
  if (!m_devices_ || !m_focused_ || m_suspended_) context = MouseContext::kOff;
  if (m_mouse_.context == context) return;
  m_mouse_ = {.context = context};
  m_left_ = m_right_ = false;
}

bool InputSystem::WantsRelativeMouse() const {
  return m_mouse_.context == MouseContext::kLook ||
         (m_mouse_.context == MouseContext::kField && (m_left_ || m_right_));
}

void InputSystem::HandleMouse(const SDL_Event& event) {
  const auto context = m_mouse_.context;
  if (context == MouseContext::kOff) return;
  if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
      event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
    const bool down = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
    if (event.button.button == SDL_BUTTON_LEFT) {
      m_left_ = down;
      if (down && context == MouseContext::kMenu) m_mouse_.navigation |= Circle;
    }
    if (event.button.button == SDL_BUTTON_RIGHT) {
      m_right_ = down;
      if (down && context != MouseContext::kField) m_mouse_.navigation |= Cross;
    }
  } else if (event.type == SDL_EVENT_MOUSE_MOTION && WantsRelativeMouse()) {
    const auto add = [](int& total, float delta) {
      constexpr float kMaxDelta = 512;
      if (std::isfinite(delta)) {
        total = static_cast<int>(std::round(std::clamp(
            static_cast<float>(total) + delta, -kMaxDelta, kMaxDelta)));
      }
    };
    if (context == MouseContext::kLook || m_right_) {
      add(m_mouse_.yaw, event.motion.xrel);
      add(m_mouse_.pitch, event.motion.yrel);
    } else {
      add(m_mouse_.turn, event.motion.xrel);
    }
  } else if (event.type == SDL_EVENT_MOUSE_WHEEL) {
    const float y = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED
                        ? -event.wheel.y
                        : event.wheel.y;
    if (y == 0 || !std::isfinite(y)) return;
    if (context == MouseContext::kMenu) {
      m_mouse_.navigation |= y > 0 ? Up : Down;
    } else if (context == MouseContext::kField) {
      constexpr int kMaxNotches = 8;
      m_mouse_.zoom = std::clamp(m_mouse_.zoom + (y > 0 ? -1 : 1), -kMaxNotches,
                                 kMaxNotches);
    }
  }
}

void InputSystem::HandleEvent(const SDL_Event& ev) {
  if (m_devices_ && !m_suspended_ && !ShouldPause()) TrackDevice(ev);
  HandleMouse(ev);
  if (ev.type == SDL_EVENT_WINDOW_FOCUS_LOST ||
      ev.type == SDL_EVENT_WINDOW_MINIMIZED) {
    SetFocused(false);
  } else if (ev.type == SDL_EVENT_GAMEPAD_ADDED && !m_pad_) {
    OpenGamepad(ev.gdevice.which);
  } else if (ev.type == SDL_EVENT_GAMEPAD_REMOVED && m_pad_ &&
             SDL_GetGamepadID(m_pad_) == ev.gdevice.which) {
    VS::Core::LogInfo("input", "gamepad disconnected: {}", GamepadName());
    CloseGamepad();
    ResetEdges();
    if (m_devices_) Notify("CONTROLLER DISCONNECTED");
    int count = 0;
    const std::unique_ptr<SDL_JoystickID, decltype(&SDL_free)> devices(
        SDL_GetGamepads(&count), SDL_free);
    if (!devices) {
      VS::Core::LogWarn("input", "listing gamepads: {}", SDL_GetError());
      return;
    }
    for (int index = 0; index < count; ++index) {
      if (OpenGamepad(devices.get()[index])) {
        if (m_devices_) Notify("CONTROLLER SWITCHED");
        break;
      }
    }
  } else if (m_devices_ && !m_suspended_ && !ShouldPause() &&
             (m_focused_ ||
              (ev.type != SDL_EVENT_KEY_DOWN && ev.type != SDL_EVENT_KEY_UP)) &&
             m_edges_->Apply(ev, m_pad_)) {
    const u32 held = m_edges_->Mapped(m_bindings_);
    if (held != m_edges_->held) {
      m_edges_->changes.push_back({ev.common.timestamp, m_edges_->held, held});
      m_edges_->held = held;
    }
  }
}

void InputSystem::TrackDevice(const SDL_Event& event) {
  if (m_focused_ && event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
    const auto key = static_cast<Key>(event.key.scancode);
    for (const auto& keys : m_bindings_.keys) {
      if (std::ranges::contains(keys, key)) m_using_pad_ = false;
    }
  } else if (m_focused_ && m_mouse_.context != MouseContext::kOff &&
             (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
              event.type == SDL_EVENT_MOUSE_WHEEL)) {
    m_using_pad_ = false;
  } else if (m_pad_ && event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
             event.gbutton.which == SDL_GetGamepadID(m_pad_)) {
    m_using_pad_ = true;
  } else if (m_pad_ && event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION &&
             event.gaxis.which == SDL_GetGamepadID(m_pad_)) {
    const auto& axis = event.gaxis;
    const bool trigger = axis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ||
                         axis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
    if (trigger ? axis.value > m_bindings_.trigger_threshold
                : MapStickDeadZone(
                      StickBytes(axis.value, 0, m_dead_zone_).first) != 0) {
      m_using_pad_ = true;
    }
  }
}

namespace {
std::string_view PadLabel(SDL_Gamepad* pad, GamepadControl control) {
  const auto type = SDL_GetGamepadType(pad);
  const bool ps = type == SDL_GAMEPAD_TYPE_PS3 ||
                  type == SDL_GAMEPAD_TYPE_PS4 || type == SDL_GAMEPAD_TYPE_PS5;
  const bool nintendo = type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO ||
                        type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR;
  switch (control) {
    case GamepadControl::kLeftShoulder:
      return ps ? "L1" : nintendo ? "L" : "LB";
    case GamepadControl::kRightShoulder:
      return ps ? "R1" : nintendo ? "R" : "RB";
    case GamepadControl::kLeftTrigger:
      return ps ? "L2" : nintendo ? "ZL" : "LT";
    case GamepadControl::kRightTrigger:
      return ps ? "R2" : nintendo ? "ZR" : "RT";
    case GamepadControl::kLeftStick:
      return ps ? "L3" : "LS";
    case GamepadControl::kRightStick:
      return ps ? "R3" : "RS";
    case GamepadControl::kBack:
      if (type == SDL_GAMEPAD_TYPE_PS4) return "Share";
      if (type == SDL_GAMEPAD_TYPE_PS5) return "Create";
      if (type == SDL_GAMEPAD_TYPE_XBOXONE) return "View";
      return ps ? "Select" : nintendo ? "-" : "Back";
    case GamepadControl::kStart:
      if (type == SDL_GAMEPAD_TYPE_PS4 || type == SDL_GAMEPAD_TYPE_PS5) {
        return "Options";
      }
      if (type == SDL_GAMEPAD_TYPE_XBOXONE) return "Menu";
      return nintendo ? "+" : "Start";
    case GamepadControl::kDpadUp:
      return "Up";
    case GamepadControl::kDpadDown:
      return "Down";
    case GamepadControl::kDpadLeft:
      return "Left";
    case GamepadControl::kDpadRight:
      return "Right";
    default:
      break;
  }
  const auto button = kGamepadButtons.at(static_cast<usize>(control));
  switch (SDL_GetGamepadButtonLabel(pad, button)) {
    case SDL_GAMEPAD_BUTTON_LABEL_A:
      return "A";
    case SDL_GAMEPAD_BUTTON_LABEL_B:
      return "B";
    case SDL_GAMEPAD_BUTTON_LABEL_X:
      return "X";
    case SDL_GAMEPAD_BUTTON_LABEL_Y:
      return "Y";
    case SDL_GAMEPAD_BUTTON_LABEL_CROSS:
      return "Cross";
    case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE:
      return "Circle";
    case SDL_GAMEPAD_BUTTON_LABEL_SQUARE:
      return "Square";
    case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE:
      return "Triangle";
    default:
      return GamepadControlName(control);
  }
}
}  // namespace

std::string_view InputSystem::ButtonLabel(GamepadControl control) const {
  return m_pad_ ? PadLabel(m_pad_, control) : GamepadControlName(control);
}

std::string_view InputSystem::Prompt(Action action) const {
  const auto index = static_cast<usize>(action);
  if (UsingGamepad()) {
    const auto& controls = m_bindings_.gamepad.at(index);
    return controls.empty() ? "-" : ButtonLabel(controls.front());
  }
  const auto& keys = m_bindings_.keys.at(index);
  if (keys.empty()) return "-";
  const auto name = KeyName(keys.front());
  if (name == "Return") return "Enter";
  if (name == "Backspace") return "Bksp";
  if (name == "LeftShift") return "Shift";
  if (name == "LeftCtrl") return "Ctrl";
  if (name == "RightShift") return "RShift";
  if (name == "RightCtrl") return "RCtrl";
  return name;
}

void InputSystem::EnableDevicePrompts(bool enabled) {
  if (enabled) {
    promptSource = this;
  } else if (promptSource == this) {
    promptSource = nullptr;
  }
}

bool DevicePromptsEnabled() noexcept { return promptSource != nullptr; }

std::string_view PromptName(Action action) {
  return promptSource ? promptSource->Prompt(action) : ActionName(action);
}

std::string CompactPrompt(Action action) {
  const auto name = PromptName(action);
  constexpr std::pair<std::string_view, std::string_view> kShort[]{
      {"Shift", "SH"},        {"Ctrl", "CT"},           {"Tab", "TB"},
      {"Cross", "X"},         {"Square", "SQ"},         {"Triangle", "TR"},
      {"Circle", "O"},        {"Right", "RG"},          {"Left", "LF"},
      {"Down", "DN"},         {"Bksp", "BK"},           {"PageUp", "PU"},
      {"PageDown", "PD"},     {"RCtrl", "RC"},          {"RShift", "RS"},
      {"LeftAlt", "LA"},      {"RightAlt", "RA"},       {"LeftBracket", "LB"},
      {"RightBracket", "RB"}, {"Backslash", "BS"},      {"KeypadPlus", "KP"},
      {"KeypadPeriod", "KT"}, {"KeypadMultiply", "KX"}, {"KeypadMinus", "KM"},
      {"KeypadDivide", "KD"}, {"KeypadEnter", "KE"}};
  for (const auto& [full, short_name] : kShort) {
    if (name == full) return std::string(short_name);
  }
  constexpr std::string_view kKeypad = "Keypad";
  if (name.starts_with(kKeypad)) {
    return "K" + std::string(name.substr(kKeypad.size()));
  }
  if (name.starts_with("F")) return std::string(name);
  std::string result(name.substr(0, 2));
  for (auto& c : result) {
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
  }
  return result;
}

void InputSystem::UpdateActuators() {
  if (!m_pad_) return;
  const Rumble levels = m_devices_ ? m_rumble_request_ : kStillMotors;
  const bool changed = levels != m_rumble_;
  const bool active = levels != kStillMotors;
  const u64 now = SDL_GetTicks();
  if ((!changed && (!active || now - m_rumble_updated_ < kRumbleRefreshMs)) ||
      (m_rumble_error_ && now - m_rumble_updated_ < kRumbleRefreshMs)) {
    return;
  }
  m_rumble_updated_ = now;
  if (!SDL_RumbleGamepad(m_pad_, levels.low_frequency, levels.high_frequency,
                         active ? kRumbleDurationMs : 0)) {
    if (!m_rumble_error_) {
      VS::Core::LogWarn("input", "gamepad rumble on {}: {}", GamepadName(),
                        SDL_GetError());
    }
    m_rumble_error_ = true;
    return;
  }
  m_rumble_ = levels;
  m_rumble_error_ = false;
}

std::string InputSystem::GamepadName() const {
  const char* name = m_pad_ ? SDL_GetGamepadName(m_pad_) : nullptr;
  return name ? name : "none";
}

u32 InputSystem::SampleKeyboard() const {
  int count = 0;
  const bool* keys = SDL_GetKeyboardState(&count);
  if (!keys || count <= 0) {
    return 0;
  }
  return ResolveKeyboard(m_bindings_,
                         std::span<const bool>(keys, static_cast<usize>(count)))
      .PadWord();
}

u32 InputSystem::SampleGamepad(Sticks& sticks) const {
  if (!m_pad_) {
    return 0;
  }
  const auto snapshot = ReadGamepad(m_pad_);
  const auto sample = [this](SDL_GamepadAxis x, SDL_GamepadAxis y) {
    return StickBytes(SDL_GetGamepadAxis(m_pad_, x),
                      SDL_GetGamepadAxis(m_pad_, y), m_dead_zone_);
  };
  const auto left = sample(SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY);
  const auto right = sample(SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY);
  sticks = {left.first, left.second, right.first, right.second};
  return ResolveGamepad(m_bindings_, snapshot).PadWord();
}

void InputSystem::Suspend() {
  m_suspended_ = true;
  SetMouseContext(MouseContext::kOff);
  ResetEdges();
  m_rumble_request_ = {};
  UpdateActuators();
}

u32 InputSystem::SampleDevices(Sticks& sticks, u32* pad_buttons) const {
  if (!m_devices_ || ShouldPause()) return 0;
  u32 raw = SampleGamepad(sticks);
  if (pad_buttons) *pad_buttons = raw;
  if (m_focused_) raw |= SampleKeyboard();
  if (m_pad_) {
    // Original analog-mode behaviour: left stick acts as the d-pad.
    if (sticks.lx < kDpadLowThreshold) raw |= Left;
    if (sticks.lx >= kDpadHighThreshold) raw |= Right;
    if (sticks.ly < kDpadLowThreshold) raw |= Up;
    if (sticks.ly >= kDpadHighThreshold) raw |= Down;
  }
  return raw;
}

void InputSystem::Resume() {
  m_suspended_ = false;
  BlockHeld();
}

const PadState& InputSystem::Update(u32 tick_speed) {
  return UpdateThrough(std::numeric_limits<u64>::max(), tick_speed);
}

const PadState& InputSystem::UpdateThrough(u64 field_end_ns, u32 tick_speed) {
  if (m_notice_ticks_ != 0) --m_notice_ticks_;
  UpdateActuators();
  Sticks sticks;
  u32 pad_buttons = 0;
  u32 raw = SampleDevices(sticks, &pad_buttons);
  const auto presses = m_edges_->TakeThrough(field_end_ns, raw);
  m_state_.analog = m_pad_ != nullptr && m_devices_;
  m_block_left_ = m_block_left_ && Deflected(sticks.lx, sticks.ly);
  m_block_right_ = m_block_right_ && Deflected(sticks.rx, sticks.ry);
  if (m_block_left_) sticks.lx = sticks.ly = Sticks::kCenter;
  if (m_block_right_) sticks.rx = sticks.ry = Sticks::kCenter;
  m_state_.sticks = sticks;
  m_suppressed_ &= raw;
  m_pad_directions_ = ((pad_buttons & ~m_suppressed_) | m_injected_) &
                      (Up | Down | Left | Right);
  Step((raw & ~m_suppressed_) | m_injected_, tick_speed);
  m_state_.mouse =
      std::exchange(m_mouse_, MouseInput{.context = m_mouse_.context});
  m_state_.mouse.orbit =
      m_state_.mouse.context == MouseContext::kField && m_right_;
  m_state_.mouse.move = m_state_.mouse.orbit && m_left_;
  m_state_.ability_presses = presses & ~m_suppressed_;
  m_state_.reset_presses = std::exchange(m_edges_->reset, false);
  return m_state_;
}

// Public input API: a held-button mask and logical tick increment.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void InputSystem::Step(u32 raw, u32 tick_speed) {
  m_state_.ability_presses = 0;
  m_state_.reset_presses = false;
  const u32 previous = m_state_.held;
  m_state_.held = raw;
  m_state_.pressed = ~previous & raw;
  m_state_.released = previous & ~raw;
  m_state_.repeat = m_state_.pressed;
  for (usize index = 0; index < m_held_ticks_.size(); ++index) {
    if (raw & (1u << index)) {
      m_held_ticks_[index] += tick_speed;
      if (m_held_ticks_[index] >= kRepeatDelay &&
          ((m_held_ticks_[index] - kRepeatDelay) % kRepeatPeriod) == 0) {
        m_state_.repeat |= 1u << index;
      }
    } else {
      m_held_ticks_[index] = 0;
    }
  }
}

}  // namespace VS::Input
