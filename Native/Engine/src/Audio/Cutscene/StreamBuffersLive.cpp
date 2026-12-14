// Hand-maintained (tools/port/owned.csv).
// Live binding for StreamBuffers.hpp: the sequencer's voice scheduler and the
// sound effect voices.
#include "Audio/StreamBuffersLive.hpp"

#include <cstdint>

#include "Audio/Mixer/VoiceMixer.hpp"
#include "Audio/SoundEffectProgramsLive.hpp"
#include "Audio/StreamBuffers.hpp"

namespace VS::Audio::Cutscene {
namespace {
// Sound_EvictSfxVoice: releases the lowest priority effect voice.
constexpr int kLowestPriorityEffect = 0x40000000;

class LiveStreamBuffers final : public StreamBufferHost {
 public:
  std::uint32_t BusyVoices() override {
    const VS::Audio::VoiceScheduler& scheduler =
        VS::Audio::Mixer::voiceScheduler;
    return scheduler.active_voices | scheduler.paused_effect_voices;
  }

  void ReleaseLowestEffectVoice() override {
    SoundEffects::LiveReleaseMatchingVoices(0, kLowestPriorityEffect);
  }
};
}  // namespace

// decomp: SLUS_010.40 Sound_Cutscene_FindFreeVoicePair
// (src/SLUS_010.40/25AC.c:6394)
int LiveFindFreeVoicePair() {
  LiveStreamBuffers host;
  return FindFreeVoicePair(host).value_or(-1);
}
}  // namespace VS::Audio::Cutscene
