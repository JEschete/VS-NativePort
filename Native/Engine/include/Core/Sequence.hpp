#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace VS::Core {
// These are operations, not source opcode numbers. An explicit duration
// replaces pending note timing; an ordinary duration is the fallback.
enum class SequenceOp {
  kNote,
  kTie,
  kRest,
  kTimedNote,
  kTimedTie,
  kTimedRest,
  kFinish,
  kInstrument,
  kNextLength,
  kBalance,
  kBend,
  kOctave,
  kOctaveUp,
  kOctaveDown,
  kVolume,
  kSlideVolume,
  kPan,
  kSlidePan,
  kNoiseClock,
  kOffsetNoiseClock,
  kAttackRate,
  kDecayRate,
  kSustainLevel,
  kDecayAndSustain,
  kSustainRate,
  kReleaseRate,
  kResetEnvelope,
  kVibrato,
  kVibratoDepth,
  kDisableVibrato,
  kTremolo,
  kTremoloDepth,
  kDisableTremolo,
  kSustainCurve,
  kAutoPan,
  kAutoPanDepth,
  kDisableAutoPan,
  kTranspose,
  kAddTranspose,
  kReverbOn,
  kReverbOff,
  kNoiseOn,
  kNoiseOff,
  kFmOn,
  kFmOff,
  kBeginLoop,
  kRepeat,
  kRepeatForever,
  kResetEffects,
  kLegato,
  kEndHeldLookahead,
  kFineTune,
  kAddFineTune,
  kFixedLengthOffset,
  kSlideVibrato,
  kSlideTremolo,
  kSlideAutoPan,
  kRandomPitch,
  kResetRandomPitch,
  kTempo,
  kSlideTempo,
  kReverbDepth,
  kSlideReverb,
  kDrums,
  kJump,
  kJumpAtThreshold,
  kJumpOnPass,
  kExitOnPass,
  kCall,
  kReturn,
  kPatch,
  kTimerDivisors,
  kTimerCount,
  kFinishOnReplacement,
};

inline constexpr auto kNoSequenceTarget = std::dynamic_extent;

struct SequenceEvent {
  SequenceOp op = SequenceOp::kFinish;
  // Semitone within octave, signed channel level or operation-specific value.
  // Pan is relative to centre; volume, balance and depths are whole levels.
  std::int32_t value = 0;
  std::uint16_t ticks = 0;
  // Upper timer divisor, sustain level, or oscillator delay (music) /
  // initial depth (effects). Zero effect depth means keep the current depth.
  std::uint16_t secondary = 0;
  std::uint8_t waveform = 0;
  bool absolute = false;
  std::size_t target = kNoSequenceTarget;

  bool operator==(const SequenceEvent&) const = default;
};

struct SequenceEnvelope {
  std::uint8_t attack_rate = 0;
  std::uint8_t sustain_rate = 0;
  std::uint8_t sustain_mode = 0;
  std::uint8_t release_rate = 0;
  bool operator==(const SequenceEnvelope&) const = default;
};

struct SequenceZone {
  std::uint8_t instrument = 0;
  std::uint8_t low_key = 0;
  std::uint8_t high_key = 0;
  SequenceEnvelope envelope;
  std::uint8_t volume_scale = 0;
  bool operator==(const SequenceZone&) const = default;
};

struct SequenceDrum {
  std::uint8_t instrument = 0;
  std::uint8_t note = 0;
  SequenceEnvelope envelope;
  std::uint8_t volume_scale = 0;
  std::uint8_t pan = 0;
  bool reverb = false;
  bool operator==(const SequenceDrum&) const = default;
};

struct SequenceMusic {
  std::uint16_t sequence_id = 0;
  std::uint16_t reverb_mode = 0;
  std::uint32_t sample_bank = 0;
  std::uint32_t keyed = 0;
  std::uint32_t allocated = 0;
  std::uint32_t resume_key_on = 0;
  std::uint32_t push_release = 0;
  std::vector<std::vector<SequenceZone>> patches;
  std::vector<SequenceDrum> drums;
  bool operator==(const SequenceMusic&) const = default;
};

struct SequencePair {
  std::size_t first = kNoSequenceTarget;
  std::size_t second = kNoSequenceTarget;
  bool operator==(const SequencePair&) const = default;
};

struct SequenceSound {
  std::uint16_t sample_bank = 0;
  bool uses_tags = false;
  std::vector<SequencePair> pairs;
  bool operator==(const SequenceSound&) const = default;
};

// All positions name events, including shared subroutines and loop bodies.
// Music tracks are indexed by channel; effects by the caller's sound number.
struct SequenceProgram {
  std::optional<SequenceMusic> music;
  std::vector<std::size_t> channels;
  std::vector<std::optional<SequenceSound>> sounds;
  std::vector<SequenceEvent> events;
  bool operator==(const SequenceProgram&) const = default;
};
}  // namespace VS::Core
