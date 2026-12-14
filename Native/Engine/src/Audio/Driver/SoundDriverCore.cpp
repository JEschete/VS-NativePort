// Hand-maintained (tools/port/owned.csv).
#include <cstdint>

#include "Audio/SoundDriver.hpp"

namespace VS::Audio::Driver {
namespace {
// The original's `while (call() == 0) ;`, bounded.
template <typename Call>
bool Retry(SoundDriverHost& host, DriverRefusal refusal, Call call) {
  for (std::uint32_t attempt = 0; attempt < kSdkRetryLimit; ++attempt) {
    if (call()) return true;
  }
  host.Refuse(refusal);
  return false;
}
}  // namespace
// decomp: SLUS_010.40 Sound_Start (src/SLUS_010.40/25AC.c:1180; was StartSound)
bool Start(SoundDriverHost& host) {
  host.ResetPlayback();
  if (!Retry(host, DriverRefusal::kTickTimerUnavailable,
             [&host] { return host.SetTickTimer(kTickTimerTarget); }) ||
      !Retry(host, DriverRefusal::kTickTimerUnavailable,
             [&host] { return host.StartTickTimer(); })) {
    return false;
  }
  const bool opened =
      Retry(host, DriverRefusal::kTickEventUnavailable, [&host] {
        const std::int32_t event = host.OpenTickEvent();
        host.SetTickEvent(event);
        return event != kNoTickEvent;
      });
  return opened && Retry(host, DriverRefusal::kTickEventUnavailable, [&host] {
           return host.EnableTickEvent(host.TickEvent());
         });
}

// decomp: SLUS_010.40 Sound_Stop (src/SLUS_010.40/25AC.c:1205; was StopSound)
bool Stop(SoundDriverHost& host) {
  const bool stopped =
      Retry(host, DriverRefusal::kTickTimerUnavailable,
            [&host] { return host.StopTickTimer(); }) &&
      Retry(host, DriverRefusal::kTickEventUnavailable,
            [&host] { return host.DisableTickEvent(host.TickEvent()); }) &&
      Retry(host, DriverRefusal::kTickEventUnavailable,
            [&host] { return host.CloseTickEvent(host.TickEvent()); });
  if (stopped) host.ResetOutput();
  return stopped;
}
}  // namespace VS::Audio::Driver
