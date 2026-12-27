#include "Audio/SequencePlayer.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

#include "Audio/SeqChannelCommands.hpp"
#include "Audio/SeqControlCommands.hpp"
#include "Audio/SeqEnvelopeCommands.hpp"
#include "Audio/SeqModulationCommands.hpp"
#include "Audio/SeqSequencer.hpp"
#include "Audio/SeqVoiceCommands.hpp"
#include "Core/Sequence.hpp"

namespace VS::Audio::Seq {
namespace {
using Core::SequenceEvent;
using Core::SequenceOp;
using Core::SequenceProgram;
using Driver::ChannelKind;
using Driver::VoiceMode;

constexpr int kVolumeFractionBits = 23;
constexpr int kLevelFractionBits = 8;
constexpr int kAutoPanFractionBits = 7;
constexpr std::uint32_t kPanCentre = 64;
constexpr std::uint16_t kAbsoluteVibrato = 0x8000;
constexpr std::uint16_t kMaxOscillatorDepth = 127;
constexpr std::int32_t kLongestFixedNote = 255;
constexpr std::int32_t kLinearDecrease = 3;
constexpr std::int32_t kExponentialIncrease = 5;
constexpr std::int32_t kExponentialDecrease = 7;

std::optional<NoteKind> NoteOf(SequenceOp op) {
  switch (op) {
    case SequenceOp::kNote:
    case SequenceOp::kTimedNote:
      return NoteKind::kNote;
    case SequenceOp::kTie:
    case SequenceOp::kTimedTie:
      return NoteKind::kTie;
    case SequenceOp::kRest:
    case SequenceOp::kTimedRest:
      return NoteKind::kRest;
    default:
      return std::nullopt;
  }
}

bool StopsLoop(const ChannelState& channel, SequenceOp op) {
  return op == SequenceOp::kRepeatForever &&
         (channel.update_flags & kStopAtEndlessLoop) != 0;
}

void EndHeldPlay(ChannelState& channel) {
  channel.play_modes &= static_cast<std::uint16_t>(~detail::kHeldPlay);
}

// Lookahead follows the live stack without running commands. Calls don't save
// a return address here, and both taken pass branches pop only the scan's top.
NoteKind Peek(StepState& state, NoteHost& host,
              const SequenceProgram& program) {
  const auto& position = state.program;
  std::size_t cursor = position.counter;
  std::size_t top = position.loop_depth & kLoopDepthMask;
  for (std::uint32_t count = 0; count < detail::kLookaheadLimit; ++count) {
    if (cursor >= program.events.size()) break;
    const auto& event = program.events[cursor++];
    if (const auto kind = NoteOf(event.op)) {
      // A timed rest, unlike an ordinary rest, leaves held play alone.
      if (event.op == SequenceOp::kRest) EndHeldPlay(state.channel);
      return *kind;
    }
    if (event.op == SequenceOp::kFinish || StopsLoop(state.channel, event.op)) {
      EndHeldPlay(state.channel);
      return NoteKind::kEnd;
    }
    const bool on_pass = position.loop_iterations[top] + 1 == event.value;
    switch (event.op) {
      case SequenceOp::kResetEffects:
      case SequenceOp::kEndHeldLookahead:
        EndHeldPlay(state.channel);
        break;
      case SequenceOp::kFinishOnReplacement:
        if ((state.layer.status_flags & kFinishOnReplacement) != 0) {
          return NoteKind::kEnd;
        }
        break;
      case SequenceOp::kRepeat:
        if (on_pass) {
          top = (top - 1) & kLoopDepthMask;
        } else {
          cursor = position.loop_starts[top];
        }
        break;
      case SequenceOp::kRepeatForever:
        cursor = position.loop_starts[top];
        break;
      case SequenceOp::kJumpOnPass:
      case SequenceOp::kExitOnPass:
        if (on_pass) {
          top = (top - 1) & kLoopDepthMask;
          cursor = event.target;
        }
        break;
      case SequenceOp::kJumpAtThreshold:
        if (event.value <= state.layer.jump_threshold) cursor = event.target;
        break;
      case SequenceOp::kCall:
      case SequenceOp::kJump:
        cursor = event.target;
        break;
      case SequenceOp::kReturn:
        cursor = position.return_address;
        break;
      default:
        break;
    }
  }
  host.Refuse(StepRefusal::kLookaheadFailed);
  return NoteKind::kEnd;
}

bool Succeeded(ControlResult result) {
  return result.status == ControlStatus::kApplied;
}

bool Succeeded(CommandStatus status) {
  return status == CommandStatus::kApplied;
}

std::uint16_t Level(std::uint32_t value) {
  return static_cast<std::uint16_t>(value << kLevelFractionBits);
}

std::uint16_t Depth(std::uint16_t magnitude, bool absolute) {
  return static_cast<std::uint16_t>(Level(magnitude) |
                                    (absolute ? kAbsoluteVibrato : 0));
}

class SequencePlayer final : private VoiceCommandHost {
 public:
  SequencePlayer(StepState& state, NoteHost& host, std::uint32_t bit,
                 const SequenceProgram& program, std::uint32_t& loops,
                 EffectIdentity& effect)
      : state_(state),
        host_(host),
        bit_(bit),
        program_(program),
        loops_(loops),
        effect_(effect) {}

  void Run() {
    auto& position = state_.program;
    for (std::uint32_t count = 0; count < detail::kCommandLimit; ++count) {
      if (position.counter >= program_.events.size()) {
        return Refuse(StepRefusal::kOpcodeOutside);
      }
      const auto& event = program_.events[position.counter++];
      if (const auto kind = NoteOf(event.op)) return Play(event, *kind);
      const bool stop_loop = StopsLoop(state_.channel, event.op);
      if (event.op == SequenceOp::kFinish || stop_loop) {
        if (stop_loop) state_.scheduler.pending_key_off |= bit_;
        ++position.step_counter;
        return Finish();
      }
      if (!Command(event)) return Refuse(StepRefusal::kCommandRefused);
      ++position.step_counter;
    }
    Refuse(StepRefusal::kCommandLimit);
  }

 private:
  void Play(const SequenceEvent& event, NoteKind kind) {
    if (!std::in_range<std::int16_t>(event.ticks) || event.ticks == 0) {
      return Refuse(StepRefusal::kNoteDurationOutOfRange);
    }
    const auto semitone = static_cast<std::uint32_t>(event.value);
    if (kind == NoteKind::kNote && semitone >= kSemitoneCount) {
      return Refuse(StepRefusal::kCommandRefused);
    }
    if (event.op == SequenceOp::kTimedNote ||
        event.op == SequenceOp::kTimedTie ||
        event.op == SequenceOp::kTimedRest) {
      // Explicit timing replaces the note countdown, not the pending gate.
      state_.channel.note_length = event.ticks;
    }
    ++state_.program.step_counter;
    const auto key = static_cast<std::uint32_t>(
        state_.channel.octave * kSemitoneCount + semitone);
    const auto next = Peek(state_, host_, program_);
    detail::ApplyNoteStep(state_, host_, bit_, {kind, key, event.ticks}, next,
                          &program_);
  }

  void Release() {
    if (state_.channel.kind == ChannelKind::kMusic) {
      FinishMusicChannel(state_.layer, bit_, loops_);
    } else {
      ReleaseSoundEffectVoice(state_.scheduler, effect_, bit_);
    }
    state_.channel.update_flags = 0;
    state_.driver_update_flags |= kChannelFinishedUpdate;
  }

  void Finish() {
    Release();
    if (state_.channel.kind == ChannelKind::kMusic) {
      auto& off = state_.layer.pending_key_off;
      off = static_cast<std::int32_t>(static_cast<std::uint32_t>(off) | bit_);
    }
  }

  void Refuse(StepRefusal refusal) {
    host_.Refuse(refusal);
    Finish();
  }

  bool Command(const SequenceEvent& event) {
    auto& position = state_.program;
    const auto extent = program_.events.size();
    const auto value = static_cast<std::uint16_t>(event.value);
    switch (event.op) {
      case SequenceOp::kBeginLoop:
        PushProgramLoop(position);
        return true;
      case SequenceOp::kRepeat:
        return std::in_range<std::uint16_t>(event.value) &&
               Succeeded(RepeatProgramLoop(position, extent, value,
                                           position.counter));
      case SequenceOp::kRepeatForever:
        return Succeeded(RepeatProgramLoopForever(position, extent));
      case SequenceOp::kJump:
        return Succeeded(JumpProgram(position, extent, event.target));
      case SequenceOp::kJumpAtThreshold:
        return std::in_range<std::uint16_t>(event.value) &&
               Succeeded(BranchProgram(position, extent,
                                       state_.layer.jump_threshold >= value,
                                       event.target, position.counter));
      case SequenceOp::kJumpOnPass:
      case SequenceOp::kExitOnPass:
        return std::in_range<std::uint16_t>(event.value) &&
               Succeeded(JumpProgramOnLoopPass(
                   position, extent, value, event.target, position.counter,
                   event.op == SequenceOp::kExitOnPass));
      case SequenceOp::kCall:
        return Succeeded(
            CallProgram(position, extent, event.target, position.counter));
      case SequenceOp::kReturn:
        return Succeeded(ReturnProgram(position, extent));
      case SequenceOp::kFinishOnReplacement:
        // Replacement releases the channel, but isn't a terminating step.
        if ((state_.layer.status_flags & kFinishOnReplacement) != 0) Release();
        return true;
      case SequenceOp::kTempo:
        if (!std::in_range<std::uint16_t>(event.value)) return false;
        ApplyTempo(state_.layer, value);
        return true;
      case SequenceOp::kSlideTempo:
        return std::in_range<std::uint16_t>(event.value) &&
               StartTempoSlide(state_.layer, event.ticks, value);
      case SequenceOp::kReverbDepth:
        if (!std::in_range<std::int16_t>(event.value)) return false;
        ApplyReverbDepth(state_.layer, static_cast<std::int16_t>(event.value),
                         state_.driver_update_flags);
        return true;
      case SequenceOp::kSlideReverb:
        return std::in_range<std::int16_t>(event.value) &&
               StartReverbDepthSlide(state_.layer, event.ticks,
                                     static_cast<std::int16_t>(event.value));
      case SequenceOp::kTimerDivisors:
        if (!std::in_range<std::uint16_t>(event.value)) return false;
        ApplyTimerDivisors(state_.layer, value, event.secondary);
        return true;
      case SequenceOp::kTimerCount:
        if (!std::in_range<std::uint16_t>(event.value)) return false;
        state_.layer.timer_top = value;
        return true;
      default:
        return ChannelCommand(event);
    }
  }

  bool ChannelCommand(const SequenceEvent& event) {
    auto& channel = state_.channel;
    const auto value = event.value;
    switch (event.op) {
      case SequenceOp::kInstrument:
        return SelectInstrument(value);
      case SequenceOp::kPatch:
        return SelectPatch(value);
      case SequenceOp::kDrums:
        EnableDrumKeymap(channel, *this);
        return true;
      case SequenceOp::kNextLength:
        return Succeeded(ApplyNextNoteLength(channel, event.ticks));
      case SequenceOp::kFixedLengthOffset: {
        if (!std::in_range<std::int16_t>(value)) return false;
        const auto length = value == 0
                                ? 0
                                : std::clamp(channel.stored_note_length + value,
                                             1, kLongestFixedNote);
        return Succeeded(
            ApplyFixedNoteLength(channel, static_cast<std::uint16_t>(length)));
      }
      case SequenceOp::kBalance:
        if (!std::in_range<std::uint8_t>(value)) return false;
        ApplyVolumeBalance(channel, Level(static_cast<std::uint32_t>(value)));
        return true;
      case SequenceOp::kVolume:
      case SequenceOp::kSlideVolume: {
        if (!std::in_range<std::int8_t>(value)) return false;
        const auto volume = static_cast<std::int32_t>(
            static_cast<std::uint32_t>(value) << kVolumeFractionBits);
        if (event.op == SequenceOp::kSlideVolume) {
          return Succeeded(
              StartChannelVolumeSlide(channel, event.ticks, volume));
        }
        ApplyChannelVolume(channel, volume);
        return true;
      }
      case SequenceOp::kPan:
      case SequenceOp::kSlidePan: {
        if (!std::in_range<std::int8_t>(value)) return false;
        const auto pan = Level(static_cast<std::uint32_t>(value) + kPanCentre);
        if (event.op == SequenceOp::kSlidePan) {
          return Succeeded(StartChannelPanSlide(channel, event.ticks, pan));
        }
        ApplyChannelPan(channel, pan);
        return true;
      }
      case SequenceOp::kOctave:
        if (!std::in_range<std::uint16_t>(value)) return false;
        ApplyChannelOctave(channel, static_cast<std::uint16_t>(value));
        return true;
      case SequenceOp::kOctaveUp:
        IncreaseOctave(channel);
        return true;
      case SequenceOp::kOctaveDown:
        DecreaseOctave(channel);
        return true;
      case SequenceOp::kRandomPitch:
        if (!std::in_range<std::uint16_t>(value)) return false;
        ApplyRandomPitchDepth(channel, static_cast<std::uint16_t>(value));
        return true;
      case SequenceOp::kResetRandomPitch:
        ResetRandomPitchDepth(channel);
        return true;
      default:
        return VoiceCommand(event);
    }
  }

  bool VoiceCommand(const SequenceEvent& event) {
    auto& channel = state_.channel;
    if (!std::in_range<std::int16_t>(event.value)) return false;
    const auto value = static_cast<std::int16_t>(event.value);
    switch (event.op) {
      case SequenceOp::kTranspose:
        ApplyChannelTranspose(channel, value);
        break;
      case SequenceOp::kAddTranspose:
        OffsetChannelTranspose(channel, value);
        break;
      case SequenceOp::kBend:
        return Succeeded(ArmPitchBend(channel, event.ticks, value));
      case SequenceOp::kFineTune:
        ApplyChannelFineTune(channel, value);
        break;
      case SequenceOp::kAddFineTune:
        OffsetChannelFineTune(channel, value);
        break;
      case SequenceOp::kNoiseClock:
        return Succeeded(ApplyChannelNoiseClock(
            channel, static_cast<std::uint16_t>(value), *this));
      case SequenceOp::kOffsetNoiseClock:
        return Succeeded(OffsetChannelNoiseClock(channel, value, *this));
      case SequenceOp::kReverbOn:
        EnableReverb(channel, *this, bit_);
        break;
      case SequenceOp::kReverbOff:
        DisableReverb(channel, *this, bit_);
        break;
      case SequenceOp::kNoiseOn:
        EnableNoise(channel, *this, bit_);
        break;
      case SequenceOp::kNoiseOff:
        DisableNoise(channel, *this, bit_);
        break;
      case SequenceOp::kFmOn:
        EnableFrequencyModulation(channel, *this, bit_);
        break;
      case SequenceOp::kFmOff:
        DisableFrequencyModulation(channel, *this, bit_);
        break;
      case SequenceOp::kResetEffects:
        ResetVoiceEffects(channel, *this, bit_);
        break;
      case SequenceOp::kLegato:
        EnableLegato(channel);
        break;
      case SequenceOp::kEndHeldLookahead:
        break;
      default:
        return EnvelopeCommand(event);
    }
    return true;
  }

  bool EnvelopeCommand(const SequenceEvent& event) {
    auto& channel = state_.channel;
    const auto value = static_cast<std::uint16_t>(event.value);
    switch (event.op) {
      case SequenceOp::kAttackRate:
        return Succeeded(ApplyAttackRate(channel, value));
      case SequenceOp::kDecayRate:
        return Succeeded(ApplyDecayRate(channel, value));
      case SequenceOp::kSustainLevel:
        return Succeeded(ApplySustainLevel(channel, value));
      case SequenceOp::kDecayAndSustain:
        return Succeeded(ApplyDecayAndSustain(channel, value, event.secondary));
      case SequenceOp::kSustainRate:
        return Succeeded(ApplySustainRate(channel, value));
      case SequenceOp::kReleaseRate:
        return Succeeded(ApplyReleaseRate(channel, value));
      case SequenceOp::kResetEnvelope:
        return Succeeded(ResetEnvelope(channel, *this));
      case SequenceOp::kSustainCurve:
        if (value != 1 && value != kLinearDecrease &&
            value != kExponentialIncrease && value != kExponentialDecrease) {
          return false;
        }
        ApplySustainCurve(
            channel, value >= kExponentialIncrease,
            value == kLinearDecrease || value == kExponentialDecrease);
        return true;
      default:
        return ModulationCommand(event);
    }
  }

  bool StartOscillator(const SequenceEvent& event) {
    auto& channel = state_.channel;
    const bool vibrato = event.op == SequenceOp::kVibrato;
    DelayedOscillatorSetup setup{
        event.ticks, 0, vibrato ? channel.vibrato_depth : channel.tremolo_depth,
        event.waveform};
    if (channel.kind == ChannelKind::kMusic) {
      if (!std::in_range<std::int16_t>(event.secondary)) return false;
      setup.delay_ticks = static_cast<std::int16_t>(event.secondary);
    } else if (event.secondary != 0 || event.absolute) {
      // For tremolo, absolute distinguishes explicit zero from "retain".
      if (event.secondary > kMaxOscillatorDepth) return false;
      setup.depth = Depth(event.secondary, vibrato && event.absolute);
    }
    return Succeeded(vibrato ? StartChannelVibrato(channel, setup, *this)
                             : StartChannelTremolo(channel, setup, *this));
  }

  bool ModulationCommand(const SequenceEvent& event) {
    auto& channel = state_.channel;
    const auto value = static_cast<std::uint16_t>(event.value);
    switch (event.op) {
      case SequenceOp::kVibrato:
      case SequenceOp::kTremolo:
        return StartOscillator(event);
      case SequenceOp::kAutoPan:
        return Succeeded(
            StartChannelAutoPan(channel, event.ticks, event.waveform, *this));
      case SequenceOp::kVibratoDepth:
      case SequenceOp::kSlideVibrato: {
        if (value > kMaxOscillatorDepth) return false;
        const auto depth = Depth(value, event.absolute);
        if (event.op == SequenceOp::kSlideVibrato) {
          return Succeeded(StartVibratoDepthSlide(channel, event.ticks, depth));
        }
        ApplyVibratoDepth(channel, depth);
        break;
      }
      case SequenceOp::kTremoloDepth:
      case SequenceOp::kSlideTremolo:
        if (value > kMaxOscillatorDepth) return false;
        if (event.op == SequenceOp::kSlideTremolo) {
          return Succeeded(
              StartTremoloDepthSlide(channel, event.ticks, Level(value)));
        }
        ApplyTremoloDepth(channel, Level(value));
        break;
      case SequenceOp::kAutoPanDepth:
      case SequenceOp::kSlideAutoPan: {
        if (!std::in_range<std::uint8_t>(value)) return false;
        const auto depth =
            static_cast<std::uint16_t>(value << kAutoPanFractionBits);
        if (event.op == SequenceOp::kSlideAutoPan) {
          return Succeeded(StartAutoPanDepthSlide(channel, event.ticks, depth));
        }
        ApplyAutoPanDepth(channel, depth);
        break;
      }
      case SequenceOp::kDisableVibrato:
        DisableVibrato(channel);
        break;
      case SequenceOp::kDisableTremolo:
        DisableTremolo(channel);
        break;
      case SequenceOp::kDisableAutoPan:
        DisableAutoPan(channel);
        break;
      default:
        return false;
    }
    return true;
  }

  bool SelectInstrument(std::int32_t value) {
    if (!std::in_range<std::uint16_t>(value)) return false;
    auto& channel = state_.channel;
    const auto index =
        std::in_range<std::uint8_t>(value)
            ? ResolveInstrument(channel.kind, channel.effect_voice_mask,
                                static_cast<std::uint8_t>(value))
            : value;
    const auto instrument = Instrument(index);
    if (!instrument) return false;
    ApplyChannelInstrument(channel, static_cast<std::uint16_t>(index),
                           *instrument, false);
    return true;
  }

  bool SelectPatch(std::int32_t value) {
    if (!program_.music || program_.music->patches.empty()) return true;
    const auto patch = static_cast<std::uint32_t>(value);
    if (patch >= program_.music->patches.size()) return false;
    auto& channel = state_.channel;
    if (program_.music->patches[patch].empty()) {
      channel.voice.volume_scale = 0;
      channel.update_flags &= ~kPatchKeymapActive;
      return true;
    }
    channel.keymap_offset = patch;
    channel.update_flags =
        (channel.update_flags & ~kInstrumentFlags) | kPatchKeymapActive;
    channel.key = detail::kUnsetKey;
    return true;
  }

  std::int32_t ResolveInstrument(ChannelKind kind, std::int32_t mask,
                                 std::uint8_t instrument) override {
    return kind == ChannelKind::kMusic
               ? ResolveMusicInstrument(state_.layer.status_flags, instrument)
               : ResolveSoundEffectInstrument(mask, instrument);
  }

  std::optional<Samples::InstrumentRecord> Instrument(
      std::int32_t index) override {
    return host_.Instrument(index);
  }

  // The byte adapter's patch offsets are not part of this program.
  PatchEntry FindPatch(std::uint8_t) override { return {}; }
  bool HasPatchKeymap(std::uint32_t) override { return false; }
  bool HasDrumKeymap() override {
    return program_.music && !program_.music->drums.empty();
  }
  bool HasLfoWaveform(std::uint8_t shape) override {
    return host_.HasLfoWaveform(shape);
  }

  std::uint32_t& ModeMask(ChannelKind kind, VoiceMode mode) {
    const bool music = kind == ChannelKind::kMusic;
    if (mode == VoiceMode::kNoise) {
      return music ? state_.layer.noise_channels
                   : state_.scheduler.noise_voices;
    }
    if (mode == VoiceMode::kFrequencyModulation) {
      return music ? state_.layer.fm_channels : state_.scheduler.fm_voices;
    }
    return music ? state_.layer.reverb_channels
                 : state_.scheduler.reverb_voices;
  }

  void SetVoiceMode(ChannelKind kind, VoiceMode mode, std::uint32_t bits,
                    bool enabled) override {
    auto& mask = ModeMask(kind, mode);
    mask = enabled ? mask | bits : mask & ~bits;
  }

  std::uint16_t NoiseClock(ChannelKind kind) override {
    return kind == ChannelKind::kMusic ? state_.layer.noise_clock
                                       : state_.scheduler.noise_clock;
  }
  void SetNoiseClock(ChannelKind kind, std::uint16_t clock) override {
    if (kind == ChannelKind::kMusic) {
      state_.layer.noise_clock = clock;
    } else {
      state_.scheduler.noise_clock = clock;
    }
  }
  void RequestVoiceUpdate(std::uint32_t flags) override {
    state_.driver_update_flags |= flags;
  }

  StepState& state_;
  NoteHost& host_;
  std::uint32_t bit_;
  const SequenceProgram& program_;
  std::uint32_t& loops_;
  EffectIdentity& effect_;
};
}  // namespace

void ExecuteSequenceStep(StepState& state, NoteHost& host,
                         std::uint32_t channel_bit,
                         const Core::SequenceProgram& program,
                         std::uint32_t& music_loops_remaining,
                         EffectIdentity& effect) {
  SequencePlayer(state, host, channel_bit, program, music_loops_remaining,
                 effect)
      .Run();
}
}  // namespace VS::Audio::Seq
