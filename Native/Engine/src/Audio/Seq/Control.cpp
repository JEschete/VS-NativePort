// Hand-maintained (tools/port/owned.csv).
#include <cstddef>
#include <cstdint>
#include <optional>

#include "Audio/SeqControlCommands.hpp"
#include "Audio/SeqSequencer.hpp"
#include "Audio/SeqVoiceCommands.hpp"

namespace VS::Audio::Seq {
namespace {
constexpr std::uint32_t kByteBits = 8;
constexpr std::uint32_t kTempoFractionBits = 16;
constexpr std::uint32_t kTempoWholeMask = 0xFFFF0000U;
constexpr std::uint32_t kReverbFractionBits = 12;
constexpr std::uint32_t kReverbFractionMask = 0xFFFU;
constexpr std::size_t kRelativeJumpOperands = 2;
constexpr std::size_t kSlideOperands = 3;
constexpr std::size_t kLoopPassOperands = 3;
constexpr std::size_t kEmbeddedOperands = 4;
// FE0B's program offsets count from the end of their own two bytes.
constexpr std::uint32_t kEmbeddedOffsetBias = 2;
constexpr std::uint32_t kEmbeddedPanShift = 8;
constexpr std::uint32_t kEmbeddedVolumeShift = 23;

constexpr ControlResult Refused(ControlStatus status) {
  return {status, std::nullopt};
}

// The `count` operand bytes at the program counter.
std::optional<ProgramData> ReadOperands(const ControlState& state,
                                        ProgramData program,
                                        std::size_t count) {
  const std::size_t counter = state.program.counter;
  if (counter > program.size() || program.size() - counter < count) {
    return std::nullopt;
  }
  return program.subspan(counter, count);
}

// Whether an opcode can be read at `position`.
bool Inside(ProgramData program, std::size_t position) {
  return position < program.size();
}

std::uint16_t Word(std::uint8_t low, std::uint8_t high) {
  return static_cast<std::uint16_t>(low | (high << kByteBits));
}

// `origin` plus the signed little-endian offset `low`/`high` when the result
// lies in the sequence data.
std::optional<std::size_t> RelativeTarget(ProgramData program,
                                          std::size_t origin, std::uint8_t low,
                                          std::uint8_t high) {
  const auto offset = static_cast<std::int16_t>(Word(low, high));
  std::size_t target = 0;
  if (offset < 0) {
    const auto distance = static_cast<std::size_t>(-std::int32_t{offset});
    if (distance > origin) return std::nullopt;
    target = origin - distance;
  } else {
    const auto distance = static_cast<std::size_t>(offset);
    if (origin >= program.size() || distance >= program.size() - origin) {
      return std::nullopt;
    }
    target = origin + distance;
  }
  if (!Inside(program, target)) {
    return std::nullopt;
  }
  return target;
}

void ClearBits(std::int32_t& mask, std::uint32_t bits) {
  mask = static_cast<std::int32_t>(static_cast<std::uint32_t>(mask) & ~bits);
}

std::int32_t ReverbDepth(std::int16_t depth) {
  return static_cast<std::int32_t>(static_cast<std::uint32_t>(depth)
                                   << kReverbFractionBits);
}

std::int32_t Tempo(std::uint16_t tempo) {
  return static_cast<std::int32_t>(std::uint32_t{tempo} << kTempoFractionBits);
}

std::uint16_t LoopDepth(const ProgramState& program) {
  return program.loop_depth & kLoopDepthMask;
}

void PopLoop(ProgramState& program) {
  program.loop_depth =
      static_cast<std::uint16_t>((program.loop_depth - 1) & kLoopDepthMask);
}

// Whether the loop on top of the stack is on its `pass`th iteration.
bool OnLoopPass(const ProgramState& program, std::uint16_t pass) {
  return std::uint32_t{program.loop_iterations[LoopDepth(program)]} + 1 == pass;
}

// Jumps by the offset after FE08/FE09's pass count on the selected pass.
ControlResult JumpOnPass(ControlState& state, ProgramData program,
                         bool pop_loop) {
  const auto operands = ReadOperands(state, program, kLoopPassOperands);
  if (!operands) return Refused(ControlStatus::kTruncated);
  ProgramState& position = state.program;
  const auto target = RelativeTarget(program, position.counter + 1,
                                     (*operands)[1], (*operands)[2]);
  return JumpProgramOnLoopPass(position, program.size(),
                               TickCount((*operands)[0]),
                               target.value_or(kOutsideProgram),
                               position.counter + kLoopPassOperands, pop_loop);
}

// Returns to the top loop's start with the step counter it saved.
ControlResult ReturnToLoopStart(ProgramState& program, std::size_t extent,
                                std::uint16_t iterations) {
  const std::uint16_t depth = LoopDepth(program);
  if (program.loop_starts[depth] >= extent) {
    return Refused(ControlStatus::kTargetOutside);
  }
  program.loop_iterations[depth] = iterations;
  program.counter = program.loop_starts[depth];
  program.step_counter =
      static_cast<std::uint16_t>(program.loop_step_snapshots[depth]);
  return {};
}

// A program offset FE0B names: zero names no program, anything else counts
// from the end of its own two bytes.
std::optional<std::optional<std::size_t>> EmbeddedProgram(
    ProgramData program, std::size_t position, std::uint16_t offset) {
  if (offset == 0) return std::optional<std::size_t>{};
  if (position > program.size() ||
      program.size() - position <= kEmbeddedOffsetBias ||
      offset >= program.size() - position - kEmbeddedOffsetBias) {
    return std::nullopt;
  }
  return std::optional<std::size_t>{position + offset + kEmbeddedOffsetBias};
}
}  // namespace

ControlResult JumpProgram(ProgramState& state, std::size_t extent,
                          std::size_t target) {
  if (target >= extent) return Refused(ControlStatus::kTargetOutside);
  state.counter = target;
  return {};
}

ControlResult BranchProgram(ProgramState& state, std::size_t extent, bool take,
                            std::size_t target, std::size_t next) {
  if (take) return JumpProgram(state, extent, target);
  if (next > extent || next == kOutsideProgram) {
    return Refused(ControlStatus::kTargetOutside);
  }
  state.counter = next;
  return {};
}

ControlResult CallProgram(ProgramState& state, std::size_t extent,
                          std::size_t target, std::size_t next) {
  if (target >= extent || next > extent || next == kOutsideProgram) {
    return Refused(ControlStatus::kTargetOutside);
  }
  state.return_address = next;
  state.counter = target;
  return {};
}

ControlResult ReturnProgram(ProgramState& state, std::size_t extent) {
  return JumpProgram(state, extent, state.return_address);
}

void PushProgramLoop(ProgramState& state) {
  state.loop_depth =
      static_cast<std::uint16_t>((state.loop_depth + 1) & kLoopDepthMask);
  state.loop_starts[state.loop_depth] = state.counter;
  state.loop_iterations[state.loop_depth] = 0;
  state.loop_step_snapshots[state.loop_depth] =
      static_cast<std::int16_t>(state.step_counter);
}

ControlResult RepeatProgramLoop(ProgramState& state, std::size_t extent,
                                std::uint16_t count, std::size_t next) {
  if (count == 0) return Refused(ControlStatus::kInvalidLoopCount);
  const std::uint16_t depth = LoopDepth(state);
  const auto iterations =
      static_cast<std::uint16_t>(state.loop_iterations[depth] + 1);
  if (iterations != count) {
    return ReturnToLoopStart(state, extent, iterations);
  }
  const ControlResult result = BranchProgram(state, extent, false, 0, next);
  if (result.status != ControlStatus::kApplied) return result;
  state.loop_iterations[depth] = iterations;
  PopLoop(state);
  return {};
}

ControlResult JumpProgramOnLoopPass(ProgramState& state, std::size_t extent,
                                    std::uint16_t pass, std::size_t target,
                                    std::size_t next, bool pop_loop) {
  if (pass == 0) return Refused(ControlStatus::kInvalidLoopCount);
  const bool take = OnLoopPass(state, pass);
  const ControlResult result = BranchProgram(state, extent, take, target, next);
  if (result.status != ControlStatus::kApplied) return result;
  if (take && pop_loop) PopLoop(state);
  return {};
}

ControlResult RepeatProgramLoopForever(ProgramState& state,
                                       std::size_t extent) {
  const auto iterations =
      static_cast<std::uint16_t>(state.loop_iterations[LoopDepth(state)] + 1);
  return ReturnToLoopStart(state, extent, iterations);
}

void FinishMusicChannel(MusicLayerState& layer, std::uint32_t voice_bit,
                        std::uint32_t& music_loops_remaining) {
  ClearBits(layer.active_channels, voice_bit);
  if (layer.active_channels == 0) {
    music_loops_remaining = 0;
    layer.music_id = 0;
    layer.status_flags = 0;
  }
  layer.active_notes &= ~voice_bit;
  layer.keyed_voices &= ~voice_bit;
  ClearBits(layer.allocated_voices, voice_bit);
  layer.noise_channels &= ~voice_bit;
  layer.reverb_channels &= ~voice_bit;
  layer.fm_channels &= ~voice_bit;
}

// decomp: SLUS_010.40 SoundVM_A0_FinishChannel (src/SLUS_010.40/25AC.c:5203)
ControlResult FinishChannel(ControlState& state, ProgramData /*program*/,
                            std::uint32_t voice_bit) {
  if (state.kind == Driver::ChannelKind::kMusic) {
    FinishMusicChannel(state.layer, voice_bit, state.music_loops_remaining);
  } else {
    ReleaseSoundEffectVoice(state.scheduler, state.effect, voice_bit);
  }
  state.update_flags = 0;
  state.driver_update_flags |= kChannelFinishedUpdate;
  return {};
}

// decomp: SLUS_010.40 SoundVM_FE1F_FinishIfMusicQueued
// (src/SLUS_010.40/25AC.c:5225; was SoundVM_FE1F_unk)
ControlResult FinishChannelOnReplacement(ControlState& state,
                                         ProgramData program,
                                         std::uint32_t voice_bit) {
  if ((state.layer.status_flags & kFinishOnReplacement) != 0) {
    return FinishChannel(state, program, voice_bit);
  }
  return {};
}

// decomp: SLUS_010.40 SoundVM_XX_Unimplemented (src/SLUS_010.40/25AC.c:6373)
ControlResult StopOnInvalidInstruction(ControlState& state, ProgramData program,
                                       std::uint32_t voice_bit) {
  return FinishChannel(state, program, voice_bit);
}

// decomp: SLUS_010.40 SoundVM_nop (src/SLUS_010.40/25AC.c:5435)
// decomp: SLUS_010.40 SoundVM_CD_DEBUG (src/SLUS_010.40/25AC.c:5927)
// decomp: SLUS_010.40 SoundVM_D1_DEBUG (src/SLUS_010.40/25AC.c:5937)
ControlResult IgnoreInstruction(ControlState& /*state*/,
                                ProgramData /*program*/,
                                std::uint32_t /*voice_bit*/) {
  return {};
}

void ApplyTempo(MusicLayerState& layer, std::uint16_t tempo) {
  layer.tempo = Tempo(tempo);
  layer.tempo_slide_length = 0;
}

bool StartTempoSlide(MusicLayerState& layer, std::uint16_t ticks,
                     std::uint16_t tempo) {
  if (ticks == 0) return false;
  layer.tempo_slide_length = ticks;
  const auto start = static_cast<std::int32_t>(
      static_cast<std::uint32_t>(layer.tempo) & kTempoWholeMask);
  layer.tempo_slide_step = SlideStep(Tempo(tempo), start, ticks);
  layer.tempo = start;
  return true;
}

void ApplyReverbDepth(MusicLayerState& layer, std::int16_t depth,
                      std::uint32_t& driver_update_flags) {
  layer.reverb_depth_slide_length = 0;
  driver_update_flags |= kReverbDepthUpdate;
  layer.reverb_depth = ReverbDepth(depth);
}

bool StartReverbDepthSlide(MusicLayerState& layer, std::uint16_t ticks,
                           std::int16_t depth) {
  if (ticks == 0) return false;
  layer.reverb_depth_slide_length = static_cast<std::int16_t>(ticks);
  const auto start = static_cast<std::int32_t>(
      static_cast<std::uint32_t>(layer.reverb_depth) & ~kReverbFractionMask);
  layer.reverb_depth = start;
  layer.reverb_depth_slide_step = SlideStep(ReverbDepth(depth), start, ticks);
  return true;
}

// decomp: SLUS_010.40 SoundVM_FE00_SetTempo (src/SLUS_010.40/25AC.c:5232)
ControlResult SetTempo(ControlState& state, ProgramData program,
                       std::uint32_t /*voice_bit*/) {
  const auto operands = ReadOperands(state, program, 2);
  if (!operands) return Refused(ControlStatus::kTruncated);
  ApplyTempo(state.layer, Word((*operands)[0], (*operands)[1]));
  state.program.counter += 2;
  return {};
}

// decomp: SLUS_010.40 SoundVM_FE01_SetTempoSlide (src/SLUS_010.40/25AC.c:5240)
ControlResult SlideTempo(ControlState& state, ProgramData program,
                         std::uint32_t /*voice_bit*/) {
  const auto operands = ReadOperands(state, program, kSlideOperands);
  if (!operands) return Refused(ControlStatus::kTruncated);
  StartTempoSlide(state.layer, TickCount((*operands)[0]),
                  Word((*operands)[1], (*operands)[2]));
  state.program.counter += kSlideOperands;
  return {};
}

// decomp: SLUS_010.40 SoundVM_FE02_SetMasterReverbDepth
// (src/SLUS_010.40/25AC.c:5261)
ControlResult SetReverbDepth(ControlState& state, ProgramData program,
                             std::uint32_t /*voice_bit*/) {
  const auto operands = ReadOperands(state, program, 2);
  if (!operands) return Refused(ControlStatus::kTruncated);
  ApplyReverbDepth(
      state.layer,
      static_cast<std::int16_t>(Word((*operands)[0], (*operands)[1])),
      state.driver_update_flags);
  state.program.counter += 2;
  return {};
}

// decomp: SLUS_010.40 SoundVM_FE03_SetMasterReverbSlide
// (src/SLUS_010.40/25AC.c:5276)
ControlResult SlideReverbDepth(ControlState& state, ProgramData program,
                               std::uint32_t /*voice_bit*/) {
  const auto operands = ReadOperands(state, program, kSlideOperands);
  if (!operands) return Refused(ControlStatus::kTruncated);
  StartReverbDepthSlide(
      state.layer, TickCount((*operands)[0]),
      static_cast<std::int16_t>(Word((*operands)[1], (*operands)[2])));
  state.program.counter += kSlideOperands;
  return {};
}

// decomp: SLUS_010.40 SoundVM_FE06_JumpRelativeOffset
// (src/SLUS_010.40/25AC.c:5299)
ControlResult JumpRelative(ControlState& state, ProgramData program,
                           std::uint32_t /*voice_bit*/) {
  const auto operands = ReadOperands(state, program, kRelativeJumpOperands);
  if (!operands) return Refused(ControlStatus::kTruncated);
  const auto target = RelativeTarget(program, state.program.counter,
                                     (*operands)[0], (*operands)[1]);
  if (!target) return Refused(ControlStatus::kTargetOutside);
  return JumpProgram(state.program, program.size(), *target);
}

// decomp: SLUS_010.40 SoundVM_FE07_JumpRelativeWithThreshold
// (src/SLUS_010.40/25AC.c:5306)
ControlResult JumpAtThreshold(ControlState& state, ProgramData program,
                              std::uint32_t /*voice_bit*/) {
  const auto operands = ReadOperands(state, program, kRelativeJumpOperands + 1);
  if (!operands) return Refused(ControlStatus::kTruncated);
  const auto target = RelativeTarget(program, state.program.counter + 1,
                                     (*operands)[1], (*operands)[2]);
  return BranchProgram(state.program, program.size(),
                       state.layer.jump_threshold >= (*operands)[0],
                       target.value_or(kOutsideProgram),
                       state.program.counter + kRelativeJumpOperands + 1);
}

// decomp: SLUS_010.40 SoundVM_FE0E_CallRelativeOffset
// (src/SLUS_010.40/25AC.c:5325)
ControlResult CallRelative(ControlState& state, ProgramData program,
                           std::uint32_t /*voice_bit*/) {
  const auto operands = ReadOperands(state, program, kRelativeJumpOperands);
  if (!operands) return Refused(ControlStatus::kTruncated);
  const auto target = RelativeTarget(program, state.program.counter,
                                     (*operands)[0], (*operands)[1]);
  if (!target) return Refused(ControlStatus::kTargetOutside);
  return CallProgram(state.program, program.size(), *target,
                     state.program.counter + kRelativeJumpOperands);
}

// decomp: SLUS_010.40 SoundVM_FE0F_Return (src/SLUS_010.40/25AC.c:5333)
ControlResult ReturnFromCall(ControlState& state, ProgramData program,
                             std::uint32_t /*voice_bit*/) {
  return ReturnProgram(state.program, program.size());
}

// decomp: SLUS_010.40 SoundVM_FE0C_unk (src/SLUS_010.40/25AC.c:5430)
ControlResult SetSequenceControlValue(ControlState& state, ProgramData program,
                                      std::uint32_t /*voice_bit*/) {
  const auto operands = ReadOperands(state, program, 1);
  if (!operands) return Refused(ControlStatus::kTruncated);
  state.layer.sequence_control_value = (*operands)[0];
  ++state.program.counter;
  return {};
}

// decomp: SLUS_010.40 SoundVM_FE10_SetVoiceAllocStart
// (src/SLUS_010.40/25AC.c:6047; was SoundVM_FE10_unk)
ControlResult SetVoiceAllocationStart(ControlState& state, ProgramData program,
                                      std::uint32_t /*voice_bit*/) {
  const auto operands = ReadOperands(state, program, 1);
  if (!operands) return Refused(ControlStatus::kTruncated);
  state.layer.voice_search_start = (*operands)[0];
  ++state.program.counter;
  return {};
}

// decomp: SLUS_010.40 SoundVM_FE11_ResetVoiceAllocStart
// (src/SLUS_010.40/25AC.c:6053; was SoundVM_FE11_unk)
ControlResult ResetVoiceAllocationStart(ControlState& state,
                                        ProgramData /*program*/,
                                        std::uint32_t /*voice_bit*/) {
  state.layer.voice_search_start = 0;
  return {};
}

// decomp: SLUS_010.40 SoundVM_C8_LoopPoint (src/SLUS_010.40/25AC.c:6059)
ControlResult PushLoop(ControlState& state, ProgramData /*program*/,
                       std::uint32_t /*voice_bit*/) {
  PushProgramLoop(state.program);
  return {};
}

// decomp: SLUS_010.40 SoundVM_C9_LoopN (src/SLUS_010.40/25AC.c:6068)
ControlResult RepeatLoop(ControlState& state, ProgramData program,
                         std::uint32_t /*voice_bit*/) {
  const auto operands = ReadOperands(state, program, 1);
  if (!operands) return Refused(ControlStatus::kTruncated);
  return RepeatProgramLoop(state.program, program.size(),
                           TickCount((*operands)[0]),
                           state.program.counter + 1);
}

// decomp: SLUS_010.40 SoundVM_FE08_JumpOnNthLoopPass
// (src/SLUS_010.40/25AC.c:6094)
ControlResult JumpOnLoopPass(ControlState& state, ProgramData program,
                             std::uint32_t /*voice_bit*/) {
  return JumpOnPass(state, program, false);
}

// decomp: SLUS_010.40 SoundVM_FE09_JumpAndPopStackOnNthLoopPass
// (src/SLUS_010.40/25AC.c:6122)
ControlResult ExitLoopOnPass(ControlState& state, ProgramData program,
                             std::uint32_t /*voice_bit*/) {
  return JumpOnPass(state, program, true);
}

// decomp: SLUS_010.40 SoundVM_CA_LoopInf (src/SLUS_010.40/25AC.c:6145)
ControlResult RepeatLoopForever(ControlState& state, ProgramData program,
                                std::uint32_t /*voice_bit*/) {
  return RepeatProgramLoopForever(state.program, program.size());
}

void ApplyTimerDivisors(MusicLayerState& layer, std::uint16_t lower,
                        std::uint16_t upper) {
  layer.timer_lower = lower;
  layer.timer_upper = upper;
  layer.timer_lower_count = 0;
  layer.timer_upper_count = 0;
}

// decomp: SLUS_010.40 SoundVM_FE15_unk (src/SLUS_010.40/25AC.c:6199)
ControlResult SetTimerDivisors(ControlState& state, ProgramData program,
                               std::uint32_t /*voice_bit*/) {
  const auto operands = ReadOperands(state, program, 2);
  if (!operands) return Refused(ControlStatus::kTruncated);
  ApplyTimerDivisors(state.layer, (*operands)[0], (*operands)[1]);
  state.program.counter += 2;
  return {};
}

// decomp: SLUS_010.40 SoundVM_FE16_unk (src/SLUS_010.40/25AC.c:6207)
ControlResult SetTimerCount(ControlState& state, ProgramData program,
                            std::uint32_t /*voice_bit*/) {
  const auto operands = ReadOperands(state, program, 2);
  if (!operands) return Refused(ControlStatus::kTruncated);
  state.layer.timer_top = Word((*operands)[0], (*operands)[1]);
  state.program.counter += 2;
  return {};
}

// decomp: SLUS_010.40 SoundVM_FE0B_PlaySfxProgram (src/SLUS_010.40/25AC.c:6307;
// was SoundVM_FE0B_unk) The program counter stays on the operands: the caller
// starts the programs and then advances it past their four bytes, as the
// original does.
ControlResult PlayEmbeddedSoundEffect(ControlState& state, ProgramData program,
                                      std::uint32_t /*voice_bit*/) {
  const auto operands = ReadOperands(state, program, kEmbeddedOperands);
  if (!operands) return Refused(ControlStatus::kTruncated);
  const std::size_t counter = state.program.counter;
  const auto first =
      EmbeddedProgram(program, counter, Word((*operands)[0], (*operands)[1]));
  const auto second = EmbeddedProgram(program, counter + 2,
                                      Word((*operands)[2], (*operands)[3]));
  if (!first || !second) return Refused(ControlStatus::kTargetOutside);
  return {
      ControlStatus::kApplied,
      EmbeddedSoundEffect{
          *first, *second, std::uint32_t{state.pan} >> kEmbeddedPanShift,
          static_cast<std::uint32_t>(state.volume >> kEmbeddedVolumeShift)}};
}

// decomp: SLUS_010.40 SoundVM_FE1C_SetKeymap (src/SLUS_010.40/25AC.c:6345; was
// SoundVM_FE1C_unk)
ControlResult SelectNoteRemapTable(ControlState& state, ProgramData program,
                                   std::uint32_t /*voice_bit*/) {
  const auto operands = ReadOperands(state, program, 1);
  if (!operands) return Refused(ControlStatus::kTruncated);
  state.layer.note_remap_offset = (*operands)[0];
  ++state.program.counter;
  return {};
}

// decomp: SLUS_010.40 SoundVM_FE1D_MarkVoicesKeyed
// (src/SLUS_010.40/25AC.c:6351)
ControlResult MarkChannelKeyed(ControlState& state, ProgramData /*program*/,
                               std::uint32_t voice_bit) {
  state.layer.keyed_voices |= voice_bit;
  return {};
}

// decomp: SLUS_010.40 SoundVM_FE1E_ClearVoicesKeyed
// (src/SLUS_010.40/25AC.c:6356)
ControlResult ClearChannelKeyed(ControlState& state, ProgramData /*program*/,
                                std::uint32_t voice_bit) {
  state.layer.keyed_voices &= ~voice_bit;
  return {};
}
}  // namespace VS::Audio::Seq
