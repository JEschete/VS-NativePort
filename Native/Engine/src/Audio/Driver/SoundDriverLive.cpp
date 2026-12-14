// Hand-maintained (tools/port/owned.csv).
// Live binding for SoundDriver.hpp: the tick timer and its event, and the
// voice output reset.
#include "Audio/SoundDriverLive.hpp"

#include <cstdint>

#include "Audio/Driver/SoundDriver.hpp"
#include "Audio/PlaybackResetLive.hpp"
#include "Audio/SeqRecordsLive.hpp"
#include "Audio/SeqSequencerLive.hpp"
#include "Audio/SoundDriver.hpp"
#include "Audio/TickTimer.hpp"
#include "Audio/VoiceOutputLive.hpp"

namespace VS::Audio::Driver {
namespace {
static_assert(tick_timer::kNoEvent == kNoTickEvent);
static_assert(sizeof(VS::Audio::Driver::legacySpuEvent) ==
              sizeof(std::int32_t));

const char* RefusalReason(DriverRefusal refusal) {
  switch (refusal) {
    case DriverRefusal::kTickTimerUnavailable:
      return "the tick timer refused every attempt";
    case DriverRefusal::kTickEventUnavailable:
      return "the tick timer event refused every attempt";
  }
  return "refused";
}

class LiveSoundDriver final : public SoundDriverHost {
 public:
  explicit LiveSoundDriver(const char* operation) : operation_(operation) {}

  void ResetPlayback() override { ResetLivePlaybackState(); }

  bool SetTickTimer(std::uint16_t target) override {
    tick_timer::Configure(target);
    return true;
  }

  bool StartTickTimer() override {
    tick_timer::Start();
    return true;
  }

  bool StopTickTimer() override {
    tick_timer::Stop();
    return true;
  }

  std::int32_t OpenTickEvent() override {
    return tick_timer::OpenEvent(&Seq::LiveTickPlayback);
  }

  std::int32_t TickEvent() override {
    return VS::Audio::Driver::legacySpuEvent;
  }

  void SetTickEvent(std::int32_t event) override {
    VS::Audio::Driver::legacySpuEvent = event;
  }

  bool EnableTickEvent(std::int32_t event) override {
    return tick_timer::EnableEvent(event);
  }

  bool DisableTickEvent(std::int32_t event) override {
    return tick_timer::DisableEvent(event);
  }

  bool CloseTickEvent(std::int32_t event) override {
    return tick_timer::CloseEvent(event);
  }

  void ResetOutput() override { VS::Audio::Driver::ResetVoiceOutput(); }

  void Refuse(DriverRefusal refusal) override {
    Seq::ReportRefusal(operation_, RefusalReason(refusal));
  }

 private:
  const char* operation_;
};
}  // namespace

// decomp: SLUS_010.40 Sound_Start (src/SLUS_010.40/25AC.c:1180; was StartSound)
void LiveStart() {
  LiveSoundDriver host("StartSound");
  Start(host);
}

// decomp: SLUS_010.40 Sound_Stop (src/SLUS_010.40/25AC.c:1205; was StopSound)
void LiveStop() {
  LiveSoundDriver host("StopSound");
  Stop(host);
}
}  // namespace VS::Audio::Driver
