#pragma once
// Hand-maintained (tools/port/owned.csv).

#include <cstdint>
#include <optional>

// The cutscene stream's voice pair search (Sound_Cutscene_FindFreeVoicePair,
// SLUS_010.40/25AC.c:6394). The stream itself plays through the voice output
// (StreamControl.hpp); no SPU buffer or transfer is involved.
namespace VS::Audio::Cutscene {
class StreamBufferHost {
 public:
  StreamBufferHost() = default;
  StreamBufferHost(const StreamBufferHost&) = delete;
  StreamBufferHost& operator=(const StreamBufferHost&) = delete;
  StreamBufferHost(StreamBufferHost&&) = delete;
  StreamBufferHost& operator=(StreamBufferHost&&) = delete;
  virtual ~StreamBufferHost() = default;

  // The voices the sequencer keeps (playing or paused effects).
  virtual std::uint32_t BusyVoices() = 0;
  // Releases the lowest priority effect voice (Sound_EvictSfxVoice).
  virtual void ReleaseLowestEffectVoice() = 0;
};

// The highest free voice pair from voices 12-13 up to 22-23, releasing
// effect voices until one frees or none is left to release; nullopt then.
std::optional<std::int32_t> FindFreeVoicePair(StreamBufferHost& host);
}  // namespace VS::Audio::Cutscene
