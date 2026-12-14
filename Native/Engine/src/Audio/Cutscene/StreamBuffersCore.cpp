// Hand-maintained (tools/port/owned.csv).
// Typed cutscene stream voice pair search (StreamBuffers.hpp).
#include <cstdint>
#include <optional>

#include "Audio/StreamBuffers.hpp"

namespace VS::Audio::Cutscene {
namespace {
// Sound_Cutscene_FindFreeVoicePair walks the pairs down from voices 22-23
// (mask bits 22 and 23) to voices 12-13, as a step from 12 to 2 plus 10.
constexpr std::uint32_t kHighestPairBits = 0x00C00000;
constexpr std::int32_t kHighestPairStep = 12;
constexpr std::int32_t kPairStepVoice = 10;
constexpr std::int32_t kPairStep = 2;
constexpr unsigned kPairShift = 2;
}  // namespace

// decomp: SLUS_010.40 Sound_Cutscene_FindFreeVoicePair
// (src/SLUS_010.40/25AC.c:6394)
std::optional<std::int32_t> FindFreeVoicePair(StreamBufferHost& host) {
  std::uint32_t busy = 0;
  do {
    std::uint32_t bits = kHighestPairBits;
    std::int32_t step = kHighestPairStep;
    busy = host.BusyVoices();
    while (step != 0 && (busy & bits) != 0) {
      step -= kPairStep;
      bits >>= kPairShift;
    }
    if (step != 0) return step + kPairStepVoice;
    host.ReleaseLowestEffectVoice();
  } while (busy != host.BusyVoices());
  return std::nullopt;
}
}  // namespace VS::Audio::Cutscene
