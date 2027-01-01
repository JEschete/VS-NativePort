#pragma once

#include <array>
#include <expected>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "Core/Types.hpp"
#include "Input/Actions.hpp"
#include "Input/Bindings.hpp"

union SDL_Event;
struct SDL_Gamepad;

namespace VS::Input {

struct Sticks {
  static constexpr u8 kCenter = 128;
  u8 lx = kCenter, ly = kCenter, rx = kCenter,
     ry = kCenter;  // 0..255, 128 = centre (original convention)
};

enum class MouseContext { kOff, kMenu, kField, kLook };

struct MouseInput {
  MouseContext context = MouseContext::kOff;
  int turn = 0;
  int yaw = 0;
  int pitch = 0;
  int zoom = 0;
  bool move = false;
  bool orbit = false;
  u32 navigation = 0;
};

struct PadState {
  u32 held = 0;      // vs_main_buttonsState
  u32 pressed = 0;   // vs_main_buttonsPressed
  u32 released = 0;  // vs_main_buttonsReleased
  u32 repeat = 0;    // vs_main_buttonRepeat: pressed, then auto-repeat after 20
                     // ticks every 4
  Sticks sticks;
  bool analog = false;
  u32 ability_presses = 0;
  bool reset_presses = false;
  MouseInput mouse{};
};

// Gamepad motor levels: the large (low-frequency) and small (high-frequency)
// motors, 0 = off.
struct Rumble {
  u16 low_frequency = 0;
  u16 high_frequency = 0;

  friend bool operator==(const Rumble&, const Rumble&) = default;
};

std::string DescribeButtons(u32 mask);
// "Cross" or "Up+Cross" (names as DescribeButtons writes them) -> mask; unknown
// names are ignored.
u32 ParseButtons(std::string_view names);

// Gathers keyboard + first gamepad each logical tick and derives edge/repeat
// state. Adopts another connected gamepad when the active one disconnects.
class InputSystem {
 public:
  InputSystem();
  ~InputSystem();
  InputSystem(const InputSystem&) = delete;
  InputSystem& operator=(const InputSystem&) = delete;

  void HandleEvent(const SDL_Event& ev);
  void Suspend();
  void Resume();
  [[nodiscard]] std::expected<void, std::string> AllowBackgroundPad(
      bool enabled);
  void SetFocused(bool focused);
  void SetMouseContext(MouseContext context);
  [[nodiscard]] bool WantsRelativeMouse() const;
  [[nodiscard]] bool ShouldPause() const;
  // Samples devices and advances one game tick. `tickSpeed` mirrors
  // vs_gametime_tickspeed.
  const PadState& Update(u32 tick_speed = 1);
  const PadState& UpdateThrough(u64 field_end_ns, u32 tick_speed = 1);
  const PadState& State() const { return m_state_; }
  // Mapped digital directions before keyboard and stick movement are mixed in.
  u32 PadDirections() const { return m_pad_directions_; }
  bool HasGamepad() const { return m_pad_ != nullptr; }
  bool UsingGamepad() const { return m_using_pad_ && HasGamepad(); }
  [[nodiscard]] std::string_view ButtonLabel(GamepadControl control) const;
  std::string GamepadName() const;
  void EnableControllerNotices(bool enabled);
  [[nodiscard]] std::string_view ControllerNotice() const;
  void EnableDevicePrompts(bool enabled);
  [[nodiscard]] std::string_view Prompt(Action action) const;

  // Pure edge/repeat derivation (unit tested); `raw` is the sampled held mask.
  void Step(u32 raw, u32 tick_speed);

  // Buttons held in addition to the devices from the next Update on (scripted
  // input for tests and captures).
  void Inject(u32 mask) { m_injected_ = mask; }
  // Ignore keyboard and gamepad (scripted runs that must not be disturbed by a
  // person at the machine).
  void SetDevicesEnabled(bool enabled);
  // The motor levels the next Update drives the gamepad at; ignored while the
  // devices are disabled.
  void RequestRumble(Rumble rumble) { m_rumble_request_ = rumble; }
  // The keys and gamepad controls the devices are read through from the next
  // Update on (DefaultBindings until a host sets others).
  void SetBindings(Bindings bindings);
  [[nodiscard]] std::expected<void, std::string> SetStickDeadZone(u32 percent);
  const Bindings& CurrentBindings() const { return m_bindings_; }

 private:
  struct PhysicalEdges;
  void ResetEdges();
  void BlockHeld();
  void HandleMouse(const SDL_Event& event);
  void TrackDevice(const SDL_Event& event);
  bool m_using_pad_ = false;
  MouseInput m_mouse_;
  bool m_left_ = false;
  bool m_right_ = false;
  void Notify(std::string_view message);
  bool m_notices_ = false;
  bool m_seen_pad_ = false;
  u32 m_notice_ticks_ = 0;
  std::string_view m_notice_{};
  bool OpenGamepad(u32 instance_id);
  void UpdateActuators();
  void CloseGamepad();
  u32 SampleKeyboard() const;
  u32 SampleGamepad(Sticks& sticks) const;
  u32 SampleDevices(Sticks& sticks, u32* pad_buttons = nullptr) const;

  SDL_Gamepad* m_pad_ = nullptr;
  std::unique_ptr<PhysicalEdges> m_edges_;
  bool m_suspended_ = false;
  bool m_focused_ = true;
  bool m_background_pad_ = false;
  std::optional<std::string> m_previous_hint_;
  Bindings m_bindings_ = DefaultBindings();
  PadState m_state_;
  std::array<u32, std::numeric_limits<u32>::digits> m_held_ticks_{};
  u32 m_injected_ = 0;
  u32 m_pad_directions_ = 0;
  u32 m_suppressed_ = 0;
  bool m_block_left_ = false;
  bool m_block_right_ = false;
  u32 m_dead_zone_ = 0;
  bool m_devices_ = true;
  Rumble m_rumble_request_;
  Rumble m_rumble_;
  u64 m_rumble_updated_ = 0;
  bool m_rumble_error_ = false;
};

[[nodiscard]] bool DevicePromptsEnabled() noexcept;
[[nodiscard]] std::string_view PromptName(Action action);
[[nodiscard]] std::string CompactPrompt(Action action);
}  // namespace VS::Input
