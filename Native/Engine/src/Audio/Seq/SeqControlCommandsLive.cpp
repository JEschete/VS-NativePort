// Hand-maintained (tools/port/owned.csv).
// Live binding for SeqControlCommandsLive.hpp: the channel record, the active
// music layer, the sound-effect voice scheduler, the driver's update requests
// and the sound-effect programs FE0B starts.
#include "Audio/SeqControlCommandsLive.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <type_traits>

#include "Audio/Driver/SoundDriver.hpp"
#include "Audio/Mixer/MixControl.hpp"
#include "Audio/Mixer/VoiceMixer.hpp"
#include "Audio/Seq/Channel.hpp"
#include "Audio/Seq/Sequencer.hpp"
#include "Audio/SeqControlCommands.hpp"
#include "Audio/SeqRecordsLive.hpp"
#include "Audio/SoundEffectProgramsLive.hpp"
#include "Audio/SoundEffects/SoundEffects.hpp"
#include "Audio/VoiceOutput.hpp"
#include "Core/Log.hpp"

namespace VS::Audio::Seq {
namespace {
static_assert(
    std::is_convertible_v<
        decltype(&LiveSetTempo),
        std::remove_all_extents_t<decltype(VS::Audio::Seq::kOpcodeHandlers)>>);
static_assert(std::is_convertible_v<
              decltype(&LiveSetTempo),
              std::remove_all_extents_t<
                  decltype(VS::Audio::Seq::kExtendedOpcodeHandlers)>>);

// FE0B's two program offsets.
constexpr std::size_t kEmbeddedOperandBytes = 4;

// The music layer a command needs: none, the active layer for music channels
// only (sound effects use the voice scheduler), or the active layer for any
// channel.
enum class LayerUse : std::uint8_t { kNone, kMusicChannels, kAlways };

bool NeedsLayer(const VS::Audio::SeqChannel& channel, LayerUse use) {
  if (use == LayerUse::kAlways) return true;
  return use == LayerUse::kMusicChannels &&
         LiveChannelKind(channel) == Driver::ChannelKind::kMusic;
}

const char* RefusalReason(ControlStatus status) {
  switch (status) {
    case ControlStatus::kTruncated:
      return "the program memory ends inside its operands";
    case ControlStatus::kTargetOutside:
      return "the target lies outside the program memory";
    case ControlStatus::kInvalidLoopCount:
      return "a resolved loop count must be positive";
    case ControlStatus::kApplied:
      break;
  }
  return "applied";
}

ControlState LoadControlState(const VS::Audio::SeqChannel& channel,
                              const LiveProgramMemory& memory) {
  ControlState state;
  state.program = LoadProgram(channel, memory);
  state.kind = LiveChannelKind(channel);
  state.update_flags = channel.update_flags;
  state.volume = channel.volume;
  state.pan = channel.pan;
  state.effect = {channel.effect_tags, channel.effect_id != 0};
  if (const VS::Audio::MusicConfig* layer = VS::Audio::Seq::activeMusicConfig) {
    state.layer = LoadMusicLayer(*layer);
  }
  state.scheduler = LoadVoiceScheduler(VS::Audio::Mixer::voiceScheduler);
  state.driver_update_flags = VS::Audio::Driver::controlLatches.update_flags;
  state.music_loops_remaining = VS::Audio::Seq::musicLoopsRemaining;
  return state;
}

void StoreControlState(VS::Audio::SeqChannel& channel,
                       const ControlState& state,
                       const LiveProgramMemory& memory) {
  StoreProgram(channel, state.program, memory);
  channel.update_flags = state.update_flags;
  channel.effect_tags = state.effect.tags;
  if (!state.effect.has_effect) channel.effect_id = 0;
  if (VS::Audio::MusicConfig* layer = VS::Audio::Seq::activeMusicConfig) {
    StoreMusicLayer(*layer, state.layer);
  }
  StoreVoiceScheduler(VS::Audio::Mixer::voiceScheduler, state.scheduler);
  VS::Audio::Driver::controlLatches.update_flags = state.driver_update_flags;
  VS::Audio::Seq::musicLoopsRemaining = state.music_loops_remaining;
}

// The legacy pointer to `program`, or none.
std::uint8_t* ProgramPointer(const LiveProgramMemory& memory,
                             const std::optional<std::size_t>& program) {
  if (!program || *program >= memory.size) return nullptr;
  return memory.base + *program;
}

// Sound_PlaySfxProgram with FE0B's parameters (25AC.c:6162). The original
// then steps past the operands from wherever the channel's counter is after
// the call, which has restarted the channel if it took the channel's slot.
void StartEmbeddedSoundEffect(VS::Audio::SeqChannel& channel,
                              const LiveProgramMemory& memory,
                              const EmbeddedSoundEffect& effect) {
  VS::Audio::CommandParams& params = VS::Audio::Seq::embeddedSoundEffectParams;
  params.param1 = 0;
  params.param2 = 0;
  params.param3 = effect.pan;
  params.param4 = effect.volume;
  SoundEffects::LivePlayProgramPair(
      &params, ProgramPointer(memory, effect.first_program),
      ProgramPointer(memory, effect.second_program), 0);
  const std::optional<LiveProgramMemory> rest = LiveChannelProgram(channel);
  if (!rest ||
      rest->From(channel.program_counter).size < kEmbeddedOperandBytes) {
    ReportRefusal("FE0B PlayEmbeddedSoundEffect",
                  "the restarted program ends inside the operand step");
    return;
  }
  channel.program_counter += kEmbeddedOperandBytes;
}

// Runs `command` over the channel's program and state. A refused command
// changes none of them and returns false.
bool Run(VS::Audio::SeqChannel* channel, int channel_bit, const char* name,
         LayerUse use, ControlCommand command) {
  if (channel == nullptr) {
    ReportRefusal(name, "no channel");
    return false;
  }
  if (VS::Audio::Seq::activeMusicConfig == nullptr &&
      NeedsLayer(*channel, use)) {
    ReportRefusal(name, "no active music layer");
    return false;
  }
  const LiveProgramMemory memory =
      LiveChannelProgram(*channel).value_or(LiveProgramMemory{});
  ControlState state = LoadControlState(*channel, memory);
  const ControlResult result =
      command(state, memory.View(), static_cast<std::uint32_t>(channel_bit));
  if (result.status != ControlStatus::kApplied) {
    ReportRefusal(name, RefusalReason(result.status));
    return false;
  }
  StoreControlState(*channel, state, memory);
  if (result.sound_effect) {
    StartEmbeddedSoundEffect(*channel, memory, *result.sound_effect);
  }
  return true;
}

void TraceLoop(const char* name, int channel_bit) {
  VS::Core::LogDebug("audio", "loop {} channel_bit={:#x}", name,
                     static_cast<std::uint32_t>(channel_bit));
}
}  // namespace

// decomp: SLUS_010.40 SoundVM_A0_FinishChannel (src/SLUS_010.40/25AC.c:5203)
void LiveFinishChannel(VS::Audio::SeqChannel* channel, int channel_bit) {
  Run(channel, channel_bit, "A0 FinishChannel", LayerUse::kMusicChannels,
      FinishChannel);
}

// decomp: SLUS_010.40 SoundVM_FE1F_FinishIfMusicQueued
// (src/SLUS_010.40/25AC.c:5225; was SoundVM_FE1F_unk)
void LiveFinishChannelOnReplacement(VS::Audio::SeqChannel* channel,
                                    int channel_bit) {
  Run(channel, channel_bit, "FE1F FinishChannelOnReplacement",
      LayerUse::kAlways, FinishChannelOnReplacement);
}

// decomp: SLUS_010.40 SoundVM_XX_Unimplemented (src/SLUS_010.40/25AC.c:6373)
void LiveStopOnInvalidInstruction(VS::Audio::SeqChannel* channel,
                                  int channel_bit) {
  Run(channel, channel_bit, "StopOnInvalidInstruction",
      LayerUse::kMusicChannels, StopOnInvalidInstruction);
}

// decomp: SLUS_010.40 SoundVM_CD_DEBUG (src/SLUS_010.40/25AC.c:5927)
// decomp: SLUS_010.40 SoundVM_D1_DEBUG (src/SLUS_010.40/25AC.c:5937)
void LiveIgnoreInstruction(VS::Audio::SeqChannel* channel, int channel_bit) {
  Run(channel, channel_bit, "IgnoreInstruction", LayerUse::kNone,
      IgnoreInstruction);
}

// decomp: SLUS_010.40 SoundVM_FE00_SetTempo (src/SLUS_010.40/25AC.c:5232)
void LiveSetTempo(VS::Audio::SeqChannel* channel, int channel_bit) {
  Run(channel, channel_bit, "FE00 SetTempo", LayerUse::kAlways, SetTempo);
}

// decomp: SLUS_010.40 SoundVM_FE01_SetTempoSlide (src/SLUS_010.40/25AC.c:5240)
void LiveSlideTempo(VS::Audio::SeqChannel* channel, int channel_bit) {
  Run(channel, channel_bit, "FE01 SlideTempo", LayerUse::kAlways, SlideTempo);
}

// decomp: SLUS_010.40 SoundVM_FE02_SetMasterReverbDepth
// (src/SLUS_010.40/25AC.c:5261)
void LiveSetReverbDepth(VS::Audio::SeqChannel* channel, int channel_bit) {
  Run(channel, channel_bit, "FE02 SetReverbDepth", LayerUse::kAlways,
      SetReverbDepth);
}

// decomp: SLUS_010.40 SoundVM_FE03_SetMasterReverbSlide
// (src/SLUS_010.40/25AC.c:5276)
void LiveSlideReverbDepth(VS::Audio::SeqChannel* channel, int channel_bit) {
  Run(channel, channel_bit, "FE03 SlideReverbDepth", LayerUse::kAlways,
      SlideReverbDepth);
}

// decomp: SLUS_010.40 SoundVM_FE06_JumpRelativeOffset
// (src/SLUS_010.40/25AC.c:5299)
void LiveJumpRelative(VS::Audio::SeqChannel* channel, int channel_bit) {
  Run(channel, channel_bit, "FE06 JumpRelative", LayerUse::kNone, JumpRelative);
}

// decomp: SLUS_010.40 SoundVM_FE07_JumpRelativeWithThreshold
// (src/SLUS_010.40/25AC.c:5306)
void LiveJumpAtThreshold(VS::Audio::SeqChannel* channel, int channel_bit) {
  Run(channel, channel_bit, "FE07 JumpAtThreshold", LayerUse::kAlways,
      JumpAtThreshold);
}

// decomp: SLUS_010.40 SoundVM_FE0E_CallRelativeOffset
// (src/SLUS_010.40/25AC.c:5325)
void LiveCallRelative(VS::Audio::SeqChannel* channel, int channel_bit) {
  Run(channel, channel_bit, "FE0E CallRelative", LayerUse::kNone, CallRelative);
}

// decomp: SLUS_010.40 SoundVM_FE0F_Return (src/SLUS_010.40/25AC.c:5333)
void LiveReturnFromCall(VS::Audio::SeqChannel* channel, int channel_bit) {
  Run(channel, channel_bit, "FE0F ReturnFromCall", LayerUse::kNone,
      ReturnFromCall);
}

// decomp: SLUS_010.40 SoundVM_FE0C_unk (src/SLUS_010.40/25AC.c:5430)
void LiveSetSequenceControlValue(VS::Audio::SeqChannel* channel,
                                 int channel_bit) {
  Run(channel, channel_bit, "FE0C SetSequenceControlValue", LayerUse::kAlways,
      SetSequenceControlValue);
}

// decomp: SLUS_010.40 SoundVM_FE10_SetVoiceAllocStart
// (src/SLUS_010.40/25AC.c:6047; was SoundVM_FE10_unk)
void LiveSetVoiceAllocationStart(VS::Audio::SeqChannel* channel,
                                 int channel_bit) {
  Run(channel, channel_bit, "FE10 SetVoiceAllocationStart", LayerUse::kAlways,
      SetVoiceAllocationStart);
}

// decomp: SLUS_010.40 SoundVM_FE11_ResetVoiceAllocStart
// (src/SLUS_010.40/25AC.c:6053; was SoundVM_FE11_unk)
void LiveResetVoiceAllocationStart(VS::Audio::SeqChannel* channel,
                                   int channel_bit) {
  Run(channel, channel_bit, "FE11 ResetVoiceAllocationStart", LayerUse::kAlways,
      ResetVoiceAllocationStart);
}

// decomp: SLUS_010.40 SoundVM_C8_LoopPoint (src/SLUS_010.40/25AC.c:6059)
void LivePushLoop(VS::Audio::SeqChannel* channel, int channel_bit) {
  Run(channel, channel_bit, "C8 PushLoop", LayerUse::kNone, PushLoop);
}

// decomp: SLUS_010.40 SoundVM_C9_LoopN (src/SLUS_010.40/25AC.c:6068)
void LiveRepeatLoop(VS::Audio::SeqChannel* channel, int channel_bit) {
  constexpr const char* kName = "C9 RepeatLoop";
  if (Run(channel, channel_bit, kName, LayerUse::kNone, RepeatLoop)) {
    TraceLoop(kName, channel_bit);
  }
}

// decomp: SLUS_010.40 SoundVM_FE08_JumpOnNthLoopPass
// (src/SLUS_010.40/25AC.c:6094)
void LiveJumpOnLoopPass(VS::Audio::SeqChannel* channel, int channel_bit) {
  Run(channel, channel_bit, "FE08 JumpOnLoopPass", LayerUse::kNone,
      JumpOnLoopPass);
}

// decomp: SLUS_010.40 SoundVM_FE09_JumpAndPopStackOnNthLoopPass
// (src/SLUS_010.40/25AC.c:6122)
void LiveExitLoopOnPass(VS::Audio::SeqChannel* channel, int channel_bit) {
  Run(channel, channel_bit, "FE09 ExitLoopOnPass", LayerUse::kNone,
      ExitLoopOnPass);
}

// decomp: SLUS_010.40 SoundVM_CA_LoopInf (src/SLUS_010.40/25AC.c:6145)
void LiveRepeatLoopForever(VS::Audio::SeqChannel* channel, int channel_bit) {
  constexpr const char* kName = "CA RepeatLoopForever";
  if (Run(channel, channel_bit, kName, LayerUse::kNone, RepeatLoopForever)) {
    TraceLoop(kName, channel_bit);
  }
}

// decomp: SLUS_010.40 SoundVM_FE15_unk (src/SLUS_010.40/25AC.c:6199)
void LiveSetTimerDivisors(VS::Audio::SeqChannel* channel, int channel_bit) {
  Run(channel, channel_bit, "FE15 SetTimerDivisors", LayerUse::kAlways,
      SetTimerDivisors);
}

// decomp: SLUS_010.40 SoundVM_FE16_unk (src/SLUS_010.40/25AC.c:6207)
void LiveSetTimerCount(VS::Audio::SeqChannel* channel, int channel_bit) {
  Run(channel, channel_bit, "FE16 SetTimerCount", LayerUse::kAlways,
      SetTimerCount);
}

// decomp: SLUS_010.40 SoundVM_FE0B_PlaySfxProgram (src/SLUS_010.40/25AC.c:6307;
// was SoundVM_FE0B_unk)
void LivePlayEmbeddedSoundEffect(VS::Audio::SeqChannel* channel,
                                 int channel_bit) {
  Run(channel, channel_bit, "FE0B PlayEmbeddedSoundEffect", LayerUse::kNone,
      PlayEmbeddedSoundEffect);
}

// decomp: SLUS_010.40 SoundVM_FE1C_SetKeymap (src/SLUS_010.40/25AC.c:6345; was
// SoundVM_FE1C_unk)
void LiveSelectNoteRemapTable(VS::Audio::SeqChannel* channel, int channel_bit) {
  Run(channel, channel_bit, "FE1C SelectNoteRemapTable", LayerUse::kAlways,
      SelectNoteRemapTable);
}

// decomp: SLUS_010.40 SoundVM_FE1D_MarkVoicesKeyed
// (src/SLUS_010.40/25AC.c:6351)
void LiveMarkChannelKeyed(VS::Audio::SeqChannel* channel, int channel_bit) {
  Run(channel, channel_bit, "FE1D MarkChannelKeyed", LayerUse::kAlways,
      MarkChannelKeyed);
}

// decomp: SLUS_010.40 SoundVM_FE1E_ClearVoicesKeyed
// (src/SLUS_010.40/25AC.c:6356)
void LiveClearChannelKeyed(VS::Audio::SeqChannel* channel, int channel_bit) {
  Run(channel, channel_bit, "FE1E ClearChannelKeyed", LayerUse::kAlways,
      ClearChannelKeyed);
}
}  // namespace VS::Audio::Seq
