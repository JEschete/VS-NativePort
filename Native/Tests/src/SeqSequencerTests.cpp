#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Audio/Cutscene/Stream.hpp"
#include "Audio/Driver/SoundDriver.hpp"
#include "Audio/MixControl.hpp"
#include "Audio/Mixer/VoiceMixer.hpp"
#include "Audio/Seq/Channel.hpp"
#include "Audio/Seq/Sequencer.hpp"
#include "Audio/SeqChannelCommands.hpp"
#include "Audio/SeqMusicSequenceLive.hpp"
#include "Audio/SeqRecordsLive.hpp"
#include "Audio/SeqSequencer.hpp"
#include "Audio/SeqSequencerLive.hpp"
#include "Audio/SequenceSlots.hpp"
#include "Audio/SfxChannelGroups.hpp"
#include "Audio/SfxLive.hpp"
#include "Audio/SoundBanksLive.hpp"
#include "Audio/SoundEffectBank.hpp"
#include "Audio/SoundEffectPrograms.hpp"
#include "Audio/SoundEffects/SoundEffects.hpp"
#include "Audio/SoundPlaybackLive.hpp"
#include "Audio/VoiceMixerLive.hpp"
#include "Audio/VoiceOutput.hpp"
#include "Content/AudioSequence.hpp"
#include "Content/AudioSequenceImport.hpp"
#include "Content/EmbeddedAudio.hpp"
#include "Content/JsonText.hpp"
#include "Content/ModuleData.hpp"
#include "Core/Memory/Heap.hpp"
#include "Core/Memory/HeapLive.hpp"
#include "Menu/GameClearLifecycleLiveFixture.hpp"
#include "TestSupport/ModelFixtures.hpp"
#include "TestSupport/ScratchDataRoot.hpp"

namespace {
namespace Seq = VS::Audio::Seq;
using Seq::ChannelGroup;
using Seq::CommandOutcome;
using Seq::PlaybackRefusal;
using Seq::StepRefusal;
using VS::Audio::Samples::InstrumentRecord;

constexpr std::uint32_t kChannelBit = 0x2;
constexpr std::uint8_t kEndOfTrack = 0xA0;
// A command the fake host runs by returning to the start of the program.
constexpr std::uint8_t kRewindOpcode = 0xC8;

using ExtendedLengths = std::array<std::uint8_t, Seq::kExtendedOpcodeCount>;
using NoteLengths = std::array<std::uint16_t, Seq::kNoteLengthCount>;
using Semitones = std::array<std::uint32_t, Seq::kSemitoneCount>;
using PitchOffsets = std::array<std::uint8_t, Seq::kRandomPitchOffsetCount>;

constexpr Semitones SemitoneTable() {
  Semitones table{};
  for (std::size_t i = 0; i < table.size(); ++i) {
    table[i] = 0x1000 + static_cast<std::uint32_t>(i) * 0x100;
  }
  return table;
}

constexpr std::array<std::uint8_t, Seq::kOpcodeCount> kOpcodeLengths{};
constexpr ExtendedLengths kExtendedOpcodeLengths{};
constexpr NoteLengths kNoteLengths{192, 96, 48, 24, 12, 6, 3, 32, 16, 8, 4, 0};
constexpr Semitones kSemitones = SemitoneTable();
constexpr std::array<std::int8_t, 16> kNoteRemaps{};
constexpr PitchOffsets kRandomPitchOffsets{};

// Runs the step over `program` with zeroed opcode lengths, so every command
// is one byte, and records every command and refusal.
class FakeStepHost final : public Seq::StepHost {
 public:
  explicit FakeStepHost(Seq::ProgramData program) : program_(program) {}

  Seq::ProgramData Program() override { return program_; }
  const Seq::SequencerTables& Tables() override { return tables_; }

  CommandOutcome RunCommand(Seq::StepState& state, std::uint8_t opcode,
                            std::uint32_t /*channel_bit*/) override {
    commands.push_back(opcode);
    if (opcode == kEndOfTrack) return CommandOutcome::kRan;
    if (opcode == kRewindOpcode) state.program.counter = 0;
    return outcome;
  }

  CommandOutcome RunExtendedCommand(Seq::StepState& /*state*/,
                                    std::uint8_t opcode,
                                    std::uint32_t /*channel_bit*/) override {
    extended_commands.push_back(opcode);
    return CommandOutcome::kRan;
  }

  std::optional<InstrumentRecord> Instrument(std::int32_t /*index*/) override {
    return instrument;
  }
  std::span<const std::uint8_t> ChannelKeymap() override { return {}; }
  std::span<const std::uint8_t> DrumKeymap() override { return {}; }
  bool HasLfoWaveform(std::uint16_t /*shape*/) override { return true; }
  void Refuse(StepRefusal refusal) override { refusals.push_back(refusal); }

  CommandOutcome outcome = CommandOutcome::kRan;
  std::optional<InstrumentRecord> instrument;
  std::vector<std::uint8_t> commands;
  std::vector<std::uint8_t> extended_commands;
  std::vector<StepRefusal> refusals;

 private:
  Seq::ProgramData program_;
  Seq::SequencerTables tables_{kOpcodeLengths, kExtendedOpcodeLengths,
                               kNoteLengths,   kSemitones,
                               kNoteRemaps,    kRandomPitchOffsets};
};

Seq::StepState AtCounter(std::uint32_t counter) {
  Seq::StepState state;
  state.program.counter = counter;
  return state;
}

using Refusals = std::vector<StepRefusal>;
using Commands = std::vector<std::uint8_t>;

class NativeNoteHost final : public Seq::NoteHost {
 public:
  const Seq::SequencerTables& Tables() override { return tables_; }
  std::optional<InstrumentRecord> Instrument(std::int32_t index) override {
    instrument_requests.push_back(index);
    return instrument;
  }
  std::span<const std::uint8_t> ChannelKeymap() override { return {}; }
  std::span<const std::uint8_t> DrumKeymap() override { return {}; }
  bool HasLfoWaveform(std::uint16_t /*shape*/) override { return true; }
  void Refuse(StepRefusal refusal) override { refusals.push_back(refusal); }

  std::optional<InstrumentRecord> instrument =
      InstrumentRecord{0, 0, 0, 60, 0, 0};
  std::vector<std::int32_t> instrument_requests;
  Refusals refusals;

 private:
  Seq::SequencerTables tables_{{},         {},          kNoteLengths,
                               kSemitones, kNoteRemaps, kRandomPitchOffsets};
};
}  // namespace

TEST_CASE("Resolved notes play without a byte program or command host",
          "[audio-seq-control][native-sound-notes][audio]") {
  NativeNoteHost host;
  Seq::StepState state;
  state.channel.kind = VS::Audio::Driver::ChannelKind::kSoundEffect;
  state.channel.octave = 9;
  state.program.counter = std::size_t{1} << 33;
  const Seq::ProgramState program = state.program;
  constexpr auto kEffectBit = 1U << Seq::kFirstEffectVoice;
  Seq::ExecuteResolvedNote(state, host, kEffectBit,
                           {Seq::NoteKind::kNote, 72, 1000},
                           Seq::NoteKind::kRest);
  CHECK(state.channel.key == 72);
  CHECK(state.channel.pitch_base == 0x2000);
  CHECK(state.channel.note_length == 1000);
  CHECK(state.channel.gate_length == 998);
  CHECK(state.scheduler.pending_key_on == kEffectBit);
  CHECK(state.scheduler.keyed_voices == kEffectBit);
  CHECK(state.program == program);
  CHECK(host.refusals.empty());
}

TEST_CASE("Resolved instrument indices beyond source bytes reach note playback",
          "[audio-seq-control][native-sound-instruments][audio]") {
  NativeNoteHost host;
  const InstrumentRecord instrument{0x2000, 0x3000, 0, 60, 0x00FF, 0x5FC4};
  host.instrument = instrument;
  Seq::StepState state;
  state.channel.kind = VS::Audio::Driver::ChannelKind::kSoundEffect;
  state.channel.update_flags = Seq::kInstrumentFlags;
  Seq::ApplyChannelInstrument(state.channel, 500, instrument, false);
  constexpr auto kEffectBit = 1U << Seq::kFirstEffectVoice;
  Seq::ExecuteResolvedNote(state, host, kEffectBit,
                           {Seq::NoteKind::kNote, 72, 1000},
                           Seq::NoteKind::kRest);
  CHECK(host.instrument_requests == std::vector<std::int32_t>{500});
  CHECK(state.channel.instrument_index == 500);
  CHECK(state.channel.pitch_base == 0x2000);
  CHECK(state.channel.voice.sample_start == instrument.sample_start);
  CHECK(state.channel.voice.adsr_lower == instrument.adsr_lower);
  CHECK(state.scheduler.pending_key_on == kEffectBit);
  CHECK(host.refusals.empty());
}

TEST_CASE("Resolved ties keep their note and held gate without retriggering",
          "[audio-seq-control][native-sound-notes][audio]") {
  NativeNoteHost host;
  Seq::StepState state;
  state.channel.key = 60;
  state.channel.pitch_base = 0x1000;
  state.channel.play_modes = Seq::kLegatoPlay;
  Seq::ExecuteResolvedNote(state, host, kChannelBit,
                           {Seq::NoteKind::kTie, 0, 32767},
                           Seq::NoteKind::kTie);
  CHECK(state.channel.key == 60);
  CHECK(state.channel.pitch_base == 0x1000);
  CHECK(state.channel.note_length == 32767);
  CHECK(state.channel.gate_length == 32767);
  CHECK(state.channel.play_modes == 3);
  CHECK(state.layer.pending_key_on == 0);
  CHECK(host.refusals.empty());
}

TEST_CASE("Resolved rests clear modulation and release an assigned music note",
          "[audio-seq-control][native-sound-notes][audio]") {
  NativeNoteHost host;
  Seq::StepState state;
  state.assigned_voice = 4;
  state.layer.active_notes = kChannelBit | 1;
  state.channel.portamento_steps = 500;
  state.channel.vibrato_pitch = 3;
  state.channel.tremolo_volume = 4;
  state.channel.play_modes = 2;
  Seq::ExecuteResolvedNote(state, host, kChannelBit,
                           {Seq::NoteKind::kRest, 0, 300}, Seq::NoteKind::kEnd);
  CHECK(std::pair(state.channel.note_length, state.channel.gate_length) ==
        std::pair<std::uint16_t, std::uint16_t>{300, 298});
  CHECK(state.channel.portamento_steps == 0);
  CHECK(std::pair(state.channel.vibrato_pitch, state.channel.tremolo_volume) ==
        std::pair<std::int16_t, std::int16_t>{0, 0});
  CHECK(state.channel.play_modes == 0);
  CHECK(state.layer.active_notes == 1);
  CHECK(state.layer.pending_key_off == static_cast<std::int32_t>(kChannelBit));
  CHECK(host.refusals.empty());
}

TEST_CASE("Resolved notes start extended pitch bends through the note core",
          "[audio-seq-control][native-sound-notes][audio]") {
  NativeNoteHost host;
  Seq::StepState state;
  CHECK(Seq::ArmPitchBend(state.channel, 1000, 12) ==
        Seq::CommandStatus::kApplied);
  Seq::ExecuteResolvedNote(state, host, kChannelBit,
                           {Seq::NoteKind::kNote, 60, 1000},
                           Seq::NoteKind::kEnd);
  CHECK(state.channel.pitch_base == 0x1000);
  CHECK(state.channel.key == 72);
  CHECK(state.channel.pitch_bend_target == 0);
  CHECK(state.pitch_slide.ticks_left == 1000);
  CHECK(state.pitch_slide.step == 268435);
  CHECK(host.refusals.empty());
}

TEST_CASE("Resolved note input refusal preserves all step state",
          "[audio-seq-control][native-sound-notes][audio]") {
  struct InvalidNote {
    Seq::ResolvedNote note;
    Seq::NoteKind next;
    StepRefusal refusal;
  };
  constexpr std::array<InvalidNote, 4> kInvalid{{
      {{Seq::NoteKind::kEnd, 0, 1},
       Seq::NoteKind::kEnd,
       StepRefusal::kInvalidNoteKind},
      {{Seq::NoteKind::kNote, 60, 0},
       Seq::NoteKind::kEnd,
       StepRefusal::kNoteDurationOutOfRange},
      {{Seq::NoteKind::kRest, 0, 32768},
       Seq::NoteKind::kEnd,
       StepRefusal::kNoteDurationOutOfRange},
      {{Seq::NoteKind::kTie, 0, 65535},
       Seq::NoteKind::kEnd,
       StepRefusal::kNoteDurationOutOfRange},
  }};
  for (const auto& input : kInvalid) {
    NativeNoteHost host;
    Seq::StepState state;
    state.channel.volume = 1234;
    state.layer.active_notes = kChannelBit;
    const Seq::StepState before = state;
    Seq::ExecuteResolvedNote(state, host, kChannelBit, input.note, input.next);
    CHECK(state == before);
    CHECK(host.refusals == Refusals{input.refusal});
  }
}

TEST_CASE("Source and resolved notes share state and resource refusals",
          "[audio-seq-control][native-sound-notes][audio]") {
  const std::array<std::uint8_t, 2> program{0x00, 0x8F};
  for (const bool available : {true, false}) {
    CAPTURE(available);
    NativeNoteHost native_host;
    if (!available) native_host.instrument.reset();
    FakeStepHost source_host(program);
    source_host.instrument = native_host.instrument;
    Seq::StepState source = AtCounter(0);
    source.channel.octave = 5;
    Seq::StepState native = source;
    Seq::ExecuteChannelStep(source, source_host, kChannelBit);
    Seq::ExecuteResolvedNote(native, native_host, kChannelBit,
                             {Seq::NoteKind::kNote, 60, 192},
                             Seq::NoteKind::kRest);
    CHECK(native.channel == source.channel);
    CHECK(native.pitch_slide == source.pitch_slide);
    CHECK(native.layer == source.layer);
    CHECK(native.scheduler == source.scheduler);
    CHECK(native.driver_update_flags == source.driver_update_flags);
    CHECK(native_host.refusals == source_host.refusals);
  }
}

TEST_CASE("Instrument lookups move bank instruments to their sample bank",
          "[audio-seq-control][audio]") {
  CHECK(Seq::ResolveSoundEffectInstrument(2, 0x80) == 0xA0);
  CHECK(Seq::ResolveSoundEffectInstrument(4, 0x9F) == 0xDF);
  CHECK(Seq::ResolveSoundEffectInstrument(6, 0x85) == 0xA5);
  CHECK(Seq::ResolveMusicInstrument(0x40, 0x40) == 0x60);
  CHECK(Seq::ResolveMusicInstrument(0x40, 0x7F) == 0x9F);
}

TEST_CASE("Instrument lookups keep instruments outside a bank's range",
          "[audio-seq-control][audio]") {
  CHECK(Seq::ResolveSoundEffectInstrument(0, 0x80) == 0x80);
  CHECK(Seq::ResolveSoundEffectInstrument(2, 0xA0) == 0xA0);
  CHECK(Seq::ResolveSoundEffectInstrument(2, -1) == -1);
  CHECK(Seq::ResolveMusicInstrument(0x40, 0x80) == 0x80);
  CHECK(Seq::ResolveMusicInstrument(0x40, 0x3F) == 0x3F);
  CHECK(Seq::ResolveMusicInstrument(0, 0x50) == 0x50);
}

TEST_CASE("Note pitches shift by octaves from the instrument's root note",
          "[audio-seq-control][audio]") {
  const InstrumentRecord instrument{0, 0, 0, 60, 0, 0};
  const auto pitch = [&instrument](std::int32_t note, std::int16_t fine_tune) {
    return Seq::CalculateNotePitch(kSemitones, instrument,
                                   {note, fine_tune, 0x700});
  };
  CHECK(pitch(60, 0) == Seq::NotePitch{0x1000, 7});
  CHECK(pitch(72, 0) == Seq::NotePitch{0x2000, 0xE});
  CHECK(pitch(59, 0) == Seq::NotePitch{0xD80, 3});
  CHECK(pitch(61, 0) == Seq::NotePitch{0x1100, 7});
  // A shift of 32 or more octaves acts as the SPU's five-bit shift amount
  // up, and halves to nothing down.
  CHECK(pitch(60 + 12 * 33, 0) == Seq::NotePitch{0x2000, 0xE});
  CHECK(pitch(-1000, 0) == Seq::NotePitch{0, 0});
  CHECK(pitch(60, 0x40) == Seq::NotePitch{0x1000, 0x800});
  CHECK(pitch(60, -0x40) == Seq::NotePitch{0x1000, -0x400});
}

TEST_CASE("Instrument fine tune scales the semitone pitch",
          "[audio-seq-control][audio]") {
  const Seq::PitchRequest request{60, 0, 0};
  CHECK(Seq::CalculateNotePitch(kSemitones, {0, 0, 0x10, 60, 0, 0}, request)
            .pitch == 0x1002);
  CHECK(Seq::CalculateNotePitch(kSemitones, {0, 0, -256, 60, 0, 0}, request)
            .pitch == 0xFF0);
}

TEST_CASE("Selecting an instrument copies its sample and envelope",
          "[audio-seq-control][audio]") {
  Seq::ChannelState channel;
  channel.voice.dirty_flags = 1;
  Seq::SelectChannelInstrument(channel, 0x61,
                               {0x4000, 0x4100, 3, 60, 0x8F00, 0x1234});
  CHECK(channel.instrument_index == 0x61);
  CHECK(channel.voice == Seq::VoiceState{1 | Seq::kInstrumentDirty, 0x4000,
                                         0x4100, 0x8F00, 0x1234, 0});
}

TEST_CASE("A channel step refuses opcodes outside the sequence and finishes",
          "[audio-seq-control][audio]") {
  const std::array<std::uint8_t, 2> program{0x10, 0xF0};
  FakeStepHost host(program);
  Seq::StepState state = AtCounter(2);
  Seq::ExecuteChannelStep(state, host, kChannelBit);
  CHECK(host.refusals == Refusals{StepRefusal::kOpcodeOutside});
  CHECK(host.commands == Commands{kEndOfTrack});
  CHECK(state.program.counter == 2);
  CHECK(state.program.step_counter == 0);
  CHECK(state.layer.pending_key_off == static_cast<std::int32_t>(kChannelBit));

  // A timed note whose length byte lies past the end keeps its counter.
  FakeStepHost timed(program);
  state = AtCounter(1);
  Seq::ExecuteChannelStep(state, timed, kChannelBit);
  CHECK(timed.refusals == Refusals{StepRefusal::kOperandsOutside});
  CHECK(timed.commands == Commands{kEndOfTrack});
  CHECK(state.program.counter == 1);
}

TEST_CASE("A channel step refuses an extended opcode without its operand",
          "[audio-seq-control][audio]") {
  const std::array<std::uint8_t, 1> trailing{0xFE};
  FakeStepHost truncated(trailing);
  Seq::StepState state = AtCounter(0);
  Seq::ExecuteChannelStep(state, truncated, kChannelBit);
  CHECK(truncated.refusals == Refusals{StepRefusal::kOperandsOutside});
  CHECK(state.program.counter == 0);
}

TEST_CASE("A channel step refuses extended opcodes it cannot run",
          "[audio-seq-control][audio]") {
  const std::array<std::uint8_t, 2> unknown{0xFE, 0x20};
  FakeStepHost unknown_host(unknown);
  Seq::StepState state = AtCounter(0);
  Seq::ExecuteChannelStep(state, unknown_host, kChannelBit);
  CHECK(unknown_host.refusals == Refusals{StepRefusal::kUnknownExtendedOpcode});
  CHECK(unknown_host.extended_commands.empty());
  CHECK(unknown_host.commands == Commands{kEndOfTrack});
  CHECK(state.program.counter == 0);
}

TEST_CASE("A channel step runs known extended opcodes after their prefix",
          "[audio-seq-control][audio]") {
  const std::array<std::uint8_t, 3> known{0xFE, 0x06, kEndOfTrack};
  FakeStepHost known_host(known);
  Seq::StepState state = AtCounter(0);
  Seq::ExecuteChannelStep(state, known_host, kChannelBit);
  CHECK(known_host.refusals.empty());
  CHECK(known_host.extended_commands == Commands{0x06});
  CHECK(known_host.commands == Commands{kEndOfTrack});
  CHECK(state.program.counter == 3);
  CHECK(state.program.step_counter == 2);
}

TEST_CASE("A refused or missing command finishes the channel",
          "[audio-seq-control][audio]") {
  const std::array<std::uint8_t, 2> program{0xC0, 0x10};
  for (const auto& [outcome, refusal] :
       {std::pair(CommandOutcome::kRefused, StepRefusal::kCommandRefused),
        std::pair(CommandOutcome::kMissing, StepRefusal::kCommandMissing)}) {
    FakeStepHost host(program);
    host.outcome = outcome;
    Seq::StepState state = AtCounter(0);
    Seq::ExecuteChannelStep(state, host, kChannelBit);
    CHECK(host.refusals == Refusals{refusal});
    CHECK(host.commands == Commands{0xC0, kEndOfTrack});
    CHECK(state.layer.pending_key_off ==
          static_cast<std::int32_t>(kChannelBit));
  }
}

TEST_CASE("A channel that never reaches a note stops at the command limit",
          "[audio-seq-control][audio]") {
  const std::array<std::uint8_t, 1> program{kRewindOpcode};
  FakeStepHost host(program);
  Seq::StepState state = AtCounter(0);
  Seq::ExecuteChannelStep(state, host, kChannelBit);
  CHECK(host.refusals == Refusals{StepRefusal::kCommandLimit});
  CHECK(host.commands.size() == 0x10001U);
  CHECK(host.commands.back() == kEndOfTrack);
}

TEST_CASE("Track stops and stopping endless loops end the track",
          "[audio-seq-control][audio]") {
  const std::array<std::uint8_t, 1> stop{0xFF};
  FakeStepHost stop_host(stop);
  Seq::StepState state = AtCounter(0);
  Seq::ExecuteChannelStep(state, stop_host, kChannelBit);
  CHECK(stop_host.commands == Commands{kEndOfTrack});
  CHECK(stop_host.refusals.empty());

  const std::array<std::uint8_t, 1> endless{0xCA};
  FakeStepHost endless_host(endless);
  state = AtCounter(0);
  state.channel.update_flags = Seq::kStopAtEndlessLoop;
  Seq::ExecuteChannelStep(state, endless_host, kChannelBit);
  CHECK(endless_host.commands == Commands{kEndOfTrack});
  CHECK(state.scheduler.pending_key_off == kChannelBit);
  CHECK(state.program.counter == 1);
}

TEST_CASE("A timed rest takes its length operand and silences the channel",
          "[audio-seq-control][audio]") {
  const std::array<std::uint8_t, 3> program{0xFD, 0x30, 0x05};
  FakeStepHost host(program);
  Seq::StepState state = AtCounter(0);
  state.channel.gate_length = 0x10;
  state.channel.play_modes = 2;
  state.layer.active_notes = kChannelBit | 1;
  Seq::ExecuteChannelStep(state, host, kChannelBit);
  CHECK(host.refusals.empty());
  CHECK(host.commands.empty());
  CHECK(state.program.counter == 2);
  CHECK(state.program.step_counter == 1);
  CHECK(state.channel.note_length == 0x30);
  CHECK(state.channel.gate_length == 0x0E);
  CHECK(state.channel.stored_note_length == 0x30);
  CHECK(state.channel.play_modes == 0);
  CHECK(state.layer.active_notes == 1);
}

TEST_CASE("Resolved fixed timing overrides a source note duration",
          "[audio-seq-control][native-sound-pitch][audio]") {
  const std::array<std::uint8_t, 3> program{0xFD, 0x30, 0x05};
  FakeStepHost host(program);
  Seq::StepState state = AtCounter(0);
  CHECK(Seq::ApplyFixedNoteLength(state.channel, 1000) ==
        Seq::CommandStatus::kApplied);
  Seq::ExecuteChannelStep(state, host, kChannelBit);
  CHECK(state.channel.note_length == 1000);
  CHECK(state.channel.gate_length == 998);
  CHECK(state.channel.stored_note_length == 1000);
  CHECK(state.program.counter == 2);
  CHECK(host.refusals.empty());
}

TEST_CASE("The next-note lookahead follows jumps inside the sequence",
          "[audio-seq-control][audio]") {
  const std::array<std::uint8_t, 6> jump{0xFE, 0x06, 0x03, 0x00, 0x11, 0x22};
  FakeStepHost jump_host(jump);
  Seq::StepState state = AtCounter(0);
  CHECK(Seq::PeekNextNote(state, jump_host) == 0x22);
  CHECK(jump_host.refusals.empty());
}

TEST_CASE("The next-note lookahead refuses jumps outside or to themselves",
          "[audio-seq-control][audio]") {
  Seq::StepState state = AtCounter(0);
  const std::array<std::uint8_t, 4> outside{0xFE, 0x06, 0x10, 0x00};
  FakeStepHost outside_host(outside);
  CHECK(Seq::PeekNextNote(state, outside_host) == kEndOfTrack);
  CHECK(outside_host.refusals == Refusals{StepRefusal::kLookaheadFailed});

  const std::array<std::uint8_t, 4> self{0xFE, 0x06, 0xFE, 0xFF};
  FakeStepHost self_host(self);
  CHECK(Seq::PeekNextNote(state, self_host) == kEndOfTrack);
  CHECK(self_host.refusals == Refusals{StepRefusal::kLookaheadFailed});
}

TEST_CASE("The next-note lookahead ends at endless loops",
          "[audio-seq-control][audio]") {
  const std::array<std::uint8_t, 1> endless{0xCA};
  FakeStepHost endless_host(endless);
  Seq::StepState state = AtCounter(0);
  state.program.loop_starts[0] = 0;
  CHECK(Seq::PeekNextNote(state, endless_host) == kEndOfTrack);
  CHECK(endless_host.refusals == Refusals{StepRefusal::kLookaheadFailed});
  FakeStepHost stopping_host(endless);
  state.channel.update_flags = Seq::kStopAtEndlessLoop;
  CHECK(Seq::PeekNextNote(state, stopping_host) == kEndOfTrack);
  CHECK(stopping_host.refusals.empty());
}

namespace {
// Records the driver effects of a tick; channel timers and effect slides are
// plain arrays.
class FakePlaybackHost : public Seq::PlaybackHost {
 public:
  std::int32_t ReadTimer() override {
    return timer_reads[timer_index++ % timer_reads.size()];
  }
  void ReleasePendingVoices(Seq::PlaybackState& /*state*/) override {
    ++released;
  }
  void DetachSecondaryLayer(Seq::PlaybackState& state) override {
    state.secondary.reset();
  }
  void PromoteSecondaryLayer(Seq::PlaybackState& state) override {
    state.active = *state.secondary;
    state.secondary.reset();
  }
  void StartPendingMusic(Seq::PlaybackState& state) override {
    state.music_pending = false;
  }
  void CommitVoices(Seq::PlaybackState& /*state*/) override { ++committed; }
  Seq::ChannelTimers Timers(ChannelGroup group, std::size_t index) override {
    return group == ChannelGroup::kSoundEffects ? effect_timers.at(index)
                                                : music_timers.at(index);
  }
  void SetTimers(ChannelGroup group, std::size_t index,
                 const Seq::ChannelTimers& timers) override {
    (group == ChannelGroup::kSoundEffects ? effect_timers.at(index)
                                          : music_timers.at(index)) = timers;
  }
  void StepChannel(Seq::PlaybackState& /*state*/, ChannelGroup group,
                   std::size_t index) override {
    stepped.emplace_back(group, index);
  }
  void UpdateChannelSlides(Seq::PlaybackState& /*state*/,
                           ChannelGroup /*group*/,
                           std::size_t /*index*/) override {}
  void ActivatePrimaryLayer(Seq::PlaybackState& /*state*/) override {}
  void InvalidateMusicVolumes(Seq::PlaybackState& /*state*/,
                              ChannelGroup /*group*/) override {}
  void MarkMusicPitchDirty() override { ++pitch_marks; }
  Seq::EffectSlides EffectSlidesOf(std::size_t index) override {
    ++effect_slide_reads;
    return effect_slides.at(index);
  }
  void SetEffectSlides(std::size_t index,
                       const Seq::EffectSlides& slides) override {
    effect_slides.at(index) = slides;
  }
  void WriteDiscVolume(Seq::PlaybackState& /*state*/) override {
    ++disc_writes;
  }
  void UpdateCutsceneStream(Seq::PlaybackState& /*state*/) override {}
  void FinishTick(Seq::PlaybackState& /*state*/) override { ++finished; }
  void Refuse(PlaybackRefusal refusal) override { refusals.push_back(refusal); }

  std::vector<std::int32_t> timer_reads{0};
  std::size_t timer_index = 0;
  std::array<Seq::ChannelTimers, Seq::kMusicChannelCount> music_timers{};
  std::array<Seq::ChannelTimers, Seq::kEffectChannelCount> effect_timers{};
  std::array<Seq::EffectSlides, Seq::kEffectChannelCount> effect_slides{};
  std::vector<std::pair<ChannelGroup, std::size_t>> stepped;
  std::vector<PlaybackRefusal> refusals;
  int released = 0;
  int committed = 0;
  int pitch_marks = 0;
  int effect_slide_reads = 0;
  int disc_writes = 0;
  int finished = 0;
};

using PlaybackRefusals = std::vector<PlaybackRefusal>;

// Use the production clock, command and slide handlers. The fake sink
// observes control ticks before device-specific voice allocation.
class TrackClock final : public FakePlaybackHost {
 public:
  Seq::ChannelTimers Timers(ChannelGroup group, std::size_t index) override {
    auto& channel = Channel(group, index);
    return {channel.note_length, channel.gate_length, channel.priority,
            channel.effect_tags};
  }
  void SetTimers(ChannelGroup group, std::size_t index,
                 const Seq::ChannelTimers& timers) override {
    auto& channel = Channel(group, index);
    channel.note_length = timers.note_length;
    channel.gate_length = timers.gate_length;
    channel.priority = timers.priority;
  }
  void StepChannel(Seq::PlaybackState& state, ChannelGroup group,
                   std::size_t index) override {
    Bind(state);
    Seq::LiveExecuteChannelStep(&Channel(group, index),
                                std::bit_cast<int>(Bit(group, index)));
    Capture(state);
    stepped.emplace_back(group, index);
  }
  void UpdateChannelSlides(Seq::PlaybackState& state, ChannelGroup group,
                           std::size_t index) override {
    Bind(state);
    auto& channel = Channel(group, index);
    VS::Audio::Mixer::LiveUpdateChannelSlidesAndDelays(
        &channel, Bit(group, index), Seq::LiveChannelKind(channel));
    Capture(state);
  }
  static VS::Audio::SeqChannel& Channel(ChannelGroup group, std::size_t index) {
    return group == ChannelGroup::kMusic
               ? std::span(Seq::musicChannels)[index]
               : std::span(VS::Audio::SoundEffects::channels)[index];
  }
  static void Capture(Seq::PlaybackState& state) {
    state.active = Seq::LoadMusicLayer(*Seq::activeMusicConfig);
    state.scheduler = Seq::LoadVoiceScheduler(VS::Audio::Mixer::voiceScheduler);
    state.driver_update_flags = VS::Audio::Driver::controlLatches.update_flags;
    state.music_loops_remaining = Seq::musicLoopsRemaining;
  }

 private:
  static void Bind(const Seq::PlaybackState& state) {
    Seq::StoreMusicLayer(*Seq::activeMusicConfig, state.active);
    Seq::StoreVoiceScheduler(VS::Audio::Mixer::voiceScheduler, state.scheduler);
    VS::Audio::Driver::controlLatches.update_flags = state.driver_update_flags;
    Seq::randomPitchPhase = state.random_pitch_phase;
    Seq::musicLoopsRemaining = state.music_loops_remaining;
  }
  static unsigned Bit(ChannelGroup group, std::size_t index) {
    return 1U << (index +
                  (group == ChannelGroup::kMusic ? 0 : Seq::kFirstEffectVoice));
  }
};

void LoadTrackTables() {
  const auto bytes =
      VS::test_support::ReadTestFile("Native\\data\\disc\\SLUS_010.40");
  const std::span image(reinterpret_cast<const unsigned char*>(bytes.data()),
                        bytes.size());
  const std::array<void*, 7> tables{Seq::kOpcodeLengths,
                                    Seq::kExtendedOpcodeLengths,
                                    Seq::kNoteLengths,
                                    Seq::kSemitonePitches,
                                    Seq::kRandomPitchOffsets,
                                    Seq::kNoteRemapTables,
                                    VS::Content::residentLfoSamples};
  const auto entries = VS::Content::ModuleDataEntries();
  for (const auto target : tables) {
    const auto it = std::ranges::find(entries, target,
                                      &VS::Content::ModuleDataEntry::target);
    REQUIRE(it != entries.end());
    REQUIRE(VS::Content::CopyModuleDataEntry(*it, image));
  }
  const auto pointers = VS::Content::ModulePointerTables();
  const auto table = std::ranges::find_if(pointers, [](const auto& entry) {
    return entry.sample_source != nullptr;
  });
  REQUIRE(table != pointers.end());
  REQUIRE(VS::Content::RelocateModulePointerTable(
      *table, image, VS::Content::ModuleSymbols()));
}

struct TrackTick {
  Seq::PlaybackState driver;
  std::vector<Seq::ChannelState> channels;
  std::size_t steps = 0;
};

void CheckTrackTick(const TrackTick& reference, const TrackTick& actual) {
  REQUIRE(actual.steps == reference.steps);
  REQUIRE(actual.driver == reference.driver);
  REQUIRE(actual.channels.size() == reference.channels.size());
  for (std::size_t i = 0; i < reference.channels.size(); ++i) {
    if (actual.channels[i] != reference.channels[i]) {
      CAPTURE(i, actual.channels[i].note_length,
              reference.channels[i].note_length);
      FAIL("channel control fields diverged");
    }
  }
}

void CompareTicks(std::vector<TrackTick>& reference, ChannelGroup group,
                  bool typed) {
  TrackClock host;
  Seq::PlaybackState driver;
  TrackClock::Capture(driver);
  const std::size_t count = group == ChannelGroup::kMusic
                                ? Seq::kMusicChannelCount
                                : Seq::kEffectChannelCount;
  const auto refused = Seq::LiveRefusalCount();
  for (std::size_t tick = 0; tick < 1024; ++tick) {
    Seq::TickPlayback(driver, host);
    TrackTick snapshot{driver, {}, host.stepped.size()};
    snapshot.channels.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
      snapshot.channels.push_back(
          Seq::LoadChannelState(TrackClock::Channel(group, i)));
    }
    if (typed) {
      CAPTURE(tick);
      CheckTrackTick(reference.at(tick), snapshot);
    } else {
      reference.push_back(std::move(snapshot));
    }
  }
  REQUIRE_FALSE(host.stepped.empty());
  CHECK(host.refusals.empty());
  CHECK(Seq::LiveRefusalCount() == refused);
}

void CompareMusic(std::string_view source) {
  std::vector<TrackTick> reference;
  auto bytes = VS::test_support::ReadTestFile(
      std::filesystem::path("Native\\data\\disc") / source);
  Seq::ProgramMemoryRegistration registered(std::as_bytes(std::span(bytes)));
  for (bool typed : {false, true}) {
    CAPTURE(source, typed);
    auto fixture = std::make_unique<game_clear_live_tests::Fixture>();
    LoadTrackTables();
    if (typed) {
      auto score =
          VS::test_support::Required(VS::Content::LoadAudioSequenceForSource(
              *VS::Content::DataStore::Get(), source));
      Seq::LiveStartMusicProgram(score);
    } else {
      Seq::LiveLoadMusicSequence(
          reinterpret_cast<VS::Audio::AkaoSequenceFile*>(bytes.data()));
    }
    CompareTicks(reference, ChannelGroup::kMusic, typed);
  }
}

void StartBank(const void* handle, unsigned sound, bool typed) {
  namespace audio = VS::Audio;
  const auto before = Seq::LiveRefusalCount();
  audio::Mixer::voiceScheduler.effect_tempo = 0x40000000;
  audio::LivePlayBankSfxCentered(audio::kSharedEffectTags, handle, sound);
  REQUIRE(audio::Mixer::voiceScheduler.active_voices != 0);
  CHECK(Seq::LiveRefusalCount() == before);
  if (typed) {
    REQUIRE(std::ranges::any_of(
        audio::LiveSequences().effects,
        [](const auto& cursor) { return cursor.owner != nullptr; }));
  }
}

void CompareBank(std::string_view source, unsigned sound) {
  std::vector<TrackTick> reference;
  auto bytes = VS::test_support::ReadTestFile(
      std::filesystem::path("Native\\data\\disc") / source);
  Seq::ProgramMemoryRegistration registered(std::as_bytes(std::span(bytes)));
  for (bool typed : {false, true}) {
    CAPTURE(source, sound, typed);
    auto fixture = std::make_unique<game_clear_live_tests::Fixture>();
    LoadTrackTables();
    if (typed) {
      auto cue =
          VS::test_support::Required(VS::Content::LoadAudioSequenceForSource(
              *VS::Content::DataStore::Get(), source));
      const VS::Audio::SoundEffectBank bank(std::move(cue));
      StartBank(bank.Handle(), sound, typed);
    } else {
      StartBank(bytes.data(), sound, typed);
    }
    CompareTicks(reference, ChannelGroup::kSoundEffects, typed);
  }
}

void CompareShared(unsigned sound) {
  namespace audio = VS::Audio;
  constexpr auto kSource = "SE/EFFECT00.DAT";
  auto bytes =
      VS::test_support::ReadTestFile("Native\\data\\disc\\SE\\EFFECT00.DAT");
  Seq::ProgramMemoryRegistration registered(std::as_bytes(std::span(bytes)));
  audio::Playback::ScopedLiveEffectTables restore({});
  std::vector<TrackTick> reference;
  for (bool typed : {false, true}) {
    CAPTURE(sound, typed);
    auto fixture = std::make_unique<game_clear_live_tests::Fixture>();
    LoadTrackTables();
    if (typed) {
      audio::Playback::BindLiveEffectTables({});
      audio::LiveSequences().shared =
          VS::test_support::Required(VS::Content::LoadAudioSequenceForSource(
              *VS::Content::DataStore::Get(), kSource));
    } else {
      REQUIRE(audio::Playback::LiveBindSoundEffectPrograms(bytes.data()) == 0);
    }
    audio::Mixer::voiceScheduler.effect_tempo = 0x40000000;
    CHECK(audio::Playback::LiveSharedEffectUsesTags(sound) == (sound == 21));
    REQUIRE(audio::Playback::LivePlaySoundEffect(sound, 1, 128, 127) != -1);
    REQUIRE(audio::Mixer::voiceScheduler.active_voices != 0);
    CompareTicks(reference, ChannelGroup::kSoundEffects, typed);
  }
}

struct SoundEdit {
  std::string_view name;
  std::size_t event;
  int before;
  int after;
};

VS::Content::EmbeddedAudio EditedSound(const SoundEdit& edit) {
  namespace content = VS::Content;
  using VS::test_support::Required;
  const auto id = std::format("sequence.sfx.{}", edit.name);
  std::filesystem::path root("Native\\data");
  if (edit.name.starts_with("room.")) {
    root /= "rooms";
    root /= edit.name.substr(5, edit.name.find(".sound-") - 5);
  }
  const auto read = content::DirectoryFileReader(root);
  const auto original = Required(content::ReadEmbeddedAudio(read, id));
  const auto bytes = Required(content::RebuildEmbeddedAudio(read, original));
  const auto kind = edit.name.starts_with("model.")
                        ? content::SequenceSource::kBank
                        : content::SequenceSource::kEffect;
  CHECK(Required(content::ImportAudioSequence(bytes, kind, id)).sequence ==
        *original.sequence);
  const auto path = content::EmbeddedAudioPath(id);
  const auto source = read(path);
  if (!source) FAIL("missing embedded cue");
  auto doc = Required(content::ParseJsonText(*source, id));
  auto& event = doc.at("tracks").at(0).at("events").at(edit.event);
  auto& field = event.at(event.at("op") == "octave" ? "octave" : "ticks");
  REQUIRE(field == edit.before);
  field = edit.after;
  const auto text = content::FormatJsonText(doc);
  const auto data = std::as_bytes(std::span(text));
  const std::vector files{content::ImageFile{path, {data.begin(), data.end()}}};
  return Required(
      content::ReadEmbeddedAudio(content::FileListReader(files), id));
}

constexpr auto kFirstPair = VS::Audio::SoundEffects::kLastPairChannel;
constexpr auto kPairBit = 1U << (Seq::kFirstEffectVoice + kFirstPair);

void PlayEdit(const SoundEdit& edit) {
  namespace audio = VS::Audio;
  const auto sound = EditedSound(edit);
  const auto& cue = sound.sequence;
  const auto& sounds = cue->program.sounds;
  const auto start = std::ranges::find_if(
      sounds, [](const auto& item) { return item.has_value(); });
  if (start == sounds.end()) FAIL("empty sound bank");
  std::optional<audio::SoundEffectBank> bank;
  if (edit.name.starts_with("model.")) {
    bank.emplace(cue);
    bank->PlayCentered(audio::kSharedEffectTags,
                       static_cast<unsigned>(start - sounds.begin()));
  } else {
    const std::array<std::optional<VS::Content::EmbeddedAudio>, 2> entries{
        std::nullopt, sound};
    bank.emplace(entries);
    bank->PlayCentered(audio::kSharedEffectTags, 1);
  }
  REQUIRE(audio::LiveSequences().effects.at(kFirstPair).owner == cue);
  auto& channel = audio::SoundEffects::channels[kFirstPair];
  channel.note_length = 0;
  Seq::LiveExecuteChannelStep(&channel, kPairBit);
  const auto op = cue->program.events.at(edit.event).op;
  CHECK((op == VS::Core::SequenceOp::kOctave
             ? channel.octave
             : channel.note_length) == edit.after);
}
}  // namespace

TEST_CASE("Embedded track edits reach the live channel without source layouts",
          "[sequence-embedded-edits][extract]") {
  constexpr auto kEdits = std::to_array<SoundEdit>({
      {"model.character.untitled-123", 1, 7, 6},
      {"model.character.dragon-zombie", 3, 2, 3},
      {"model.character.untitled-160", 2, 3, 4},
      {"model.character.crimson-blade", 0, 1, 4},
      {"model.character.untitled-166", 0, 1, 5},
      {"effect.rot-breath.sound-2", 2, 3, 4},
      {"effect.tail-attack-2.sound-1", 4, 3, 2},
      {"effect.tail-attack.sound-1", 4, 3, 4},
      {"effect.fire-breath.sound-2", 0, 24, 12},
      {"effect.searing-breath.sound-2", 1, 3, 2},
      {"room.untitled-023.sound-1", 4, 1, 2},
      {"room.torture-without-end.sound-1", 4, 1, 3},
      {"room.corridor-of-tales.sound-1", 2, 5, 4},
      {"room.crossroads-of-rest.sound-1", 2, 5, 3},
      {"room.the-body-fragile-yields.sound-1", 2, 5, 6},
      {"model.archetype.nothing-5", 1, 6, 5},
      {"model.archetype.nothing-6", 2, 4, 5},
      {"model.archetype.nothing-7", 1, 5, 6},
      {"model.archetype.nothing-3", 1, 4, 3},
  });
  game_clear_live_tests::SavedModuleData restore;
  LoadTrackTables();
  for (const auto& edit : kEdits) {
    CAPTURE(edit.name);
    auto fixture = std::make_unique<game_clear_live_tests::Fixture>();
    const auto before = Seq::LiveRefusalCount();
    PlayEdit(edit);
    CHECK(Seq::LiveRefusalCount() == before);
  }
}

TEST_CASE("Shared menu effects keep original selectors and ticks",
          "[sequence-sfx-live][extract]") {
  CompareShared(1);
  CompareShared(21);
}

namespace {
void CheckLongEffect(const VS::Audio::SoundEffectBank& bank) {
  namespace audio = VS::Audio;
  auto& channel = audio::SoundEffects::channels[kFirstPair];
  channel.note_length = 0;
  Seq::LiveExecuteChannelStep(&channel, kPairBit);
  CHECK(channel.note_length == 960);
  CHECK(channel.program_counter == nullptr);
  CHECK(audio::LiveSequences().effects.at(kFirstPair).position.counter ==
        70001);
  bank.FadeVolume(audio::kSharedEffectTags, 1, {.target = 40, .ticks = 17});
  CHECK(channel.effect_volume_slide_length == 17);
}
}  // namespace

TEST_CASE("Native sound voices retain long tracks through fades and pause",
          "[sequence-sfx-live][extract]") {
  namespace audio = VS::Audio;
  using Op = VS::Core::SequenceOp;
  auto fixture = std::make_unique<game_clear_live_tests::Fixture>();
  auto cue = std::make_shared<VS::Content::AudioSequence>();
  cue->id = "sequence.sfx.long";
  cue->program.sounds = {std::nullopt,
                         VS::Core::SequenceSound{.pairs = {{.first = 70000}}}};
  cue->program.events.resize(70002);
  cue->program.events[70000] = {.op = Op::kRest, .ticks = 960};
  const audio::SoundEffectBank bank(cue);
  const auto& cursor = audio::LiveSequences().effects.at(kFirstPair);
  SECTION("addressed fade and stop") {
    bank.PlayCentered(audio::kSharedEffectTags, 1);
    REQUIRE(cursor.owner == cue);
    CheckLongEffect(bank);
  }
  SECTION("stop a paused voice") {
    audio::Cutscene::streamState.control_flags = audio::Mixer::kEffectsPaused;
    bank.PlayCentered(audio::kSharedEffectTags, 1);
    REQUIRE(cursor.owner == cue);
    CHECK((audio::Mixer::voiceScheduler.paused_effect_voices & kPairBit) != 0);
  }
  bank.Stop(audio::kSharedEffectTags, 1);
  CHECK_FALSE(cursor.owner);
}

TEST_CASE(
    "Native bank pairs retain the original control ticks after bank release",
    "[sequence-sfx-live][extract]") {
  CompareBank("SE/SEP00002.DAT", 4);
  CompareBank("SE/SEP00053.DAT", 3);
  CompareBank("SE/SEP00054.DAT", 1);
  CompareBank("SE/SEP00037.DAT", 1);
}

namespace {
void SelectLoadedSoundBank() {
  namespace audio = VS::Audio;
  CHECK(audio::LivePollSfxBankLoads() == audio::kLoadInFlight);
  audio::AdvanceSequenceLoads();
  audio::AdvanceSequenceLoads();
  REQUIRE(audio::LivePollSfxBankLoads() == audio::kLoadIdle);
  REQUIRE(audio::LiveSelectSfxBankSlot(1) == 1);
}

void LoadMusicPair() {
  namespace audio = VS::Audio;
  Seq::primaryMusicConfig = {};
  Seq::activeMusicConfig = &Seq::primaryMusicConfig;
  REQUIRE(audio::LiveLoadMusicSlot(128, 1) == 1);
  REQUIRE(audio::LiveLoadMusicSlot(131, 2) == 2);
  audio::AdvanceSequenceLoads();
  audio::AdvanceSequenceLoads();
  REQUIRE(audio::LivePlayMusicSlot(1, 127, 0) != 0);
}
}  // namespace

TEST_CASE(
    "Native effect slots keep tag selection and release pending program owners",
    "[sequence-sfx-live][extract]") {
  namespace audio = VS::Audio;
  auto fixture = std::make_unique<game_clear_live_tests::Fixture>();
  auto& slots = audio::LiveSequences();
  game_clear_live_tests::SavedGlobals<audio::nextSfxChannelGroupFF000> saved;
  audio::nextSfxChannelGroupFF000 = audio::EffectTagCursors{}.group_ff000;
  REQUIRE(audio::LiveLoadSfxBankSlot(37, 1) == 1);
  const std::weak_ptr<const VS::Content::AudioSequence> life =
      slots.banks.at(0).owner;
  CHECK_FALSE(life.expired());
  SelectLoadedSoundBank();
  audio::LivePlaySfxCentered(audio::kSfxBankEffectTags, 1);
  CHECK(audio::Mixer::voiceScheduler.active_voices != 0);
  CHECK(audio::SoundEffects::channels[kFirstPair].effect_tags ==
        audio::EffectTagCursors{}.group_ff000);
  REQUIRE(audio::LiveFreeSfxBankSlot(1) == 1);
  CHECK(life.expired());
}

TEST_CASE(
    "Native music matches original driver and channel controls every tick",
    "[sequence-ticks][extract]") {
  for (const auto source :
       {"MUSIC/MUSIC000.DAT", "MUSIC/MUSIC017.DAT", "MUSIC/MUSIC024.DAT",
        "MUSIC/MUSIC114.DAT", "MUSIC/MUSIC128.DAT"}) {
    CompareMusic(source);
  }
}

TEST_CASE(
    "Native music cursor survives the slot and switches with its saved layer",
    "[sequence-ticks][extract]") {
  namespace audio = VS::Audio;
  auto fixture = std::make_unique<game_clear_live_tests::Fixture>();
  LoadMusicPair();
  auto& slots = audio::LiveSequences();
  const auto first = slots.music[0].owner;
  REQUIRE(slots.playing[0].owner == first);
  const auto position = slots.playing[0].position;
  audio::LiveSaveMusicPlaybackState();
  REQUIRE(slots.saved[0].owner == first);
  REQUIRE(audio::LivePlayMusicSlot(2, 127, 0) != 0);
  REQUIRE(slots.playing[0].owner == slots.music[1].owner);
  REQUIRE(audio::LivePlayMusicSlot(1, 127, 0) != 0);
  CHECK(slots.playing[0].owner == first);
  CHECK(slots.playing[0].position == position);
}

TEST_CASE("A live native cue can exceed both source duration and branch fields",
          "[sequence-ticks][extract]") {
  namespace audio = VS::Audio;
  using Op = VS::Core::SequenceOp;
  auto fixture = std::make_unique<game_clear_live_tests::Fixture>();
  auto cue = std::make_shared<VS::Content::AudioSequence>();
  cue->id = "sequence.music.long-rest";
  auto& program = cue->program;
  program.music.emplace();
  program.channels = {0};
  program.events.resize(70002);
  program.events[0] = {.op = Op::kCall, .target = 70000};
  program.events[70000] = {.op = Op::kRest, .ticks = 960};
  program.events[70001] = {.op = Op::kReturn};
  std::weak_ptr<const VS::Content::AudioSequence> life = cue;
  Seq::LiveStartMusicProgram(cue);
  cue.reset();
  auto& channel = Seq::musicChannels[0];
  channel.note_length = 0;
  Seq::LiveExecuteChannelStep(&channel, 1);
  CHECK(channel.note_length == 960);
  CHECK(channel.program_counter == nullptr);
  CHECK(audio::LiveSequences().playing[0].position.counter == 70001);
  CHECK_FALSE(life.expired());
  Seq::LiveExecuteChannelStep(&channel, 1);
  CHECK(life.expired());
  CHECK(fixture->music.active_channels == 0);
}

TEST_CASE("Global slides step the disc volume and the music pitch",
          "[audio-seq-control][audio]") {
  FakePlaybackHost host;
  Seq::PlaybackState state;
  state.random_pitch_phase = 0xFF;
  state.disc_volume = {0x100000, 0x8000, 2};
  state.music_pitch_scale = {0xFF8000, 0x8000, 1};
  Seq::UpdateGlobalSlides(state, host);
  CHECK(state.random_pitch_phase == 0);
  CHECK(state.disc_volume == Seq::LevelSlide{0x108000, 0x8000, 1});
  CHECK(host.disc_writes == 1);
  CHECK(state.music_pitch_scale.value == 0x1000000);
  CHECK(host.pitch_marks == 1);
}

TEST_CASE("Global slides step only the sound-effect channels' levels",
          "[audio-seq-control][audio]") {
  FakePlaybackHost host;
  Seq::PlaybackState state;
  state.scheduler.active_voices = 0x1001;
  host.effect_slides[0].volume_length = 1;
  host.effect_slides[0].volume_step = 0x100;
  Seq::UpdateGlobalSlides(state, host);
  // Voice 0 names no sound-effect channel; the original walks it forever.
  CHECK(host.refusals ==
        PlaybackRefusals{PlaybackRefusal::kEffectVoiceOutsideChannels});
  CHECK(host.effect_slide_reads == 1);
  CHECK(host.effect_slides[0].volume == 0x100);
  CHECK(host.effect_slides[0].dirty_flags == Seq::kVolumeDirty);
}

TEST_CASE("A music tick steps channels whose note ends",
          "[audio-seq-control][audio]") {
  FakePlaybackHost host;
  Seq::PlaybackState state;
  state.active.active_channels = 0x6;
  state.active.tempo = static_cast<std::int32_t>(0xFFFF0000U);
  state.active.tick_accumulator = 1;
  host.music_timers[1] = {1, 5, 0, 0};
  host.music_timers[2] = {4, 1, 0, 0};
  CHECK(Seq::UpdateMusicSequence(state, host, ChannelGroup::kMusic) == 0x6);
  CHECK(state.active.tick_accumulator == 0);
  CHECK(host.stepped == std::vector<std::pair<ChannelGroup, std::size_t>>{
                            {ChannelGroup::kMusic, 1}});
  CHECK(host.music_timers[2].note_length == 3);
  CHECK(state.active.pending_key_off == 0x4);
  CHECK(host.refusals.empty());
}

TEST_CASE("Resolved note timing expires after a thousand effect ticks",
          "[audio-seq-control][native-sound-pitch][audio]") {
  Seq::ChannelState channel;
  CHECK(Seq::ApplyNextNoteLength(channel, 1000) ==
        Seq::CommandStatus::kApplied);
  FakePlaybackHost host;
  host.effect_timers[0] = {channel.note_length, channel.gate_length, 0, 0};
  Seq::PlaybackState state;
  state.scheduler.active_voices = 1U << Seq::kFirstEffectVoice;
  constexpr int kForceStreamTick = 4;
  state.stream_control_flags = kForceStreamTick;
  CHECK(host.effect_timers[0].note_length == 1000);
  for (int tick = 0; tick < 999; ++tick) {
    Seq::TickPlayback(state, host);
  }
  CHECK(host.effect_timers[0].note_length == 1);
  CHECK(host.stepped.empty());
  Seq::TickPlayback(state, host);
  CHECK(host.effect_timers[0].note_length == 0);
  CHECK(host.stepped == std::vector<std::pair<ChannelGroup, std::size_t>>{
                            {ChannelGroup::kSoundEffects, 0}});
  CHECK(host.refusals.empty());
}

TEST_CASE("Skipping track loops is bounded when the timer never ends one",
          "[audio-seq-control][audio]") {
  FakePlaybackHost host;
  Seq::PlaybackState state;
  state.active.tempo = 0x10000;
  state.active.tick_accumulator = 0xFFFF;
  state.active.timer_lower = 1;
  state.active.timer_upper = 1;
  state.music_loops_remaining = 3;
  Seq::UpdateMusicSequence(state, host, ChannelGroup::kMusic);
  CHECK(state.active.timer_top == 3);
  CHECK(state.music_loops_remaining == 0);
  CHECK(host.refusals.empty());

  state.active.tick_accumulator = 0xFFFF;
  state.active.timer_lower = 0;
  state.music_loops_remaining = 2;
  Seq::UpdateMusicSequence(state, host, ChannelGroup::kMusic);
  CHECK(host.refusals ==
        PlaybackRefusals{PlaybackRefusal::kLoopFastForwardLimit});
  CHECK(state.music_loops_remaining == 2);

  // The secondary layer's tick needs a secondary layer.
  CHECK(Seq::UpdateMusicSequence(state, host, ChannelGroup::kSecondaryMusic) ==
        0);
  CHECK(host.refusals.back() == PlaybackRefusal::kSecondaryLayerMissing);
}

TEST_CASE("A driver tick records its cost and refuses a missing layer",
          "[audio-seq-control][audio]") {
  FakePlaybackHost host;
  host.timer_reads = {100, 50};
  Seq::PlaybackState state;
  state.tick_counter = 3;
  state.recent_tick_costs = {1, 2, 3, 4};
  CHECK(Seq::TickPlayback(state, host) == 0x44E8 - 50);
  CHECK(state.tick_counter == 4);
  CHECK(state.random_pitch_phase == 1);
  CHECK(state.recent_tick_costs ==
        std::array<std::int32_t, 4>{2, 3, 4, 0x44E8 - 50});
  CHECK(state.recent_tick_cost_total == 9 + 0x44E8 - 50);
  CHECK(host.finished == 1);
  CHECK(host.refusals.empty());

  // A silenced secondary layer that is missing is refused, not read.
  state.control_latches = 0x100;
  host.timer_index = 0;
  Seq::TickPlayback(state, host);
  CHECK(host.refusals ==
        PlaybackRefusals{PlaybackRefusal::kSecondaryLayerMissing});
  CHECK(host.finished == 2);
}

namespace {
using OpcodeHandler = VS::Audio::SeqOpcodeHandler;

int trackEndCalls = 0;

void RecordTrackEnd(VS::Audio::SeqChannel* /*channel*/, int /*channel_bit*/) {
  ++trackEndCalls;
}

// A music channel stepping a program in a live game heap block, over saved
// and restored sequencer, mixer and driver state. The track end handler
// only counts its calls.
struct LiveStepFixture {
  VS::Audio::MusicConfig* saved_config = VS::Audio::Seq::activeMusicConfig;
  VS::Audio::MusicConfig* saved_secondary =
      VS::Audio::Seq::secondaryMusicConfig;
  VS::Audio::VoiceScheduler saved_scheduler = VS::Audio::Mixer::voiceScheduler;
  VS::Audio::DriverFlags saved_latches = VS::Audio::Driver::controlLatches;
  OpcodeHandler saved_track_end = VS::Audio::Seq::kOpcodeHandlers[0];
  alignas(VS::Core::Memory::kHeapUnitBytes) std::array<std::byte, 256> arena{};
  VS::Core::Memory::ScopedLiveGameHeap heap{arena};
  VS::Audio::MusicConfig config{};
  VS::Audio::SeqChannel channel{};
  std::span<std::uint8_t> block;

  LiveStepFixture() {
    VS::Audio::Seq::activeMusicConfig = &config;
    VS::Audio::Seq::secondaryMusicConfig = nullptr;
    VS::Audio::Mixer::voiceScheduler = {};
    VS::Audio::Driver::controlLatches = {};
    VS::Audio::Seq::kOpcodeHandlers[0] = &RecordTrackEnd;
    trackEndCalls = 0;
    auto* const data =
        static_cast<std::uint8_t*>(VS::Core::Memory::AllocateLiveFromLowEnd(8));
    REQUIRE(data != nullptr);
    block = {data, VS::Core::Memory::LivePayloadCapacity(data).value()};
    config.sequence_base = reinterpret_cast<std::uintptr_t>(data);
    channel.program_counter = At(0);
  }

  ~LiveStepFixture() {
    VS::Audio::Seq::kOpcodeHandlers[0] = saved_track_end;
    VS::Audio::Seq::activeMusicConfig = saved_config;
    VS::Audio::Seq::secondaryMusicConfig = saved_secondary;
    VS::Audio::Mixer::voiceScheduler = saved_scheduler;
    VS::Audio::Driver::controlLatches = saved_latches;
  }

  LiveStepFixture(const LiveStepFixture&) = delete;
  LiveStepFixture& operator=(const LiveStepFixture&) = delete;

  [[nodiscard]] std::uint8_t* At(std::size_t offset) const {
    return block.data() + offset;
  }
};
}  // namespace

TEST_CASE("A live channel step stays inside its program's heap block",
          "[audio-seq-control][audio]") {
  LiveStepFixture fixture;
  fixture.block[0] = 0x8F;
  fixture.block[1] = 0x8F;
  const std::uint64_t refused = Seq::LiveRefusalCount();
  Seq::LiveExecuteChannelStep(&fixture.channel, static_cast<int>(kChannelBit));
  CHECK(fixture.channel.program_counter == fixture.At(1));
  CHECK(fixture.channel.opcode_step_counter == 1);
  CHECK(Seq::LiveRefusalCount() == refused);
  CHECK(trackEndCalls == 0);
}

TEST_CASE("A live channel step at the end of its heap block ends the track",
          "[audio-seq-control][audio]") {
  LiveStepFixture fixture;
  const std::uint64_t refused = Seq::LiveRefusalCount();
  std::uint8_t* const end = fixture.At(fixture.block.size());
  fixture.channel.program_counter = end;
  fixture.channel.opcode_step_counter = 1;
  fixture.config.pending_key_off = 0;
  Seq::LiveExecuteChannelStep(&fixture.channel, static_cast<int>(kChannelBit));
  CHECK(fixture.channel.program_counter == end);
  CHECK(fixture.channel.opcode_step_counter == 1);
  CHECK(trackEndCalls == 1);
  CHECK(fixture.config.pending_key_off == static_cast<int>(kChannelBit));
  CHECK(Seq::LiveRefusalCount() == refused + 1);
  Seq::LiveExecuteChannelStep(nullptr, static_cast<int>(kChannelBit));
  CHECK(Seq::LiveRefusalCount() == refused + 2);
}

TEST_CASE("The live driver tick refuses the active layer as its secondary",
          "[audio-seq-control][audio]") {
  LiveStepFixture fixture;
  VS::Audio::Seq::secondaryMusicConfig = &fixture.config;
  fixture.config.tempo = 0x1234;
  const std::uint64_t refused = Seq::LiveRefusalCount();
  CHECK(Seq::LiveTickPlayback() == 0);
  Seq::LiveUpdateGlobalSlides();
  CHECK(Seq::LiveRefusalCount() == refused + 2);
  CHECK(fixture.config.tempo == 0x1234);
  VS::Audio::Seq::activeMusicConfig = nullptr;
  CHECK(Seq::LiveTickPlayback() == 0);
  CHECK(Seq::LiveRefusalCount() == refused + 3);
}

TEST_CASE("Sequencer functions keep no module bindings",
          "[audio-seq-control][audio]") {
  const auto symbols = VS::Content::ModuleSymbols();
  for (const std::uint32_t address :
       {0x8001924CU, 0x80019614U, 0x80019704U, 0x800199C4U, 0x80019A58U,
        0x80019FC4U, 0x8001A1F4U, 0x8001A22CU, 0x8001A258U, 0x8001A4BCU,
        0x8001A64CU, 0x8001A8D8U, 0x8001B060U, 0x8001B094U, 0x8001B0CCU}) {
    CAPTURE(address);
    CHECK(VS::Content::ResolveModuleAddress(symbols, "SLUS_010.40", address) ==
          nullptr);
  }
}
