#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Audio/SeqChannelCommands.hpp"
#include "Audio/SeqControlCommands.hpp"
#include "Audio/SeqSequencer.hpp"
#include "Audio/SequencePlayer.hpp"
#include "Content/AudioSequence.hpp"
#include "Core/Sequence.hpp"

namespace {
namespace Seq = VS::Audio::Seq;
using Op = VS::Core::SequenceOp;
using Seq::CommandOutcome;
using Seq::StepRefusal;
using VS::Audio::Driver::ChannelKind;
using VS::Core::SequenceProgram;

constexpr std::uint32_t kBit = 1U << Seq::kFirstEffectVoice;

// The source side dispatches only the byte commands exercised below. Both
// players use the same notes and resources, without a live driver or assets.
class Player final : public Seq::StepHost {
 public:
  Player() {
    state.program.counter = 0;
    state.layer.active_channels = kBit;
    state.layer.music_id = 12;
    state.channel.octave = 5;
  }

  void Step(const SequenceProgram& program) {
    Seq::ExecuteSequenceStep(state, *this, kBit, program, loops, effect);
    REQUIRE(byte_reads == 0);
  }

  Seq::ProgramData Program() override {
    ++byte_reads;
    return bytes;
  }
  const Seq::SequencerTables& Tables() override { return tables_; }
  std::optional<VS::Audio::Samples::InstrumentRecord> Instrument(
      std::int32_t index) override {
    return VS::Audio::Samples::InstrumentRecord{
        static_cast<std::uint32_t>(index), 32, 0, 60, 0x8031, 0x2020};
  }
  Seq::ProgramData ChannelKeymap() override {
    ++byte_reads;
    return patch;
  }
  Seq::ProgramData DrumKeymap() override {
    ++byte_reads;
    return drums;
  }
  bool HasLfoWaveform(std::uint16_t shape) override { return shape < 16; }
  void Refuse(StepRefusal refusal) override { refusals.push_back(refusal); }

  CommandOutcome RunCommand(Seq::StepState& current, std::uint8_t opcode,
                            std::uint32_t /*bit*/) override {
    auto& channel = current.channel;
    const auto operands = Program().subspan(current.program.counter);
    switch (opcode) {
      case 0xA0:
        return Control(Seq::FinishChannel);
      case 0xA2:
        return Advance(Seq::SetNextNoteLength(channel, operands));
      case 0xA8:
        return Advance(Seq::SetVolume(channel, operands));
      case 0xA9:
        return Advance(Seq::SlideVolume(channel, operands));
      case 0xAA:
        return Advance(Seq::SetPan(channel, operands));
      case 0xAB:
        return Advance(Seq::SlidePan(channel, operands));
      case 0xC8:
        return Control(Seq::PushLoop);
      case 0xC9:
        return Control(Seq::RepeatLoop);
      case 0xCA:
        return Control(Seq::RepeatLoopForever);
      case 0xCC:
        Seq::EnableLegato(channel);
        return CommandOutcome::kRan;
      case 0xCD:
        return Control(Seq::IgnoreInstruction);
      default:
        return CommandOutcome::kMissing;
    }
  }

  CommandOutcome RunExtendedCommand(Seq::StepState& /*current*/,
                                    std::uint8_t opcode,
                                    std::uint32_t /*bit*/) override {
    switch (opcode) {
      case 0x00:
        return Control(Seq::SetTempo);
      case 0x01:
        return Control(Seq::SlideTempo);
      case 0x02:
        return Control(Seq::SetReverbDepth);
      case 0x03:
        return Control(Seq::SlideReverbDepth);
      case 0x07:
        return Control(Seq::JumpAtThreshold);
      case 0x08:
        return Control(Seq::JumpOnLoopPass);
      case 0x09:
        return Control(Seq::ExitLoopOnPass);
      case 0x0E:
        return Control(Seq::CallRelative);
      case 0x0F:
        return Control(Seq::ReturnFromCall);
      case 0x15:
        return Control(Seq::SetTimerDivisors);
      case 0x16:
        return Control(Seq::SetTimerCount);
      case 0x1F:
        return Control(Seq::FinishChannelOnReplacement);
      default:
        return CommandOutcome::kMissing;
    }
  }

  Seq::StepState state;
  std::uint32_t loops = 4;
  Seq::EffectIdentity effect{123, true};
  std::vector<StepRefusal> refusals;
  std::vector<std::uint8_t> bytes;
  std::vector<std::uint8_t> patch;
  std::vector<std::uint8_t> drums;
  int byte_reads = 0;

 private:
  CommandOutcome Advance(Seq::CommandResult result) {
    state.program.counter += result.consumed;
    return result.status == Seq::CommandStatus::kApplied
               ? CommandOutcome::kRan
               : CommandOutcome::kRefused;
  }

  CommandOutcome Control(Seq::ControlCommand command) {
    Seq::ControlState control{state.program,
                              state.channel.kind,
                              state.channel.update_flags,
                              state.channel.volume,
                              state.channel.pan,
                              effect,
                              state.layer,
                              state.scheduler,
                              state.driver_update_flags,
                              loops};
    if (command(control, Program(), kBit).status !=
        Seq::ControlStatus::kApplied) {
      return CommandOutcome::kRefused;
    }
    state.program = control.program;
    state.channel.update_flags = control.update_flags;
    effect = control.effect;
    state.layer = control.layer;
    state.scheduler = control.scheduler;
    state.driver_update_flags = control.driver_update_flags;
    loops = control.music_loops_remaining;
    return CommandOutcome::kRan;
  }

  static constexpr std::array<std::uint8_t, Seq::kOpcodeCount> kLengths{};
  static constexpr std::array<std::uint8_t, Seq::kExtendedOpcodeCount>
      kExtended{};
  static constexpr std::array<std::uint16_t, Seq::kNoteLengthCount> kDurations{
      192, 96, 48, 24, 12, 6, 3, 32, 16, 8, 4, 0};
  static constexpr std::array<std::uint32_t, Seq::kSemitoneCount> kPitches{
      0x1000, 0x1100, 0x1200, 0x1300, 0x1400, 0x1500,
      0x1600, 0x1700, 0x1800, 0x1900, 0x1A00, 0x1B00};
  static constexpr std::array<std::uint8_t, Seq::kRandomPitchOffsetCount>
      kOffsets{};
  Seq::SequencerTables tables_{kLengths, kExtended, kDurations,
                               kPitches, {},        kOffsets};
};

// Compare everything, translating only positions from event to byte indices.
void CompareStep(Player& source, Player& native, const SequenceProgram& program,
                 std::span<const std::size_t> offsets = {}) {
  Seq::ExecuteChannelStep(source.state, source, kBit);
  native.Step(program);
  auto expected = native.state;
  const auto translate = [offsets](std::size_t& position) {
    if (position == Seq::kOutsideProgram || offsets.empty()) return;
    REQUIRE(position < offsets.size());
    position = offsets[position];
  };
  translate(expected.program.counter);
  translate(expected.program.return_address);
  for (auto& start : expected.program.loop_starts) translate(start);
  CHECK(source.state == expected);
  CHECK(source.loops == native.loops);
  CHECK(source.effect == native.effect);
  REQUIRE(source.refusals.empty());
  REQUIRE(native.refusals.empty());
}

void CheckLoopFinish(const Player& native) {
  CHECK(native.state.program.loop_depth == 0);
  CHECK(native.state.layer.active_channels == 0);
  CHECK(native.state.layer.pending_key_off == kBit);
  CHECK(native.state.layer.music_id == 0);
  CHECK(native.loops == 0);
}

void CheckAuthoredNote(const Seq::ChannelState& channel) {
  CHECK(channel.instrument_index == 500);
  CHECK(channel.voice.sample_start == 500);
  CHECK(channel.key == 59);
  CHECK(channel.pitch_base == 0x1000);
  CHECK(channel.note_length == 32767);
  CHECK(channel.gate_length == 32767);
}

void CheckEffectRouting(const Player& native) {
  const auto& scheduler = native.state.scheduler;
  CHECK(scheduler.noise_clock == 5);
  CHECK(scheduler.noise_voices == kBit);
  CHECK(scheduler.fm_voices == 0);
  CHECK(scheduler.reverb_voices == kBit);
  CHECK(native.state.layer.noise_clock == 0);
  CHECK(native.state.layer.reverb_channels == 0);
  CHECK(native.state.driver_update_flags ==
        (Seq::kNoiseClockUpdate | Seq::kVoiceModeUpdate));
}

void CheckEffectReset(const Player& native) {
  const auto& channel = native.state.channel;
  const auto& scheduler = native.state.scheduler;
  CHECK(channel.tremolo_depth == 0);
  CHECK(scheduler.noise_voices == 0);
  CHECK(scheduler.reverb_voices == 0);
  CHECK(channel.update_flags == 0);
  CHECK(native.refusals.empty());
}

void CheckFixedPatchNote(const Seq::ChannelState& channel) {
  CHECK(channel.keymap_offset == 300);
  CHECK(channel.instrument_index == 9);
  CHECK(channel.update_flags == Seq::kPatchKeymapActive);
  CHECK(channel.note_length == 255);
}

void CheckTakenBranchRefusal(const SequenceProgram& program) {
  Player taken;
  taken.state.layer.jump_threshold = 1;
  taken.Step(program);
  CHECK(taken.refusals == std::vector{StepRefusal::kCommandRefused});
  CHECK(taken.state.layer.active_channels == 0);
  CHECK(taken.state.program.step_counter == 0);
}
}  // namespace

TEST_CASE("Parsed next lengths override a rest or select its fallback at zero",
          "[sequence-player][audio]") {
  for (const int ticks : {0, 8, 960}) {
    CAPTURE(ticks);
    const auto text = std::format(
        R"({{"schema":"vs.audio-sequence","schema_version":1,"id":"sequence.sfx.rest","sounds":[],
             "tracks":[{{"events":[{{"op":"next_length","ticks":{}}},
                                   {{"op":"rest","ticks":3}},{{"op":"finish"}}]}}]}})",
        ticks);
    const auto parsed =
        VS::Content::ParseAudioSequence(std::as_bytes(std::span(text)), "rest");
    if (!parsed) FAIL(parsed.error());
    Player native;
    native.Step(parsed->program);
    CHECK(native.refusals.empty());
    CHECK(native.state.channel.note_length == (ticks == 0 ? 3 : ticks));
  }
}

TEST_CASE("Sequence timing follows the selected threshold and held-play exit",
          "[sequence-player][audio]") {
  SequenceProgram program;
  program.events = {{Op::kNextLength, 0, 21},
                    {Op::kLegato},
                    {Op::kTimedNote, 0, 9},
                    {Op::kEndHeldLookahead},
                    {.op = Op::kJumpAtThreshold, .value = 5, .target = 6},
                    {Op::kTie, 0, 192},
                    {Op::kRest, 0, 192},
                    {Op::kFinish}};
  constexpr std::array<std::size_t, 9> kPositions{0,  2,  3,  5, 6,
                                                  11, 12, 13, 14};
  for (bool take : {false, true}) {
    CAPTURE(take);
    Player native;
    native.state.layer.jump_threshold = take ? 5 : 4;
    Player source = native;
    source.bytes = {0xA2, 21, 0xCC, 0xF0, 9,    0xCD, 0xFE,
                    0x07, 5,  3,    0,    0x84, 0x8F, 0xA0};
    CompareStep(source, native, program, kPositions);
    CHECK(native.state.channel.note_length == 9);
    CHECK(native.state.channel.gate_length == (take ? 19 : 21));
    CHECK(native.state.channel.play_modes == 0);
    source.state.channel.note_length = native.state.channel.note_length = 0;
    CompareStep(source, native, program, kPositions);
    CHECK(native.state.program.counter == (take ? 7 : 6));
  }
}

TEST_CASE("Sequence lookahead distinguishes explicit and ordinary rests",
          "[sequence-player][audio]") {
  for (bool timed : {false, true}) {
    CAPTURE(timed);
    Player native;
    native.state.channel.play_modes = Seq::kLegatoPlay;
    Player source = native;
    source.bytes = {0x00, 0x8F, 0xA0};
    if (timed) source.bytes = {0x00, 0xFD, 192, 0xA0};
    SequenceProgram program;
    program.events = {{Op::kNote, 0, 192},
                      {timed ? Op::kTimedRest : Op::kRest, 0, 192},
                      {Op::kFinish}};
    CompareStep(source, native, program);
    CHECK(native.state.channel.gate_length == (timed ? 192 : 190));
    CHECK(native.state.channel.play_modes == (timed ? 3 : 0));
  }
}

TEST_CASE("Sequence calls and pass exits preserve loop snapshots and finish",
          "[sequence-player][audio]") {
  Player native;
  native.state.channel.play_modes = Seq::kLegatoPlay;
  native.state.layer.allocated_voices = kBit;
  native.state.layer.keyed_voices = kBit;
  native.state.layer.noise_channels = kBit;
  native.state.program.step_counter = 0xFFFE;
  Player source = native;
  source.bytes = {0xC8, 0xFE, 0x0E, 10, 0,    0xFE, 0x09, 2,
                  4,    0,    0xC9, 2,  0xA0, 0x00, 0xFE, 0x0F};
  constexpr std::array<std::size_t, 8> kPositions{0, 1, 5, 10, 12, 13, 14, 16};
  SequenceProgram program;
  program.events = {{Op::kBeginLoop},
                    {.op = Op::kCall, .target = 5},
                    {.op = Op::kExitOnPass, .value = 2, .target = 4},
                    {Op::kRepeat, 2},
                    {Op::kFinish},
                    {Op::kNote, 0, 192},
                    {Op::kReturn}};
  CompareStep(source, native, program, kPositions);
  CHECK(native.state.channel.gate_length == 192);
  CHECK(native.state.program.step_counter == 1);
  source.state.channel.note_length = native.state.channel.note_length = 0;
  CompareStep(source, native, program, kPositions);
  CHECK(native.state.channel.gate_length == 190);
  CHECK(native.state.program.loop_iterations[1] == 1);
  CHECK(native.state.program.step_counter == 1);
  CompareStep(source, native, program, kPositions);
  CheckLoopFinish(native);
}

TEST_CASE("Sequence replacement releases ownership but continues the step",
          "[sequence-player][audio]") {
  Player native;
  native.state.layer.status_flags = Seq::kFinishOnReplacement;
  native.state.channel.play_modes = Seq::kLegatoPlay;
  Player source = native;
  source.bytes = {0x00, 0xFE, 0x1F, 0x84, 0xA0};
  SequenceProgram program;
  program.events = {{Op::kNote, 0, 192},
                    {Op::kFinishOnReplacement},
                    {Op::kTie, 0, 192},
                    {Op::kFinish}};
  constexpr std::array<std::size_t, 5> kPositions{0, 1, 3, 4, 5};
  CompareStep(source, native, program, kPositions);
  CHECK(native.state.channel.play_modes == 3);
  source.state.channel.note_length = native.state.channel.note_length = 0;
  CompareStep(source, native, program, kPositions);
  CHECK(native.state.program.counter == 3);
  CHECK(native.state.layer.active_channels == 0);
  CHECK(native.state.layer.pending_key_off == 0);
  CHECK(native.loops == 0);
}

TEST_CASE("Sequence pass jumps pop only the lookahead's loop stack",
          "[sequence-player][audio]") {
  SequenceProgram program;
  program.events = {
      {Op::kNote, 0, 192}, {.op = Op::kJumpOnPass, .value = 1, .target = 3},
      {Op::kFinish},       {Op::kRepeatForever},
      {Op::kTie, 0, 192},  {Op::kRest, 0, 192},
      {Op::kFinish}};
  Player native;
  native.state.program.loop_depth = 1;
  Player source = native;
  source.bytes = {0x00, 0xFE, 0x08, 1, 3, 0, 0xA0, 0xCA, 0x84, 0x8F, 0xA0};
  constexpr std::array<std::size_t, 8> kPositions{0, 1, 6, 7, 8, 9, 10, 11};
  native.state.program.loop_starts[0] = 4;
  native.state.program.loop_starts[1] = 5;
  source.state.program.loop_starts[0] = kPositions[4];
  source.state.program.loop_starts[1] = kPositions[5];
  CompareStep(source, native, program, kPositions);
  CHECK(native.state.channel.gate_length == 192);
  CHECK(native.state.program.loop_depth == 1);
  source.state.channel.note_length = native.state.channel.note_length = 0;
  CompareStep(source, native, program, kPositions);
  CHECK(native.state.program.counter == 6);
  CHECK(native.state.program.loop_iterations[1] == 1);
}

TEST_CASE("Sequence tempo, reverb and channel slides match source arithmetic",
          "[sequence-player][audio]") {
  Player native;
  native.state.layer.timer_lower_count = 5;
  native.state.layer.timer_upper_count = 3;
  Player source = native;
  source.bytes = {0xA8, 0x85, 0xA9, 0,    50,   0xAA, 0xC0, 0xAB, 5,    0xB0,
                  0xFE, 0,    0,    0xE0, 0xFE, 1,    0,    0,    0x10, 0xFE,
                  2,    0,    0xA0, 0xFE, 3,    4,    0,    0x30, 0xFE, 0x15,
                  2,    3,    0xFE, 0x16, 0x34, 0x12, 0x8F, 0xA0};
  constexpr std::array<std::size_t, 13> kPositions{0,  2,  5,  7,  10, 14, 19,
                                                   23, 28, 32, 36, 37, 38};
  SequenceProgram program;
  program.events = {{Op::kVolume, -123},
                    {Op::kSlideVolume, 50, 256},
                    {Op::kPan, -64},
                    {Op::kSlidePan, -80, 5},
                    {Op::kTempo, 0xE000},
                    {Op::kSlideTempo, 0x1000, 256},
                    {Op::kReverbDepth, -0x6000},
                    {Op::kSlideReverb, 0x3000, 4},
                    {Op::kTimerDivisors, 2, 0, 3},
                    {Op::kTimerCount, 0x1234},
                    {Op::kRest, 0, 192},
                    {Op::kFinish}};
  CompareStep(source, native, program, kPositions);
  CHECK(native.state.layer.tempo_slide_step == 0x300000);
  CHECK(native.state.layer.reverb_depth_slide_step == 0x02400000);
  CHECK(native.state.channel.pan_slide_step == 0x3000);
  CHECK(native.state.layer.timer_top == 0x1234);
  CHECK(native.state.layer.timer_lower_count == 0);
  CHECK(native.state.layer.timer_upper_count == 0);
}

TEST_CASE("Sequence patches select different zones by approach direction",
          "[sequence-player][audio]") {
  Player native;
  native.state.channel.key = 255;
  native.state.channel.keymap_offset = 1;
  native.state.channel.update_flags =
      Seq::kPatchKeymapActive | Seq::kAttackOverridden;
  native.state.channel.voice.adsr_lower = 0x7300;
  native.state.layer.status_flags = 0x40;
  Player source = native;
  source.bytes = {0x00, 0x58, 0x00, 0xA0};
  source.patch = {0x41, 0, 64, 11, 24, 7, 7, 37, 0x47, 58, 127, 22,
                  33,   3, 3,  41, 0,  0, 0, 0,  0,    0,  0,   0};
  SequenceProgram program;
  auto& music = program.music.emplace();
  music.patches.resize(2);
  music.patches[1] = {{0x41, 0, 64, {11, 24, 7, 7}, 37},
                      {0x47, 58, 127, {22, 33, 3, 3}, 41}};
  program.events = {{Op::kNote, 0, 192},
                    {Op::kNote, 8, 192},
                    {Op::kNote, 0, 192},
                    {Op::kFinish}};
  for (const auto index : {0x61, 0x67, 0x67}) {
    source.state.channel.note_length = native.state.channel.note_length = 0;
    CompareStep(source, native, program);
    CHECK(native.state.channel.instrument_index == index);
    CHECK(native.state.channel.voice.adsr_lower == 0xF331);
  }
}

TEST_CASE("Sequence drum notes use typed pitch, pan, reverb and overrides",
          "[sequence-player][audio]") {
  Player native;
  native.state.channel.octave = 0;
  native.state.channel.update_flags =
      Seq::kDrumKeymapActive | Seq::kReleaseOverridden;
  native.state.channel.voice.adsr_upper = 9;
  native.state.layer.active_notes = kBit;
  Player source = native;
  source.drums = {8, 72, 7, 20, 5, 11, 47, 0x8B};
  source.bytes = {0x00, 0xA0};
  SequenceProgram program;
  program.music.emplace().drums = {{8, 72, {7, 20, 5, 11}, 47, 11, true}};
  program.events = {{Op::kNote, 0, 192}, {Op::kFinish}};
  CompareStep(source, native, program);
  CHECK(native.state.channel.pitch_base == 0x2000);
  CHECK(native.state.channel.pan == 0x4B00);
  CHECK(native.state.layer.reverb_channels == kBit);
  CHECK(native.state.layer.pending_key_off == kBit);
  CHECK((native.state.channel.voice.adsr_upper & 0x1F) == 9);
}

TEST_CASE("Sequence stopping loops clear only the finishing effect identity",
          "[sequence-player][audio]") {
  Player native;
  native.state.channel.kind = ChannelKind::kSoundEffect;
  native.state.channel.update_flags = Seq::kStopAtEndlessLoop;
  native.state.scheduler.active_voices = kBit | 1;
  native.state.scheduler.noise_voices = kBit;
  native.state.scheduler.keyed_voices = kBit;
  native.state.scheduler.pending_key_on = kBit;
  Player source = native;
  source.bytes = {0xCA};
  SequenceProgram program;
  program.events = {{Op::kRepeatForever}};
  CompareStep(source, native, program);
  CHECK(native.state.scheduler.active_voices == 1);
  CHECK(native.state.scheduler.pending_key_off == kBit);
  CHECK(native.state.scheduler.pending_key_on == 0);
  CHECK(native.effect == Seq::EffectIdentity{});
  CHECK(native.loops == 4);
}

TEST_CASE("Authored sequence levels, delays and timing keep their native range",
          "[sequence-player][audio]") {
  SequenceProgram program;
  program.events = {{Op::kInstrument, 500},
                    {Op::kTranspose, -300},
                    {Op::kAddTranspose, 300},
                    {Op::kSlideTempo, 0x7000, 2000},
                    {Op::kSlideReverb, -1024, 1024},
                    {Op::kTremolo, 0, 512, 300, 7},
                    {Op::kVibrato, 0, 300, 500, 6},
                    {Op::kSlideVibrato, 64, 1024, 0, 0, true},
                    {Op::kAutoPan, 0, 600, 0, 3},
                    {Op::kAutoPanDepth, 255},
                    {Op::kBend, -1, 1024},
                    {Op::kNote, 0, 32767},
                    {Op::kTie, 0, 600},
                    {Op::kFinish}};
  Player native;
  native.Step(program);
  const auto& channel = native.state.channel;
  CheckAuthoredNote(channel);
  CHECK(channel.tremolo_delay_left == 300);
  CHECK(channel.vibrato_delay_left == 500);
  CHECK(channel.vibrato_depth_slide_step == 48);
  CHECK(channel.auto_pan_depth == 0x7F80);
  CHECK(native.state.pitch_slide.ticks_left == 1024);
  CHECK(native.state.layer.tempo_slide_length == 2000);
  CHECK(native.state.layer.reverb_depth_slide_length == 1024);
  CHECK(native.refusals.empty());
}

TEST_CASE("Effect sequence modes use the scheduler, retaining optional depths",
          "[sequence-player][audio]") {
  SequenceProgram program;
  program.events = {{Op::kInstrument, 0x80},
                    {Op::kVibrato, 0, 256, 0, 3, true},
                    {Op::kTremolo, 0, 512, 0, 4},
                    {Op::kNoiseClock, 62},
                    {Op::kOffsetNoiseClock, 7},
                    {Op::kNoiseOn},
                    {Op::kFmOn},
                    {Op::kReverbOn},
                    {Op::kNote, 0, 48},
                    {Op::kTremolo, 0, 512, 0, 4, true},
                    {Op::kResetEffects},
                    {Op::kRest, 0, 12},
                    {Op::kFinish}};
  Player native;
  auto& channel = native.state.channel;
  channel.kind = ChannelKind::kSoundEffect;
  channel.effect_voice_mask = 2;
  channel.vibrato_depth = 0x3300;
  channel.tremolo_depth = 0x4400;
  native.Step(program);
  CHECK(channel.instrument_index == 0xA0);
  CHECK(channel.vibrato_depth == 0x8000);
  CHECK(channel.tremolo_depth == 0x4400);
  CheckEffectRouting(native);
  channel.note_length = 0;
  native.Step(program);
  CheckEffectReset(native);
}

TEST_CASE("Sequence keymap switches and signed fixed-length offsets",
          "[sequence-player][audio]") {
  Player native;
  native.state.channel.stored_note_length = 245;
  native.state.channel.update_flags = Seq::kInstrumentFlags;
  native.state.channel.octave = 0;
  SequenceProgram program;
  auto& music = program.music.emplace();
  music.patches.resize(301);
  music.patches[300] = {{9, 0, 127, {7, 20, 5, 11}, 33}};
  music.drums = {{8, 72, {7, 20, 5, 11}, 47, 11, true}};
  program.events = {{Op::kPatch, 300},
                    {Op::kFixedLengthOffset, 20},
                    {Op::kTimedNote, 0, 48},
                    {Op::kDrums},
                    {Op::kFixedLengthOffset, -12},
                    {Op::kNote, 0, 48},
                    {Op::kFixedLengthOffset, 0},
                    {Op::kRest, 0, 512},
                    {Op::kFinish}};
  native.Step(program);
  auto& channel = native.state.channel;
  CheckFixedPatchNote(channel);
  channel.note_length = 0;
  native.Step(program);
  CHECK(channel.update_flags == Seq::kDrumKeymapActive);
  CHECK(channel.instrument_index == 8);
  CHECK(channel.note_length == 243);
  channel.note_length = 0;
  native.Step(program);
  CHECK(channel.note_length == 512);
  CHECK(native.refusals.empty());
}

TEST_CASE("Sequence envelope overrides persist until the instrument reset",
          "[sequence-player][audio]") {
  SequenceProgram program;
  program.events = {{Op::kInstrument, 7},
                    {Op::kAttackRate, 20},
                    {Op::kDecayAndSustain, 7, 0, 11},
                    {Op::kSustainRate, 29},
                    {Op::kSustainCurve, 7},
                    {Op::kReleaseRate, 14},
                    {Op::kTimedTie, 0, 333},
                    {Op::kResetEnvelope},
                    {Op::kRest, 0, 48},
                    {Op::kFinish}};
  Player native;
  auto& channel = native.state.channel;
  native.Step(program);
  CHECK(channel.note_length == 333);
  CHECK(channel.voice.adsr_lower == 0x947B);
  CHECK(channel.voice.adsr_upper == 0xE76E);
  CHECK(channel.update_flags ==
        (Seq::kAttackOverridden | Seq::kSustainOverridden |
         Seq::kReleaseOverridden));
  channel.note_length = 0;
  native.Step(program);
  CHECK(channel.voice.adsr_lower == 0x8031);
  CHECK(channel.voice.adsr_upper == 0x2020);
  CHECK(channel.update_flags == 0);
  CHECK(native.refusals.empty());
}

TEST_CASE("Sequence lookahead and execution have independent bounds",
          "[sequence-player][audio]") {
  SequenceProgram program;
  program.events = {{.op = Op::kJumpAtThreshold, .value = 1},
                    {Op::kRest, 0, 700},
                    {.op = Op::kJump, .target = 2}};
  Player native;
  native.Step(program);
  CHECK(native.state.program.counter == 2);
  CHECK(native.state.channel.note_length == 700);
  CHECK(native.state.layer.active_channels == kBit);
  CHECK(native.refusals == std::vector{StepRefusal::kLookaheadFailed});
  native.Step(program);
  CHECK(native.refusals ==
        std::vector{StepRefusal::kLookaheadFailed, StepRefusal::kCommandLimit});
  CHECK(native.state.layer.active_channels == 0);
  CHECK(native.loops == 0);

  CheckTakenBranchRefusal(program);
}

TEST_CASE("Sequence timing refuses invalid native durations without expansion",
          "[sequence-player][audio]") {
  for (const auto op : {Op::kSlideTempo, Op::kSlideReverb, Op::kSlideAutoPan,
                        Op::kNote, Op::kTimedRest}) {
    CAPTURE(op);
    SequenceProgram program;
    program.events = {{op, 0, 0}, {Op::kFinish}};
    const bool note = op == Op::kNote || op == Op::kTimedRest;
    if (op == Op::kTimedRest) program.events.front().ticks = 32768;
    Player native;
    native.Step(program);
    const auto expected = note ? StepRefusal::kNoteDurationOutOfRange
                               : StepRefusal::kCommandRefused;
    CHECK(native.refusals == std::vector{expected});
    CHECK(native.state.channel.note_length == 0);
    CHECK(native.state.program.step_counter == 0);
    CHECK(native.state.layer.active_channels == 0);
  }
}
