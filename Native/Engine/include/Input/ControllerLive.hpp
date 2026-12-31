#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstddef>
#include <cstdint>
#include <span>

#include "Input/Actions.hpp"
#include "Input/Controller.hpp"
#include "Input/Pad.hpp"
#include "Input/Settings.hpp"

// Owns sampled controller state, player settings, pad links and vibration.
// The host submits physical samples each logical tick through SubmitLivePad.
// Invalid ports, motors and patterns are refused, reported and leave state
// unchanged. The retained port-ID entry points accept 0x00 and 0x10.
namespace VS::Input {
// The desktop loop's report for a port, before the game's tick reads it.
// `connected` false reports an empty port.
void SubmitLivePad(ControllerPort port, const PadState& pad, bool connected);
// What PadInitDirect did: forgets the motor links and reports both ports empty
// until the next submission, so the configuration that follows sees no pad.
void ResetLivePadLinks();
// The motor levels the game's commands give a port's pad: none unless it is a
// connected analog pad whose motors the game registered and aligned, and
// vibration is on in the settings.
[[nodiscard]] Rumble LiveRumble(ControllerPort port);

// Player 1's actions from the last controller update (UpdateLiveControllers).
[[nodiscard]] ActionState LiveActions() noexcept;
// Both players' buttons from the last controller update, in the pad word's
// layout: held, previous, pressed, released, auto-repeat and held ticks.
[[nodiscard]] ButtonState LiveButtons() noexcept;
// The mapped buttons before the original analog poll adds synthetic R3.
[[nodiscard]] std::uint32_t LivePadButtons() noexcept;
[[nodiscard]] MouseInput LiveMouse() noexcept;
// Includes short physical taps since the previous controller poll without
// extending the held state or injecting presses into other game modes.
[[nodiscard]] std::uint32_t LiveAbilityPresses() noexcept;
// Both sticks from the last controller update, named by physical side.
[[nodiscard]] StickPositions LiveSticks() noexcept;
// Includes the actuator-handshake latch; physical absence centers the sticks
// but does not itself invalidate that latch.
[[nodiscard]] ControllerPorts LivePorts() noexcept;
// Sampled state for lifecycle resets and snapshot restoration; physical
// input is submitted separately through SubmitLivePad.
[[nodiscard]] ControllerState& LiveControllerState() noexcept;
[[nodiscard]] Settings& LiveSettings() noexcept;

// The sound output and vibration in the settings record. A byte other than 0
// or 1 is read as the devices applied it (Settings.hpp) and reported once.
[[nodiscard]] DeviceSettings LiveDeviceSettings();
// Writes both bytes as 0 or 1; the caller applies the sound output.
void SetLiveDeviceSettings(DeviceSettings device);

[[nodiscard]] VibrationState& LiveVibrationState() noexcept;
// Requests refused since start-up.
[[nodiscard]] std::uint64_t RefusedLiveControllerRequestCount() noexcept;

void InvalidateLiveControllerConnections();
void UnlockLiveAnalogModeSwitch();
void ConfigureLiveControllerActuators(int port_id);
int ReadLiveControllerPort(int port_id);
void UpdateLiveControllerConnection(int port_id);
void SetLiveMotorCommand(int port_index, int motor, std::uint8_t command);
// The caller retains these bytes until the slot is cleared or replaced,
// including while a pattern is paused. Both streams must end inside the span.
int StartLiveVibrationPattern(std::span<const std::byte> pattern,
                              std::uint32_t request, int owner);
// Copies the validated streams before replacing a slot. The native slot owns
// the copy through pauses and state snapshots; refusal leaves it unchanged.
int StartLiveOwnedVibrationPattern(std::span<const std::byte> pattern,
                                   std::uint32_t request, int owner);
// The typed form: copies the steps, which the slot owns as above.
int StartLiveOwnedVibrationSteps(const VibrationSteps& pattern,
                                 std::uint32_t request, int owner);
// Compatibility import: `pattern` is trusted through both stream terminators.
// New callers with a known source extent must use the bounded overload.
int StartLiveVibrationPattern(const char* pattern, std::uint32_t request,
                              int owner);
int StopLiveVibrationPatterns(std::uint32_t selector, int owner);
void ResetLiveVibrationPatterns();
void UpdateLiveVibrationPatterns();
void PlayLiveVibrationPreset(int index);
// Returns 1, as the original did. A soft reset does not return.
int UpdateLiveControllers();
}  // namespace VS::Input
