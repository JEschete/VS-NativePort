#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>

// The sound driver's tick timer start and stop (StartSound and StopSound,
// SLUS_010.40/25AC.c:1180-1230). The SDK timer and event calls and the voice
// output reset go through SoundDriverHost.
namespace VS::Audio::Driver {
// Root counter 2 counts to this target between driver ticks (StartSound).
inline constexpr std::uint16_t kTickTimerTarget = 0x44E8;
// OpenEvent's failure result.
inline constexpr std::int32_t kNoTickEvent = -1;
// The original retries each SDK call until it succeeds; the port gives up
// after these many attempts and refuses instead of hanging.
inline constexpr std::uint32_t kSdkRetryLimit = 1024;

enum class DriverRefusal : std::uint8_t {
  kTickTimerUnavailable,
  kTickEventUnavailable,
};

class SoundDriverHost {
 public:
  virtual ~SoundDriverHost() = default;

  // The tick timer (root counter 2 in the original, Audio/TickTimer.hpp) and
  // its event. Each call reports whether it was accepted; OpenTickEvent
  // returns the event or kNoTickEvent.
  virtual void ResetPlayback() = 0;
  virtual bool SetTickTimer(std::uint16_t target) = 0;
  virtual bool StartTickTimer() = 0;
  virtual bool StopTickTimer() = 0;
  virtual std::int32_t OpenTickEvent() = 0;
  virtual std::int32_t TickEvent() = 0;
  virtual void SetTickEvent(std::int32_t event) = 0;
  virtual bool EnableTickEvent(std::int32_t event) = 0;
  virtual bool DisableTickEvent(std::int32_t event) = 0;
  virtual bool CloseTickEvent(std::int32_t event) = 0;
  virtual void ResetOutput() = 0;

  virtual void Refuse(DriverRefusal refusal) = 0;
};

// Returns whether every SDK call succeeded within kSdkRetryLimit attempts;
// a refused call ends the sequence.
bool Start(SoundDriverHost& host);
bool Stop(SoundDriverHost& host);
}  // namespace VS::Audio::Driver
