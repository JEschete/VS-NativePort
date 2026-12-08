// Hand-maintained (tools/port/owned.csv).
#include <cstdint>
#include <optional>

#include "Audio/SeqEnvelopeCommands.hpp"
#include "Audio/VoiceOutput.hpp"

namespace VS::Audio::Seq {
namespace {
// SPU ADSR lower word: attack mode 15, attack rate 8-14, decay rate 4-7,
// sustain level 0-3. Upper word: sustain mode 14-15, sustain rate 6-12,
// release mode 5, release rate 0-4.
constexpr std::uint32_t kAttackRateMask = 0x7F00;
constexpr int kAttackRateShift = 8;
constexpr std::uint32_t kDecayRateMask = 0xF0;
constexpr int kDecayRateShift = 4;
constexpr std::uint32_t kSustainLevelMask = 0xF;
constexpr std::uint32_t kSustainRateMask = 0x1FC0;
constexpr int kSustainRateShift = 6;
constexpr std::uint32_t kReleaseRateMask = 0x1F;
constexpr std::uint16_t kAttackExponential = 0x8000;
constexpr std::uint16_t kSustainModeMask = 0xC000;
constexpr std::uint16_t kSustainDecreasing = 0x4000;
constexpr std::uint16_t kSustainExponential = 0x8000;
constexpr std::uint16_t kReleaseExponential = 0x20;

// Sequence envelope mode numbers.
constexpr std::uint8_t kLinearDecreaseMode = 3;
constexpr std::uint8_t kExponentialIncreaseMode = 5;
constexpr std::uint8_t kExponentialDecreaseMode = 7;

std::uint16_t ReplaceField(std::uint16_t word, std::uint32_t mask,
                           std::uint32_t value) {
  return static_cast<std::uint16_t>((word & ~mask) | value);
}

void WriteAttackRate(ChannelState& channel, std::uint32_t rate) {
  channel.voice.adsr_lower = ReplaceField(
      channel.voice.adsr_lower, kAttackRateMask, rate << kAttackRateShift);
  channel.voice.dirty_flags |= kAttackModeDirty | kAttackRateDirty;
  channel.update_flags |= kAttackOverridden;
}

void WriteDecayRate(ChannelState& channel, std::uint32_t rate) {
  channel.voice.adsr_lower = ReplaceField(
      channel.voice.adsr_lower, kDecayRateMask, rate << kDecayRateShift);
  channel.voice.dirty_flags |= kDecayRateDirty;
}

void WriteSustainLevel(ChannelState& channel, std::uint32_t level) {
  channel.voice.adsr_lower =
      ReplaceField(channel.voice.adsr_lower, kSustainLevelMask, level);
  channel.voice.dirty_flags |= kSustainLevelDirty;
}

void WriteSustainRate(ChannelState& channel, std::uint32_t rate) {
  channel.voice.adsr_upper = ReplaceField(
      channel.voice.adsr_upper, kSustainRateMask, rate << kSustainRateShift);
  channel.voice.dirty_flags |= kSustainRateDirty | kSustainModeDirty;
  channel.update_flags |= kSustainOverridden;
}

void WriteReleaseRate(ChannelState& channel, std::uint32_t rate) {
  channel.voice.adsr_upper =
      ReplaceField(channel.voice.adsr_upper, kReleaseRateMask, rate);
  channel.voice.dirty_flags |= kReleaseRateDirty | kReleaseModeDirty;
  channel.update_flags |= kReleaseOverridden;
}
}  // namespace

CommandStatus ApplyAttackRate(ChannelState& channel, std::uint16_t rate) {
  if (rate > (kAttackRateMask >> kAttackRateShift)) {
    return CommandStatus::kEnvelopeValueOutOfRange;
  }
  WriteAttackRate(channel, rate);
  return CommandStatus::kApplied;
}

CommandStatus ApplyDecayRate(ChannelState& channel, std::uint16_t rate) {
  if (rate > (kDecayRateMask >> kDecayRateShift)) {
    return CommandStatus::kEnvelopeValueOutOfRange;
  }
  WriteDecayRate(channel, rate);
  return CommandStatus::kApplied;
}

CommandStatus ApplySustainLevel(ChannelState& channel, std::uint16_t level) {
  if (level > kSustainLevelMask) {
    return CommandStatus::kEnvelopeValueOutOfRange;
  }
  WriteSustainLevel(channel, level);
  return CommandStatus::kApplied;
}

CommandStatus ApplySustainRate(ChannelState& channel, std::uint16_t rate) {
  if (rate > (kSustainRateMask >> kSustainRateShift)) {
    return CommandStatus::kEnvelopeValueOutOfRange;
  }
  WriteSustainRate(channel, rate);
  return CommandStatus::kApplied;
}

CommandStatus ApplyReleaseRate(ChannelState& channel, std::uint16_t rate) {
  if (rate > kReleaseRateMask) {
    return CommandStatus::kEnvelopeValueOutOfRange;
  }
  WriteReleaseRate(channel, rate);
  return CommandStatus::kApplied;
}

CommandStatus ApplyDecayAndSustain(ChannelState& channel, std::uint16_t decay,
                                   std::uint16_t sustain) {
  if (decay > (kDecayRateMask >> kDecayRateShift) ||
      sustain > kSustainLevelMask) {
    return CommandStatus::kEnvelopeValueOutOfRange;
  }
  WriteDecayRate(channel, decay);
  WriteSustainLevel(channel, sustain);
  return CommandStatus::kApplied;
}

void ApplyAttackCurve(ChannelState& channel, bool exponential) {
  channel.voice.adsr_lower =
      ReplaceField(channel.voice.adsr_lower, kAttackExponential,
                   exponential ? kAttackExponential : 0);
  channel.voice.dirty_flags |= kAttackModeDirty;
}

void ApplySustainCurve(ChannelState& channel, bool exponential,
                       bool decreasing) {
  const std::uint16_t mode = (exponential ? kSustainExponential : 0) |
                             (decreasing ? kSustainDecreasing : 0);
  channel.voice.adsr_upper =
      ReplaceField(channel.voice.adsr_upper, kSustainModeMask, mode);
  channel.voice.dirty_flags |= kSustainModeDirty;
}

void ApplyReleaseCurve(ChannelState& channel, bool exponential) {
  channel.voice.adsr_upper =
      ReplaceField(channel.voice.adsr_upper, kReleaseExponential,
                   exponential ? kReleaseExponential : 0);
  channel.voice.dirty_flags |= kReleaseModeDirty;
}

// decomp: SLUS_010.40 SoundVM_B3_ResetAdsr (src/SLUS_010.40/25AC.c:5558)
CommandStatus ResetEnvelope(ChannelState& channel, VoiceCommandHost& host) {
  const std::optional<Samples::InstrumentRecord> instrument =
      host.Instrument(channel.instrument_index);
  if (!instrument) return CommandStatus::kInstrumentMissing;
  channel.voice.adsr_lower = instrument->adsr_lower;
  channel.voice.adsr_upper = instrument->adsr_upper;
  channel.voice.dirty_flags |= kEnvelopeDirty;
  channel.update_flags &=
      ~(kAttackOverridden | kSustainOverridden | kReleaseOverridden);
  return CommandStatus::kApplied;
}

// decomp: SLUS_010.40 SoundVM_AD_AttackRate (src/SLUS_010.40/25AC.c:5959)
CommandResult SetAttackRate(ChannelState& channel, Operands operands) {
  if (operands.empty()) return Truncated();
  WriteAttackRate(channel, operands[0]);
  return Applied(1);
}

// decomp: SLUS_010.40 SoundVM_AE_DecayRate (src/SLUS_010.40/25AC.c:5969)
CommandResult SetDecayRate(ChannelState& channel, Operands operands) {
  if (operands.empty()) return Truncated();
  WriteDecayRate(channel, operands[0]);
  return Applied(1);
}

// decomp: SLUS_010.40 SoundVM_AF_SustainLevel (src/SLUS_010.40/25AC.c:5977)
CommandResult SetSustainLevel(ChannelState& channel, Operands operands) {
  if (operands.empty()) return Truncated();
  WriteSustainLevel(channel, operands[0]);
  return Applied(1);
}

// decomp: SLUS_010.40 SoundVM_B1_SustainRate (src/SLUS_010.40/25AC.c:5985)
CommandResult SetSustainRate(ChannelState& channel, Operands operands) {
  if (operands.empty()) return Truncated();
  WriteSustainRate(channel, operands[0]);
  return Applied(1);
}

// decomp: SLUS_010.40 SoundVM_B2_ReleaseRate (src/SLUS_010.40/25AC.c:5995)
CommandResult SetReleaseRate(ChannelState& channel, Operands operands) {
  if (operands.empty()) return Truncated();
  WriteReleaseRate(channel, operands[0]);
  return Applied(1);
}

// decomp: SLUS_010.40 SoundVM_B7_AttackMode (src/SLUS_010.40/25AC.c:6005)
CommandResult SetAttackMode(ChannelState& channel, Operands operands) {
  if (operands.empty()) return Truncated();
  ApplyAttackCurve(channel, operands[0] == kExponentialIncreaseMode);
  return Applied(1);
}

// decomp: SLUS_010.40 SoundVM_BB_SustainMode (src/SLUS_010.40/25AC.c:6017)
CommandResult SetSustainMode(ChannelState& channel, Operands operands) {
  if (operands.empty()) return Truncated();
  ApplySustainCurve(channel,
                    operands[0] == kExponentialIncreaseMode ||
                        operands[0] == kExponentialDecreaseMode,
                    operands[0] == kLinearDecreaseMode ||
                        operands[0] == kExponentialDecreaseMode);
  return Applied(1);
}

// decomp: SLUS_010.40 SoundVM_BF_ReleaseMode (src/SLUS_010.40/25AC.c:6036)
CommandResult SetReleaseMode(ChannelState& channel, Operands operands) {
  if (operands.empty()) return Truncated();
  ApplyReleaseCurve(channel, operands[0] == kExponentialDecreaseMode);
  return Applied(1);
}

// decomp: SLUS_010.40 SoundVM_B0_DecayRateAndSustainLevel
// (src/SLUS_010.40/25AC.c:6213)
CommandResult SetDecayAndSustain(ChannelState& channel, Operands operands) {
  if (operands.size() < 2) return Truncated();
  static_cast<void>(SetDecayRate(channel, operands));
  static_cast<void>(SetSustainLevel(channel, operands.subspan(1)));
  return Applied(2);
}
}  // namespace VS::Audio::Seq
