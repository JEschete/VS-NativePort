#pragma once
// The sample banks' records: the music bank ids, each instrument's samples
// and envelope and the sound-effect bank ids.
#include <cstddef>
#include <cstdint>

#include "Audio/SampleBanks.hpp"
#include "Audio/VoiceOutput.hpp"

namespace VS::Audio {
// decomp: D_80036770_t (src/SLUS_010.40/25AC.c:22)
struct MusicSampleBankIds {
  std::int32_t bank_id;
  std::int32_t alternate_bank_id;
  std::int32_t reserved8;
  std::int32_t reservedc;
};

// decomp: FSoundInstrumentInfo (src/include/sound.h:257)
struct Instrument {
  /* 0x00 */ std::uint32_t sample_start;
  /* 0x04 */ std::uint32_t loop_start;
  /* 0x08 */ std::int16_t fine_tune;
  /* 0x0A */ std::int16_t root_note;
  /* 0x0C */ std::uint16_t adsr_lower;
  /* 0x0E */ std::uint16_t adsr_upper;
};

namespace layout {
inline constexpr std::size_t kMusicSampleBankIdsBytes = 0x10;
static_assert(sizeof(MusicSampleBankIds) == kMusicSampleBankIdsBytes);
static_assert(sizeof(Instrument) == Samples::kInstrumentRecordBytes);
}  // namespace layout
}  // namespace VS::Audio

namespace VS::Audio::Samples {
// decomp: D_80036770 (D_80036770@SLUS_010.40)
extern MusicSampleBankIds musicSampleBankIds;
// decomp: g_InstrumentInfo (g_InstrumentInfo@SLUS_010.40)
extern Instrument instruments[kInstrumentSlotCount];
// decomp: D_800377E0 (D_800377E0@SLUS_010.40)
extern std::int32_t soundEffectBankIds[kSoundEffectBankSlots];
}  // namespace VS::Audio::Samples
