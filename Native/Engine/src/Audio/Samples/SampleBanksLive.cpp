// Hand-maintained (tools/port/owned.csv).
// Live binding for SampleBanks.hpp: the music and sound-effect bank ids
// (D_80036770, D_800377E0), the active music's flags, the mixer's music bank
// bit, the instrument table (g_InstrumentInfo) and func_800135D8.
#include "Audio/SampleBanksLive.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>

#include "Audio/Cutscene/Stream.hpp"
#include "Audio/Driver/SoundDriver.hpp"
#include "Audio/Mixer/VoiceMixer.hpp"
#include "Audio/SampleBanks.hpp"
#include "Audio/Samples/SampleBanks.hpp"
#include "Audio/Seq/Channel.hpp"
#include "Audio/SeqRecordsLive.hpp"
#include "Audio/VoiceOutput.hpp"
#include "Audio/VoiceOutputLive.hpp"

namespace VS::Audio::Samples {
namespace {
static_assert(sizeof(VS::Audio::Instrument) == kInstrumentRecordBytes);
static_assert(std::size(VS::Audio::Samples::instruments) ==
              kInstrumentSlotCount);
static_assert(std::size(VS::Audio::Samples::soundEffectBankIds) ==
              kSoundEffectBankSlots);
static_assert(std::size(VS::Audio::Samples::bankChunkHeader) ==
              kChunkHeaderWords);

// The mixer's music bank bit (VS::Audio::DriverFlags.mixBehavior).
constexpr std::uint32_t kMusicBankSelected = 0x10000;

const char* RefusalReason(BankRefusal refusal) {
  switch (refusal) {
    case BankRefusal::kHeaderTruncated:
      return "the bank is shorter than its header";
  }
  return "refused";
}

class LiveBankLoads final : public BankLoadHost {
 public:
  explicit LiveBankLoads(const char* operation) : operation_(operation) {}

  MusicBankState MusicBanks() override {
    MusicBankState state{
        .music_bank_selected = (VS::Audio::Driver::controlLatches.mix_behavior &
                                kMusicBankSelected) != 0,
        .bank_id = VS::Audio::Samples::musicSampleBankIds.bank_id,
        .alternate_bank_id =
            VS::Audio::Samples::musicSampleBankIds.alternate_bank_id};
    if (const VS::Audio::MusicConfig* active =
            VS::Audio::Seq::activeMusicConfig) {
      state.active_channels = active->active_channels;
      state.music_flags = active->status_flags;
    } else {
      Seq::ReportRefusal(operation_, "no music is active");
    }
    return state;
  }

  void StoreMusicBanks(const MusicBankState& state) override {
    if (VS::Audio::MusicConfig* active = VS::Audio::Seq::activeMusicConfig) {
      active->status_flags = state.music_flags;
    }
    if (state.music_bank_selected) {
      VS::Audio::Driver::controlLatches.mix_behavior |= kMusicBankSelected;
    } else {
      VS::Audio::Driver::controlLatches.mix_behavior &= ~kMusicBankSelected;
    }
    VS::Audio::Samples::musicSampleBankIds.bank_id = state.bank_id;
    VS::Audio::Samples::musicSampleBankIds.alternate_bank_id =
        state.alternate_bank_id;
  }

  SoundEffectBankIds SoundEffectBanks() override {
    SoundEffectBankIds ids{};
    std::ranges::copy(VS::Audio::Samples::soundEffectBankIds, ids.begin());
    return ids;
  }

  void StoreSoundEffectBanks(const SoundEffectBankIds& ids) override {
    std::ranges::copy(ids, std::begin(VS::Audio::Samples::soundEffectBankIds));
  }

  void UploadBank(std::span<const std::byte> bank, bool wait,
                  const BankDestination& destination) override {
    UploadLiveBank(bank.data(), wait ? 1 : 0, destination.first_instrument,
                   static_cast<int>(destination.sample_address));
  }

  std::int32_t TransferStatus() override {
    return VS::Audio::Cutscene::legacySpuTransferBusy;
  }

  void Refuse(BankRefusal refusal) override {
    Seq::ReportRefusal(operation_, RefusalReason(refusal));
  }

 private:
  const char* operation_;
};

// The header words of the bank `bank` points at, as func_800135D8 trusts
// them; empty for a null bank.
std::span<const std::byte> HeaderBytes(const void* bank) {
  if (bank == nullptr) return {};
  return {static_cast<const std::byte*>(bank), kBankHeaderBytes};
}

ChannelInstrument LoadChannelInstrument(const VS::Audio::SeqChannel& channel) {
  return {.instrument_index = channel.instrument_index,
          .sample_start = channel.voice.sample_start,
          .loop_start = channel.voice.loop_start};
}

void StoreChannelInstrument(VS::Audio::SeqChannel& channel,
                            const ChannelInstrument& instrument) {
  channel.instrument_index = instrument.instrument_index;
  channel.voice.sample_start = instrument.sample_start;
  channel.voice.loop_start = instrument.loop_start;
}
}  // namespace

// decomp: SLUS_010.40 Sound_LoadAkaoBankBlocking (src/SLUS_010.40/25AC.c:720;
// was func_80012BB8)
void LiveLoadBank(void* bank, int wait) {
  LiveBankLoads host("LoadBank");
  LoadBank(host, HeaderBytes(bank), wait != 0);
}

// decomp: SLUS_010.40 IsSpuTransferring (src/SLUS_010.40/25AC.c:726; was
// vs_sound_spuTransferring)
int LiveTransferStatus() {
  LiveBankLoads host("TransferStatus");
  return TransferStatus(host);
}

// decomp: SLUS_010.40 Sound_ResetMusicBankIds (src/SLUS_010.40/25AC.c:808; was
// func_80012EBC)
int LiveClearMusicBankIds() {
  LiveBankLoads host("ClearMusicBankIds");
  ClearMusicBankIds(host);
  return 0;
}

// decomp: SLUS_010.40 Sound_LoadMusicBank (src/SLUS_010.40/25AC.c:897; was
// func_80013188)
int LiveLoadMusicBank(void* bank, int wait) {
  LiveBankLoads host("LoadMusicBank");
  return LoadMusicBank(host, HeaderBytes(bank), wait != 0) ? 1 : 0;
}

// decomp: SLUS_010.40 Sound_LoadSfxBank (src/SLUS_010.40/25AC.c:906; was
// func_800131DC)
int LiveLoadSoundEffectBank(void* bank, int slot, int wait) {
  LiveBankLoads host("LoadSoundEffectBank");
  LoadSoundEffectBank(host, HeaderBytes(bank), slot, wait != 0);
  return 0;
}

// decomp: SLUS_010.40 Sound_IsNotAkaoFile (src/SLUS_010.40/25AC.c:987)
int LiveSequenceMagicDifference(const void* data) {
  if (data == nullptr) {
    Seq::ReportRefusal("SequenceMagicDifference", "the sequence is null");
    return -1;
  }
  return SequenceMagicDifference(
             {static_cast<const std::byte*>(data), sizeof(std::uint32_t)})
      .value_or(-1);
}

// decomp: SLUS_010.40 Sound_MapInstrumentToAltSampleBank
// (src/SLUS_010.40/25AC.c:2421)
std::uint16_t LiveMapInstrumentToAlternateBank(unsigned music_flags,
                                               VS::Audio::SeqChannel* channel) {
  if (channel == nullptr) return 0;
  ChannelInstrument instrument = LoadChannelInstrument(*channel);
  const std::uint16_t index =
      MapInstrumentToAlternateBank(music_flags, instrument);
  StoreChannelInstrument(*channel, instrument);
  return index;
}

// decomp: SLUS_010.40 Sound_MapInstrumentToBaseSampleBank
// (src/SLUS_010.40/25AC.c:2434)
std::uint16_t LiveMapInstrumentToBaseBank(unsigned music_flags,
                                          VS::Audio::SeqChannel* channel) {
  if (channel == nullptr) return 0;
  ChannelInstrument instrument = LoadChannelInstrument(*channel);
  const std::uint16_t index = MapInstrumentToBaseBank(music_flags, instrument);
  StoreChannelInstrument(*channel, instrument);
  return index;
}

// decomp: SLUS_010.40 func_80016DA8 (src/SLUS_010.40/25AC.c:3119)
int LiveSoundEffectBankSlot(int selector) {
  LiveBankLoads host("SoundEffectBankSlot");
  return SoundEffectBankSlot(host, selector);
}
}  // namespace VS::Audio::Samples
