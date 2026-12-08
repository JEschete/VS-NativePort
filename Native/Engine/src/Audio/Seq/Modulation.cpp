// Hand-maintained (tools/port/owned.csv).
#include <cstddef>
#include <cstdint>

#include "Audio/PlaybackReset.hpp"
#include "Audio/SeqModulationCommands.hpp"
#include "Audio/VoiceOutput.hpp"

namespace VS::Audio::Seq {
namespace {
using Driver::ChannelKind;
using Driver::VoiceMode;

constexpr int kByteShift = 8;
constexpr std::size_t kOscillatorOperands = 3;
constexpr std::uint16_t kVibratoDepthMask = 0x7F00;
// A vibrato depth with bit 15 set scales the base pitch directly; otherwise
// by 15/256 of it.
constexpr std::uint16_t kAbsoluteVibrato = 0x8000;
constexpr std::uint32_t kRelativeVibratoScale = 15;
constexpr int kVibratoBaseShift = 7;
constexpr std::uint32_t kTremoloDepthMask = 0x7F;
constexpr int kAutoPanDepthShift = 7;
constexpr std::uint32_t kNoiseClockSteps = 0xC0;
constexpr std::uint32_t kNoiseClockMask = 0x3F;
// A toggle delay operand counts one tick more than it says; zero means 257.
constexpr std::uint16_t kDefaultToggleDelay = 0x101;
constexpr std::uint32_t kVoiceEffectFlags{
    kPitchSidechainActive | kVolumeSidechainActive | kAutoPanActive |
        kTremoloActive | kVibratoActive,
};

bool IsMusic(const ChannelState& channel) {
  return channel.kind == ChannelKind::kMusic;
}

// B4 and B5: the oscillator amplitude in pitch units. B4 passes the base
// pitch's low 16 bits; B5 passes all 32, so its multiply by 15 can wrap and
// its shift is arithmetic.
std::uint16_t VibratoBase(std::uint16_t depth, std::int32_t pitch) {
  const std::uint32_t amount = (depth & kVibratoDepthMask) >> kByteShift;
  std::int32_t scale = pitch;
  if ((depth & kAbsoluteVibrato) == 0) {
    scale = static_cast<std::int32_t>(static_cast<std::uint32_t>(pitch) *
                                      kRelativeVibratoScale) >>
            kByteShift;
  }
  return static_cast<std::uint16_t>(
      (amount * static_cast<std::uint32_t>(scale)) >> kVibratoBaseShift);
}

std::uint16_t TremoloDepth(std::uint8_t depth) {
  return static_cast<std::uint16_t>((depth & kTremoloDepthMask) << kByteShift);
}

std::uint16_t ToggleDelay(std::uint8_t delay) {
  return delay == 0 ? kDefaultToggleDelay
                    : static_cast<std::uint16_t>(delay + 1);
}

CommandStatus CheckOscillator(const ChannelState& channel,
                              const DelayedOscillatorSetup& setup,
                              VoiceCommandHost& host) {
  if (setup.rate_ticks == 0) return CommandStatus::kZeroDuration;
  if (setup.delay_ticks < 0) return CommandStatus::kNegativeDelay;
  if (!IsMusic(channel) && setup.delay_ticks != 0) {
    return CommandStatus::kEffectDelayUnsupported;
  }
  return host.HasLfoWaveform(setup.waveform) ? CommandStatus::kApplied
                                             : CommandStatus::kWaveformMissing;
}
}  // namespace

CommandStatus StartChannelVibrato(ChannelState& channel,
                                  const DelayedOscillatorSetup& setup,
                                  VoiceCommandHost& host) {
  const auto status = CheckOscillator(channel, setup, host);
  if (status != CommandStatus::kApplied) return status;
  channel.update_flags |= kVibratoActive;
  channel.vibrato_delay = setup.delay_ticks;
  channel.vibrato_depth = setup.depth;
  channel.vibrato_rate = setup.rate_ticks;
  channel.vibrato_shape = setup.waveform;
  channel.vibrato_base = VibratoBase(
      channel.vibrato_depth, static_cast<std::uint16_t>(channel.pitch_base));
  channel.vibrato_wave = setup.waveform;
  channel.vibrato_delay_left = static_cast<std::uint16_t>(setup.delay_ticks);
  channel.vibrato_rate_counter = 1;
  return CommandStatus::kApplied;
}

CommandStatus StartChannelTremolo(ChannelState& channel,
                                  const DelayedOscillatorSetup& setup,
                                  VoiceCommandHost& host) {
  const auto status = CheckOscillator(channel, setup, host);
  if (status != CommandStatus::kApplied) return status;
  channel.update_flags |= kTremoloActive;
  channel.tremolo_delay = setup.delay_ticks;
  channel.tremolo_depth = setup.depth;
  channel.tremolo_rate = setup.rate_ticks;
  channel.tremolo_shape = setup.waveform;
  channel.tremolo_wave = setup.waveform;
  channel.tremolo_delay_left = static_cast<std::uint16_t>(setup.delay_ticks);
  channel.tremolo_rate_counter = 1;
  return CommandStatus::kApplied;
}

CommandStatus StartChannelAutoPan(ChannelState& channel, std::uint16_t rate,
                                  std::uint8_t waveform,
                                  VoiceCommandHost& host) {
  if (rate == 0) return CommandStatus::kZeroDuration;
  if (!host.HasLfoWaveform(waveform)) return CommandStatus::kWaveformMissing;
  channel.update_flags |= kAutoPanActive;
  channel.auto_pan_rate = rate;
  channel.auto_pan_shape = waveform;
  channel.auto_pan_wave = waveform;
  channel.auto_pan_rate_counter = 1;
  return CommandStatus::kApplied;
}

void ApplyVibratoDepth(ChannelState& channel, std::uint16_t depth) {
  channel.vibrato_depth = depth;
  channel.vibrato_base = VibratoBase(depth, channel.pitch_base);
}

void ApplyTremoloDepth(ChannelState& channel, std::uint16_t depth) {
  channel.tremolo_depth = depth;
}

void ApplyAutoPanDepth(ChannelState& channel, std::uint16_t depth) {
  channel.auto_pan_depth = depth;
}

CommandStatus StartVibratoDepthSlide(ChannelState& channel, std::uint16_t ticks,
                                     std::uint16_t depth) {
  if (ticks == 0) return CommandStatus::kZeroDuration;
  channel.vibrato_depth_slide_step = static_cast<std::uint16_t>(
      SlideStep(depth, channel.vibrato_depth, ticks));
  channel.vibrato_depth_slide_length = ticks;
  return CommandStatus::kApplied;
}

CommandStatus StartTremoloDepthSlide(ChannelState& channel, std::uint16_t ticks,
                                     std::uint16_t depth) {
  if (ticks == 0) return CommandStatus::kZeroDuration;
  channel.tremolo_depth_slide_step =
      static_cast<std::int16_t>(SlideStep(depth, channel.tremolo_depth, ticks));
  channel.tremolo_depth_slide_length = ticks;
  return CommandStatus::kApplied;
}

CommandStatus StartAutoPanDepthSlide(ChannelState& channel, std::uint16_t ticks,
                                     std::uint16_t depth) {
  if (ticks == 0) return CommandStatus::kZeroDuration;
  channel.auto_pan_depth_slide_step = static_cast<std::int16_t>(
      SlideStep(depth, channel.auto_pan_depth, ticks));
  channel.auto_pan_depth_slide_length = ticks;
  return CommandStatus::kApplied;
}

CommandStatus ApplyChannelNoiseClock(ChannelState& channel, std::uint16_t clock,
                                     VoiceCommandHost& host) {
  if (clock > kNoiseClockMask) return CommandStatus::kNoiseClockOutOfRange;
  host.SetNoiseClock(channel.kind, clock);
  host.RequestVoiceUpdate(kNoiseClockUpdate);
  return CommandStatus::kApplied;
}

CommandStatus OffsetChannelNoiseClock(ChannelState& channel, std::int16_t steps,
                                      VoiceCommandHost& host) {
  const auto clock = static_cast<std::uint16_t>(
      static_cast<std::uint32_t>(host.NoiseClock(channel.kind) + steps) &
      kNoiseClockMask);
  return ApplyChannelNoiseClock(channel, clock, host);
}

CommandStatus ArmNoiseToggle(ChannelState& channel, std::uint16_t ticks) {
  if (ticks == 0) return CommandStatus::kZeroDuration;
  channel.noise_timer = ticks;
  return CommandStatus::kApplied;
}

CommandStatus ArmFrequencyModulationToggle(ChannelState& channel,
                                           std::uint16_t ticks) {
  if (ticks == 0) return CommandStatus::kZeroDuration;
  channel.fm_timer = ticks;
  return CommandStatus::kApplied;
}

CommandStatus StartTimedNoise(ChannelState& channel, std::uint16_t ticks,
                              VoiceCommandHost& host,
                              std::uint32_t channel_bits) {
  const auto status = ArmNoiseToggle(channel, ticks);
  if (status != CommandStatus::kApplied) return status;
  EnableNoise(channel, host, channel_bits);
  return CommandStatus::kApplied;
}

CommandStatus StartTimedFrequencyModulation(ChannelState& channel,
                                            std::uint16_t ticks,
                                            VoiceCommandHost& host,
                                            std::uint32_t channel_bits) {
  const auto status = ArmFrequencyModulationToggle(channel, ticks);
  if (status != CommandStatus::kApplied) return status;
  EnableFrequencyModulation(channel, host, channel_bits);
  return CommandStatus::kApplied;
}

void ApplyRandomPitchDepth(ChannelState& channel, std::uint16_t depth) {
  channel.random_pitch_depth = depth;
}

// decomp: SLUS_010.40 SoundVM_B4_Vibrato (src/SLUS_010.40/25AC.c:5650)
CommandResult EnableVibrato(ChannelState& channel, Operands operands,
                            VoiceCommandHost& host) {
  if (operands.size() < kOscillatorOperands) return Truncated();
  DelayedOscillatorSetup setup{TickCount(operands[1]), 0, channel.vibrato_depth,
                               operands[2]};
  if (IsMusic(channel)) {
    setup.delay_ticks = operands[0];
  } else if (operands[0] != 0) {
    setup.depth = static_cast<std::uint16_t>(operands[0] << kByteShift);
  }
  return {StartChannelVibrato(channel, setup, host), kOscillatorOperands};
}

// decomp: SLUS_010.40 SoundVM_B5_VibratoDepth (src/SLUS_010.40/25AC.c:5694)
CommandResult SetVibratoDepth(ChannelState& channel, Operands operands) {
  if (operands.empty()) return Truncated();
  ApplyVibratoDepth(channel,
                    static_cast<std::uint16_t>(operands[0] << kByteShift));
  return Applied(1);
}

// decomp: SLUS_010.40 SoundVM_DD_VibratoDepthSlide
// (src/SLUS_010.40/25AC.c:5726)
CommandResult SlideVibratoDepth(ChannelState& channel, Operands operands) {
  if (operands.size() < 2) return Truncated();
  return {StartVibratoDepthSlide(
              channel, TickCount(operands[0]),
              static_cast<std::uint16_t>(operands[1] << kByteShift)),
          2};
}

// decomp: SLUS_010.40 SoundVM_B6_DisableVibrato (src/SLUS_010.40/25AC.c:5745)
void DisableVibrato(ChannelState& channel) {
  channel.vibrato_pitch = 0;
  channel.update_flags &= ~kVibratoActive;
  channel.voice.dirty_flags |= kSampleRateDirty;
}

// decomp: SLUS_010.40 SoundVM_B8_Tremolo (src/SLUS_010.40/25AC.c:5752; was
// SoundVM_B8_Tremelo)
CommandResult EnableTremolo(ChannelState& channel, Operands operands,
                            VoiceCommandHost& host) {
  if (operands.size() < kOscillatorOperands) return Truncated();
  DelayedOscillatorSetup setup{TickCount(operands[1]), 0, channel.tremolo_depth,
                               operands[2]};
  if (IsMusic(channel)) {
    setup.delay_ticks = operands[0];
  } else if (operands[0] != 0) {
    setup.depth = TremoloDepth(operands[0]);
  }
  return {StartChannelTremolo(channel, setup, host), kOscillatorOperands};
}

// decomp: SLUS_010.40 SoundVM_B9_TremoloDepth (src/SLUS_010.40/25AC.c:5781; was
// SoundVM_B9_TremeloDepth)
CommandResult SetTremoloDepth(ChannelState& channel, Operands operands) {
  if (operands.empty()) return Truncated();
  ApplyTremoloDepth(channel, TremoloDepth(operands[0]));
  return Applied(1);
}

// decomp: SLUS_010.40 SoundVM_DE_TremoloDepthSlide
// (src/SLUS_010.40/25AC.c:5786; was SoundVM_DE_TremeloDepthSlide)
CommandResult SlideTremoloDepth(ChannelState& channel, Operands operands) {
  if (operands.size() < 2) return Truncated();
  return {StartTremoloDepthSlide(channel, TickCount(operands[0]),
                                 TremoloDepth(operands[1])),
          2};
}

// decomp: SLUS_010.40 SoundVM_BA_DisableTremolo (src/SLUS_010.40/25AC.c:5804;
// was SoundVM_BA_DisableTremelo)
void DisableTremolo(ChannelState& channel) {
  channel.tremolo_volume = 0;
  channel.update_flags &= ~kTremoloActive;
  channel.voice.dirty_flags |= kVolumeDirty;
}

// decomp: SLUS_010.40 SoundVM_BC_AutoPan (src/SLUS_010.40/25AC.c:5811)
CommandResult EnableAutoPan(ChannelState& channel, Operands operands,
                            VoiceCommandHost& host) {
  if (operands.size() < 2) return Truncated();
  return {
      StartChannelAutoPan(channel, TickCount(operands[0]), operands[1], host),
      2};
}

// decomp: SLUS_010.40 SoundVM_BD_AutoPanDepth (src/SLUS_010.40/25AC.c:5828)
CommandResult SetAutoPanDepth(ChannelState& channel, Operands operands) {
  if (operands.empty()) return Truncated();
  ApplyAutoPanDepth(
      channel, static_cast<std::uint16_t>(operands[0] << kAutoPanDepthShift));
  return Applied(1);
}

// decomp: SLUS_010.40 SoundVM_DF_AutoPanDepthSlide
// (src/SLUS_010.40/25AC.c:5833)
CommandResult SlideAutoPanDepth(ChannelState& channel, Operands operands) {
  if (operands.size() < 2) return Truncated();
  return {StartAutoPanDepthSlide(
              channel, TickCount(operands[0]),
              static_cast<std::uint16_t>(operands[1] << kAutoPanDepthShift)),
          2};
}

// decomp: SLUS_010.40 SoundVM_BE_DisableAutoPan (src/SLUS_010.40/25AC.c:5853)
void DisableAutoPan(ChannelState& channel) {
  channel.auto_pan_offset = 0;
  channel.update_flags &= ~kAutoPanActive;
  channel.voice.dirty_flags |= kVolumeDirty;
}

// decomp: SLUS_010.40 SoundVM_C4_EnableNoiseVoices
// (src/SLUS_010.40/25AC.c:5860)
void EnableNoise(ChannelState& channel, VoiceCommandHost& host,
                 std::uint32_t channel_bits) {
  host.SetVoiceMode(channel.kind, VoiceMode::kNoise, channel_bits, true);
  host.RequestVoiceUpdate(kNoiseClockUpdate | kVoiceModeUpdate);
}

// decomp: SLUS_010.40 SoundVM_C5_DisableNoiseVoices
// (src/SLUS_010.40/25AC.c:5870)
void DisableNoise(ChannelState& channel, VoiceCommandHost& host,
                  std::uint32_t channel_bits) {
  host.SetVoiceMode(channel.kind, VoiceMode::kNoise, channel_bits, false);
  host.RequestVoiceUpdate(kNoiseClockUpdate | kVoiceModeUpdate);
  channel.noise_timer = 0;
}

// decomp: SLUS_010.40 SoundVM_C6_EnableFmVoices (src/SLUS_010.40/25AC.c:5881)
void EnableFrequencyModulation(ChannelState& channel, VoiceCommandHost& host,
                               std::uint32_t channel_bits) {
  if (IsMusic(channel) ||
      (channel.update_flags & kFrequencyModulationAllowed) != 0) {
    host.SetVoiceMode(channel.kind, VoiceMode::kFrequencyModulation,
                      channel_bits, true);
  }
  host.RequestVoiceUpdate(kVoiceModeUpdate);
}

// decomp: SLUS_010.40 SoundVM_C7_DisableFmVoices (src/SLUS_010.40/25AC.c:5891)
void DisableFrequencyModulation(ChannelState& channel, VoiceCommandHost& host,
                                std::uint32_t channel_bits) {
  host.SetVoiceMode(channel.kind, VoiceMode::kFrequencyModulation, channel_bits,
                    false);
  host.RequestVoiceUpdate(kVoiceModeUpdate);
  channel.fm_timer = 0;
}

// decomp: SLUS_010.40 SoundVM_C2_EnableReverbVoices
// (src/SLUS_010.40/25AC.c:5902)
void EnableReverb(ChannelState& channel, VoiceCommandHost& host,
                  std::uint32_t channel_bits) {
  host.SetVoiceMode(channel.kind, VoiceMode::kReverb, channel_bits, true);
  host.RequestVoiceUpdate(kVoiceModeUpdate);
}

// decomp: SLUS_010.40 SoundVM_C3_DisableReverbVoices
// (src/SLUS_010.40/25AC.c:5912)
void DisableReverb(ChannelState& channel, VoiceCommandHost& host,
                   std::uint32_t channel_bits) {
  host.SetVoiceMode(channel.kind, VoiceMode::kReverb, channel_bits, false);
  host.RequestVoiceUpdate(kVoiceModeUpdate);
}

// decomp: SLUS_010.40 SoundVM_AC_NoiseClockFrequency
// (src/SLUS_010.40/25AC.c:5939)
CommandResult SetNoiseClock(ChannelState& channel, Operands operands,
                            VoiceCommandHost& host) {
  if (operands.empty()) return Truncated();
  const std::uint8_t frequency = operands[0];
  if ((frequency & kNoiseClockSteps) != 0) {
    return {OffsetChannelNoiseClock(
                channel, static_cast<std::int16_t>(frequency & kNoiseClockMask),
                host),
            1};
  }
  return {ApplyChannelNoiseClock(channel, frequency, host), 1};
}

// decomp: SLUS_010.40 SoundVM_CE_EnableNoiseAndDelayToggle
// (src/SLUS_010.40/25AC.c:6219)
CommandResult EnableTimedNoise(ChannelState& channel, Operands operands,
                               VoiceCommandHost& host,
                               std::uint32_t channel_bits) {
  if (operands.empty()) return Truncated();
  return {
      StartTimedNoise(channel, ToggleDelay(operands[0]), host, channel_bits),
      1};
}

// decomp: SLUS_010.40 SoundVM_CF_ToggleNoiseOnDelay
// (src/SLUS_010.40/25AC.c:6236)
CommandResult SetNoiseToggleDelay(ChannelState& channel, Operands operands) {
  if (operands.empty()) return Truncated();
  return {ArmNoiseToggle(channel, ToggleDelay(operands[0])), 1};
}

// decomp: SLUS_010.40 SoundVM_D2_EnableFmAndDelayToggle
// (src/SLUS_010.40/25AC.c:6246)
CommandResult EnableTimedFrequencyModulation(ChannelState& channel,
                                             Operands operands,
                                             VoiceCommandHost& host,
                                             std::uint32_t channel_bits) {
  if (operands.empty()) return Truncated();
  return {StartTimedFrequencyModulation(channel, ToggleDelay(operands[0]), host,
                                        channel_bits),
          1};
}

// decomp: SLUS_010.40 SoundVM_D3_ToggleFmDelay (src/SLUS_010.40/25AC.c:6262)
CommandResult SetFrequencyModulationToggleDelay(ChannelState& channel,
                                                Operands operands) {
  if (operands.empty()) return Truncated();
  return {ArmFrequencyModulationToggle(channel, ToggleDelay(operands[0])), 1};
}

// decomp: SLUS_010.40 SoundVM_CB_DisableVoiceModes
// (src/SLUS_010.40/25AC.c:6272)
void ResetVoiceEffects(ChannelState& channel, VoiceCommandHost& host,
                       std::uint32_t channel_bits) {
  channel.update_flags &= ~kVoiceEffectFlags;
  DisableNoise(channel, host, channel_bits);
  DisableFrequencyModulation(channel, host, channel_bits);
  DisableReverb(channel, host, channel_bits);
  channel.play_modes &=
      static_cast<std::uint16_t>(~(kLegatoPlay | kFullLengthPlay));
}

// decomp: SLUS_010.40 SoundVM_D4_EnablePlaybackRateSidechain
// (src/SLUS_010.40/25AC.c:6283)
void EnablePitchSidechain(ChannelState& channel) {
  channel.update_flags |= kPitchSidechainActive;
}

// decomp: SLUS_010.40 SoundVM_D5_DisablePlaybackRateSidechain
// (src/SLUS_010.40/25AC.c:6289)
void DisablePitchSidechain(ChannelState& channel) {
  channel.update_flags &= ~kPitchSidechainActive;
}

// decomp: SLUS_010.40 SoundVM_D6_EnablePitchVolumeSidechain
// (src/SLUS_010.40/25AC.c:6295)
void EnableVolumeSidechain(ChannelState& channel) {
  channel.update_flags |= kVolumeSidechainActive;
}

// decomp: SLUS_010.40 SoundVM_D7_DisablePitchVolumeSidechain
// (src/SLUS_010.40/25AC.c:6301)
void DisableVolumeSidechain(ChannelState& channel) {
  channel.update_flags &= ~kVolumeSidechainActive;
}

// decomp: SLUS_010.40 SoundVM_E1_SetRandomPitchDepth
// (src/SLUS_010.40/25AC.c:6361)
CommandResult SetRandomPitchDepth(ChannelState& channel, Operands operands) {
  if (operands.empty()) return Truncated();
  ApplyRandomPitchDepth(channel, operands[0]);
  return Applied(1);
}

// decomp: SLUS_010.40 SoundVM_E2_ResetRandomPitchDepth
// (src/SLUS_010.40/25AC.c:6367)
void ResetRandomPitchDepth(ChannelState& channel) {
  channel.random_pitch_depth = 0;
}
}  // namespace VS::Audio::Seq
