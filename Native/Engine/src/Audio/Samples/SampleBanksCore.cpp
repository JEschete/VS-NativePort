// Hand-maintained (tools/port/owned.csv).
// Typed sample bank loaders (SampleBanks.hpp).
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>

#include "Audio/SampleBanks.hpp"

namespace VS::Audio::Samples {
namespace {
constexpr std::size_t kWordBytes = sizeof(std::uint32_t);
constexpr std::size_t kBankIdWord = 1;

std::uint32_t ReadWord(std::span<const std::byte> bytes, std::size_t word) {
  std::uint32_t value = 0;
  std::memcpy(&value, bytes.subspan(word * kWordBytes, kWordBytes).data(),
              sizeof(value));
  if constexpr (std::endian::native == std::endian::big) {
    value = std::byteswap(value);
  }
  return value;
}

InstrumentRecord Relocated(InstrumentRecord record,
                           std::uint32_t address_offset) {
  record.sample_start += address_offset;
  record.loop_start += address_offset;
  return record;
}

}  // namespace

std::optional<BankDeclaration> ReadBankDeclaration(
    std::span<const std::byte> header) {
  if (header.size() < kBankHeaderBytes) return std::nullopt;
  return BankDeclaration{
      .bank_id = static_cast<std::int32_t>(ReadWord(header, kBankIdWord)),
      .destination = {.first_instrument = static_cast<std::int32_t>(
                          ReadWord(header, kHeaderFirstInstrumentWord)),
                      .sample_address =
                          ReadWord(header, kHeaderSampleAddressWord)},
      .sample_bytes = ReadWord(header, kHeaderSampleBytesWord),
      .instrument_count = ReadWord(header, kHeaderInstrumentCountWord)};
}

// decomp: SLUS_010.40 Sound_LoadAkaoBankBlocking (src/SLUS_010.40/25AC.c:720;
// was func_80012BB8)
void LoadBank(BankLoadHost& host, std::span<const std::byte> bank, bool wait) {
  LoadDeclaredBank(host, bank, wait);
}

// decomp: SLUS_010.40 IsSpuTransferring (src/SLUS_010.40/25AC.c:726; was
// vs_sound_spuTransferring)
BankTransfer TransferStatus(BankLoadHost& host) {
  return host.TransferStatus();
}

// decomp: SLUS_010.40 func_80012C14 (src/SLUS_010.40/25AC.c:728)
MusicBankChoice ChooseMusicBankDestination(BankLoadHost& host,
                                           const BankDeclaration& bank) {
  MusicBankState state = host.MusicBanks();
  if (state.active_channels == 0) state.music_flags &= ~kMusicBankFlags;
  bool alternate = false;
  if (bank.instrument_count > kMusicBankInstrumentLimit ||
      bank.sample_bytes > kMusicBankSampleLimit) {
    state.music_bank_selected = false;
    state.alternate_bank_id = 0;
    state.bank_id = 0;
  } else if ((state.music_flags & kLoadIntoAlternateBank) != 0 ||
             ((state.music_flags & kPlaysFromAlternateBank) == 0 &&
              state.music_bank_selected)) {
    alternate = true;
    state.music_bank_selected = false;
  } else {
    state.music_bank_selected = true;
  }
  if (alternate) {
    state.alternate_bank_id = bank.bank_id;
    if (state.bank_id == bank.bank_id) state.bank_id = 0;
  } else {
    state.bank_id = bank.bank_id;
    if (state.alternate_bank_id == bank.bank_id) state.alternate_bank_id = 0;
  }
  host.StoreMusicBanks(state);
  return {.alternate = alternate,
          .destination = alternate ? kAlternateMusicBank : kMusicBank};
}

// decomp: SLUS_010.40 func_80012D9C (src/SLUS_010.40/25AC.c:769)
BankDestination ChooseSoundEffectBankDestination(BankLoadHost& host,
                                                 const BankDeclaration& bank,
                                                 std::int32_t slot) {
  SoundEffectBankIds ids = host.SoundEffectBanks();
  for (std::int32_t& id : ids) {
    if (id == bank.bank_id) id = 0;
  }
  const std::size_t index =
      slot == 1 || slot == 2 ? static_cast<std::size_t>(slot) : 0;
  ids.at(index) = bank.bank_id;
  host.StoreSoundEffectBanks(ids);
  return kSoundEffectBanks.at(index);
}

// decomp: SLUS_010.40 func_80012E50 (src/SLUS_010.40/25AC.c:798)
bool SelectMusicBank(BankLoadHost& host, std::int32_t bank_id) {
  MusicBankState state = host.MusicBanks();
  if (state.bank_id == bank_id) {
    state.music_bank_selected = true;
  } else if (state.alternate_bank_id == bank_id) {
    state.music_bank_selected = false;
  }
  host.StoreMusicBanks(state);
  return state.music_bank_selected;
}

// decomp: SLUS_010.40 Sound_ResetMusicBankIds (src/SLUS_010.40/25AC.c:808; was
// func_80012EBC)
void ClearMusicBankIds(BankLoadHost& host) {
  MusicBankState state = host.MusicBanks();
  state.music_bank_selected = false;
  state.alternate_bank_id = 0;
  state.bank_id = 0;
  host.StoreMusicBanks(state);
}

// decomp: SLUS_010.40 Sound_LoadMusicBank (src/SLUS_010.40/25AC.c:897; was
// func_80013188)
bool LoadMusicBank(BankLoadHost& host, std::span<const std::byte> bank,
                   bool wait) {
  const std::optional<BankDeclaration> declaration = ReadBankDeclaration(bank);
  if (!declaration) {
    host.Refuse(BankRefusal::kHeaderTruncated);
    return false;
  }
  const MusicBankChoice choice = ChooseMusicBankDestination(host, *declaration);
  host.UploadBank(bank, wait, choice.destination);
  return choice.alternate;
}

// decomp: SLUS_010.40 Sound_LoadSfxBank (src/SLUS_010.40/25AC.c:906; was
// func_800131DC)
void LoadSoundEffectBank(BankLoadHost& host, std::span<const std::byte> bank,
                         std::int32_t slot, bool wait) {
  const std::optional<BankDeclaration> declaration = ReadBankDeclaration(bank);
  if (!declaration) {
    host.Refuse(BankRefusal::kHeaderTruncated);
    return;
  }
  host.UploadBank(bank, wait,
                  ChooseSoundEffectBankDestination(host, *declaration, slot));
}

// decomp: SLUS_010.40 Sound_CopyAndRelocateInstruments
// (src/SLUS_010.40/25AC.c:973)
std::size_t CopyRelocatedInstruments(std::span<const InstrumentRecord> source,
                                     std::span<InstrumentRecord> destination,
                                     std::uint32_t address_offset,
                                     std::int32_t count) {
  if (count <= 0) return 0;
  const std::size_t copied = std::min(
      {static_cast<std::size_t>(count), source.size(), destination.size()});
  for (std::size_t i = 0; i < copied; ++i) {
    destination[i] = Relocated(source[i], address_offset);
  }
  return copied;
}

// decomp: SLUS_010.40 Sound_IsNotAkaoFile (src/SLUS_010.40/25AC.c:987)
std::optional<std::int32_t> SequenceMagicDifference(
    std::span<const std::byte> data) {
  if (data.size() < kWordBytes) return std::nullopt;
  return static_cast<std::int32_t>(ReadWord(data, 0) - kAkaoMagic);
}

// decomp: SLUS_010.40 Sound_TryLoadInstrumentBank (src/SLUS_010.40/25AC.c:1026;
// was func_80013588)
std::int32_t LoadDeclaredBank(BankLoadHost& host,
                              std::span<const std::byte> bank, bool wait) {
  if (SequenceMagicDifference(bank) != 0) return -1;
  const std::optional<BankDeclaration> declaration = ReadBankDeclaration(bank);
  if (!declaration) {
    host.Refuse(BankRefusal::kHeaderTruncated);
    return -1;
  }
  host.UploadBank(bank, wait, declaration->destination);
  return 0;
}

// decomp: SLUS_010.40 Sound_MapInstrumentToAltSampleBank
// (src/SLUS_010.40/25AC.c:2421)
std::uint16_t MapInstrumentToAlternateBank(std::uint32_t music_flags,
                                           ChannelInstrument& channel) {
  if ((music_flags & static_cast<std::uint32_t>(kPlaysFromAlternateBank)) !=
          0 &&
      channel.instrument_index >= kMusicBank.first_instrument &&
      channel.instrument_index < kAlternateMusicBank.first_instrument) {
    channel.sample_start += kAlternateBankSampleOffset;
    channel.loop_start += kAlternateBankSampleOffset;
    channel.instrument_index = static_cast<std::uint16_t>(
        channel.instrument_index + kAlternateBankInstrumentOffset);
  }
  return channel.instrument_index;
}

// decomp: SLUS_010.40 Sound_MapInstrumentToBaseSampleBank
// (src/SLUS_010.40/25AC.c:2434)
std::uint16_t MapInstrumentToBaseBank(std::uint32_t music_flags,
                                      ChannelInstrument& channel) {
  if ((music_flags & static_cast<std::uint32_t>(kPlaysFromAlternateBank)) !=
          0 &&
      channel.instrument_index >= kAlternateMusicBank.first_instrument &&
      channel.instrument_index < kMusicBanksEnd) {
    channel.sample_start -= kAlternateBankSampleOffset;
    channel.loop_start -= kAlternateBankSampleOffset;
    channel.instrument_index = static_cast<std::uint16_t>(
        channel.instrument_index - kAlternateBankInstrumentOffset);
  }
  return channel.instrument_index;
}

// decomp: SLUS_010.40 func_80016DA8 (src/SLUS_010.40/25AC.c:3119)
std::int32_t SoundEffectBankSlot(BankLoadHost& host, std::int32_t selector) {
  const std::int32_t bank_id = selector & kSoundEffectBankIdMask;
  if (bank_id == 0) return 0;
  const SoundEffectBankIds ids = host.SoundEffectBanks();
  if (bank_id == ids[1]) return 1;
  if (bank_id == ids[2]) return 2;
  return 0;
}
}  // namespace VS::Audio::Samples
