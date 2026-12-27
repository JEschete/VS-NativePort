// Hand-maintained (tools/port/owned.csv).
// Live binding for SeqMusicSequenceLive.hpp: the primary, saved and secondary
// music layers and their channel tables, the voice scheduler and voice
// owners, the master fade, the CD audio volume and the active sequence leases.
#include "Audio/SeqMusicSequenceLive.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
#include <type_traits>

#include "Audio/Control/SoundControl.hpp"
#include "Audio/Cutscene/Stream.hpp"
#include "Audio/Driver/SoundDriver.hpp"
#include "Audio/Mixer/MixControl.hpp"
#include "Audio/Mixer/VoiceMixer.hpp"
#include "Audio/MusicState.hpp"
#include "Audio/MusicVoiceConflicts.hpp"
#include "Audio/SampleBanksLive.hpp"
#include "Audio/Samples/SampleBanks.hpp"
#include "Audio/Seq/AkaoFormat.hpp"
#include "Audio/Seq/Channel.hpp"
#include "Audio/Seq/Sequencer.hpp"
#include "Audio/SeqControlCommands.hpp"
#include "Audio/SeqMusicSequence.hpp"
#include "Audio/SeqRecordsLive.hpp"
#include "Audio/SeqSequencer.hpp"
#include "Audio/SequenceSlots.hpp"
#include "Audio/SoundEffectProgramsLive.hpp"
#include "Audio/SoundEffects/SoundEffects.hpp"
#include "Audio/VoiceOutputLive.hpp"
#include "Audio/XaMixLive.hpp"

namespace VS::Audio::Seq {
namespace {
static_assert(std::is_convertible_v<decltype(&LiveStartOrResumeMusic),
                                    VS::Audio::CommandHandler>);
static_assert(std::size(VS::Audio::Seq::musicChannels) == kMusicChannelCount);
static_assert(std::size(VS::Audio::Seq::savedMusicChannels) ==
              kMusicChannelCount);

// Pins a legacy field to the width of its typed copy.
template <typename To, typename From>
To Same(From value) {
  static_assert(sizeof(To) == sizeof(From));
  return static_cast<To>(value);
}

// Sound_KillMusicConfig releases a stopped layer's voices at this rate and
// mode.
constexpr int kReleaseRate = 5;
constexpr unsigned kReleaseMode = 3U;

// The memory from `sequence` to the end of the block it lies in; empty when
// it lies in no sequence memory.
std::optional<LiveProgramMemory> SequenceMemory(
    VS::Audio::AkaoSequenceFile* sequence) {
  auto* const start = reinterpret_cast<std::uint8_t*>(sequence);
  const std::optional<LiveProgramMemory> region = LiveProgramRegion(start);
  if (!region) return std::nullopt;
  return region->From(start);
}

// Moves `pointer` from `from` to the same offset in `to`, which is as large;
// pointers outside `from` keep their value.
template <typename T>
void Rebase(T*& pointer, const LiveProgramMemory& from,
            const LiveProgramMemory& to) {
  const LiveProgramMemory rest =
      from.From(reinterpret_cast<std::uint8_t*>(pointer));
  if (rest.base == nullptr) return;
  pointer = reinterpret_cast<T*>(to.base + (from.size - rest.size));
}

std::array<std::uint32_t, kMusicChannelCount> AssignedVoices(
    const VS::Audio::SeqChannel* channels) {
  std::array<std::uint32_t, kMusicChannelCount> voices{};
  for (std::size_t i = 0; i < kMusicChannelCount; ++i) {
    voices[i] = Same<std::uint32_t>(channels[i].voice.assigned_voice);
  }
  return voices;
}

// func_80015D38 over the secondary layer's channels.
std::uint32_t SecondaryVoices() {
  const VS::Audio::MusicConfig* secondary =
      VS::Audio::Seq::secondaryMusicConfig;
  if (secondary == nullptr ||
      VS::Audio::Seq::secondaryMusicChannels == nullptr) {
    return 0;
  }
  return AssignedVoiceMask(
      AssignedVoices(VS::Audio::Seq::secondaryMusicChannels),
      Same<std::uint32_t>(secondary->active_channels));
}

// The music layer state a track start or restore reads, with each channel's
// program as offsets into `memory`.
MusicStartState LoadMusicStart(const LiveProgramMemory& memory) {
  MusicStartState state;
  state.layer = LoadMusicLayer(*VS::Audio::Seq::activeMusicConfig);
  for (std::size_t i = 0; i < kMusicChannelCount; ++i) {
    state.channels[i] =
        LoadSequenceChannel(VS::Audio::Seq::musicChannels[i], memory);
  }
  state.scheduler = LoadVoiceScheduler(VS::Audio::Mixer::voiceScheduler);
  state.driver_update_flags = VS::Audio::Driver::controlLatches.update_flags;
  state.stream_control_flags = VS::Audio::Cutscene::streamState.control_flags;
  state.stream_voices =
      Same<std::uint32_t>(VS::Audio::Cutscene::streamState.voice_mask);
  state.alternate_bank_id = Same<std::uint32_t>(
      VS::Audio::Samples::musicSampleBankIds.alternate_bank_id);
  state.secondary_voices = SecondaryVoices();
  if (const VS::Audio::MusicConfig* secondary =
          VS::Audio::Seq::secondaryMusicConfig) {
    state.secondary_reverb_depth = secondary->reverb_depth;
  }
  state.saved_music_id = VS::Audio::Seq::savedMusicConfig.music_id;
  return state;
}

void StoreMusicStart(const MusicStartState& state,
                     const LiveProgramMemory& memory) {
  VS::Audio::Seq::savedMusicConfig.music_id = state.saved_music_id;
  StoreMusicLayer(*VS::Audio::Seq::activeMusicConfig, state.layer);
  for (std::size_t i = 0; i < kMusicChannelCount; ++i) {
    StoreSequenceChannel(VS::Audio::Seq::musicChannels[i], state.channels[i],
                         memory);
  }
  StoreVoiceScheduler(VS::Audio::Mixer::voiceScheduler, state.scheduler);
  VS::Audio::Driver::controlLatches.update_flags = state.driver_update_flags;
}

// A loaded track's table at `position` in `memory`; null when it has none or
// it lies outside the sequence.
template <typename T>
T* TableAt(const std::optional<std::int64_t>& position,
           const LiveProgramMemory& memory, const char* table) {
  if (!position) return nullptr;
  if (*position < 0 || static_cast<std::uint64_t>(*position) >= memory.size) {
    ReportRefusal(table, "the track's table lies outside its sequence");
    return nullptr;
  }
  return reinterpret_cast<T*>(memory.base + *position);
}

MusicCommandState LoadMusicCommand() {
  MusicCommandState state;
  state.active = LoadMusicLayer(*VS::Audio::Seq::activeMusicConfig);
  if (const VS::Audio::MusicConfig* secondary =
          VS::Audio::Seq::secondaryMusicConfig) {
    state.secondary = LoadMusicLayer(*secondary);
  }
  state.saved_music_id = VS::Audio::Seq::savedMusicConfig.music_id;
  state.mix_behavior = VS::Audio::Driver::controlLatches.mix_behavior;
  state.master_fade = {VS::Audio::Seq::masterFade.value,
                       VS::Audio::Seq::masterFade.step,
                       VS::Audio::Seq::masterFade.ticks_remaining};
  state.music_loops_remaining = VS::Audio::Seq::musicLoopsRemaining;
  state.disc_volume = {VS::Audio::Seq::discVolume,
                       VS::Audio::Seq::discVolumeFadeStep,
                       VS::Audio::Seq::discVolumeFadeLength};
  return state;
}

// The saved layer's track is stored first: a layer that is the saved one
// stores its own track over it.
void StoreMusicCommand(const MusicCommandState& state) {
  VS::Audio::Seq::savedMusicConfig.music_id = state.saved_music_id;
  StoreMusicLayer(*VS::Audio::Seq::activeMusicConfig, state.active);
  if (VS::Audio::MusicConfig* secondary = VS::Audio::Seq::secondaryMusicConfig;
      secondary != nullptr && state.secondary &&
      secondary != VS::Audio::Seq::activeMusicConfig) {
    StoreMusicLayer(*secondary, *state.secondary);
  }
  VS::Audio::Driver::controlLatches.mix_behavior = state.mix_behavior;
  VS::Audio::Seq::masterFade.value = state.master_fade.value;
  VS::Audio::Seq::masterFade.step = state.master_fade.step;
  VS::Audio::Seq::masterFade.ticks_remaining =
      state.master_fade.ticks_remaining;
  VS::Audio::Seq::musicLoopsRemaining = state.music_loops_remaining;
  VS::Audio::Seq::discVolume = state.disc_volume.value;
  VS::Audio::Seq::discVolumeFadeStep = state.disc_volume.step;
  VS::Audio::Seq::discVolumeFadeLength = state.disc_volume.length;
}

MusicCommand CommandOf(const VS::Audio::CommandParams& params) {
  return {static_cast<std::uint32_t>(params.param1),
          params.param2,
          params.param3,
          params.param4,
          params.ext_param1,
          params.ext_param2};
}

void RestoreProgram(VS::Audio::AkaoSequenceFile* sequence,
                    const Content::AudioSequenceOwner& cue,
                    bool swap_with_saved);

// One music command over the live driver state. Every effect that takes the
// state stores it before and loads it after.
class LiveMusicHost final : public MusicHost {
 public:
  explicit LiveMusicHost(const VS::Audio::CommandParams* params)
      : params_(params) {}

  void LoadSequence(MusicCommandState& state) override {
    StoreMusicCommand(state);
    if (const auto cue = MusicForCommand(params_->param1)) {
      LiveStartMusicProgram(cue);
    } else {
      LiveLoadMusicSequence(Sequence());
    }
    state = LoadMusicCommand();
  }

  void RestoreSequence(MusicCommandState& state,
                       bool swap_with_saved) override {
    StoreMusicCommand(state);
    if (const auto cue = MusicForCommand(params_->param1)) {
      RestoreProgram(nullptr, cue, swap_with_saved);
    } else {
      LiveRestoreMusicSequence(Sequence(), swap_with_saved ? 1 : 0);
    }
    state = LoadMusicCommand();
  }

  void SaveSnapshot(MusicCommandState& state) override {
    StoreMusicCommand(state);
    VS::Audio::SaveMusicSnapshot();
    state = LoadMusicCommand();
  }

  void MapSavedInstrumentsToBaseBank(MusicCommandState& state) override {
    StoreMusicCommand(state);
    const auto flags =
        Same<std::uint32_t>(VS::Audio::Seq::savedMusicConfig.status_flags);
    for (VS::Audio::SeqChannel& channel : VS::Audio::Seq::savedMusicChannels) {
      Samples::LiveMapInstrumentToBaseBank(flags, &channel);
    }
    state = LoadMusicCommand();
  }

  void AttachSavedLayer(MusicCommandState& state) override {
    StoreMusicCommand(state);
    VS::Audio::Seq::secondaryMusicConfig = &VS::Audio::Seq::savedMusicConfig;
    VS::Audio::Seq::secondaryMusicChannels =
        std::data(VS::Audio::Seq::savedMusicChannels);
    state = LoadMusicCommand();
  }

  void ReleaseSavedVoiceConflicts(MusicCommandState& state) override {
    StoreMusicCommand(state);
    ReleaseLiveSavedVoiceConflicts();
    state = LoadMusicCommand();
  }

  void InvalidateMusicVolumes(MusicCommandState& state,
                              ChannelGroup group) override {
    VS::Audio::MusicConfig* config = VS::Audio::Seq::activeMusicConfig;
    VS::Audio::SeqChannel* channels = std::data(VS::Audio::Seq::musicChannels);
    if (group == ChannelGroup::kSecondaryMusic) {
      config = VS::Audio::Seq::secondaryMusicConfig;
      channels = VS::Audio::Seq::secondaryMusicChannels;
    }
    if (config == nullptr || channels == nullptr) return;
    StoreMusicCommand(state);
    SoundEffects::LiveInvalidateMusicChannelVolumes(config, channels);
    state = LoadMusicCommand();
  }

  void WriteDiscVolume(MusicCommandState& state) override {
    StoreMusicCommand(state);
    WriteLiveDiscVolume();
    state = LoadMusicCommand();
  }

  void Refuse(MusicRefusal refusal) override {
    if (refusal == MusicRefusal::kZeroLengthCrossfade) {
      ReportRefusal("CrossfadeMusicLayers",
                    "a crossfade of zero ticks runs over one tick");
    }
  }

 private:
  [[nodiscard]] VS::Audio::AkaoSequenceFile* Sequence() const {
    if (params_ == nullptr) return nullptr;
    return reinterpret_cast<VS::Audio::AkaoSequenceFile*>(params_->param1);
  }

  const VS::Audio::CommandParams* params_;
};

using CommandCore = void (*)(MusicCommandState&, MusicHost&,
                             const MusicCommand&);

void RunCommand(const char* operation, VS::Audio::CommandParams* params,
                CommandCore command) {
  if (params == nullptr || VS::Audio::Seq::activeMusicConfig == nullptr) {
    ReportRefusal(operation, "no command parameters or active music layer");
    return;
  }
  LiveMusicHost host(params);
  MusicCommandState state = LoadMusicCommand();
  command(state, host, CommandOf(*params));
  StoreMusicCommand(state);
}
}  // namespace

// decomp: SLUS_010.40 Sound_ResetChannel (src/SLUS_010.40/25AC.c:2499; was
// func_80015C9C)
void LiveResetSoundEffectChannel(VS::Audio::SeqChannel* channel,
                                 std::uint8_t* program_start) {
  const std::optional<LiveProgramMemory> region =
      LiveProgramRegion(program_start);
  const std::optional<Samples::InstrumentRecord> first_instrument =
      LiveInstrument(0);
  if (channel == nullptr || !region || !first_instrument) {
    ReportRefusal("ResetSoundEffectChannel",
                  "the program lies outside the sound-effect data");
    return;
  }
  SequenceChannel record = LoadSequenceChannel(*channel, *region);
  const LiveProgramMemory rest = region->From(program_start);
  ResetSoundEffectChannel(record,
                          static_cast<std::uint32_t>(region->size - rest.size),
                          *first_instrument);
  StoreSequenceChannel(*channel, record, *region);
}

void LiveStartMusicProgram(const Content::AudioSequenceOwner& cue) {
  auto* active = activeMusicConfig;
  const auto instrument = LiveInstrument(0);
  if (!cue || !active || !instrument) {
    ReportRefusal("StartMusicProgram", "missing music, layer or instrument");
    return;
  }
  auto state = LoadMusicStart({});
  if (!StartMusicProgram(state, cue->program, *instrument)) {
    ReportRefusal("StartMusicProgram", "invalid native music channel");
    return;
  }
  active->sequence_base = 0;
  active->patch_table = nullptr;
  active->keymap_table = nullptr;
  auto& playing = LiveSequences().playing;
  for (std::size_t i = 0; i < playing.size(); ++i) {
    const auto& record = state.channels.at(i);
    playing.at(i) = {};
    auto& channel = musicChannels[i];
    channel.program_counter = nullptr;
    channel.return_address = nullptr;
    channel.keymap = nullptr;
    std::ranges::fill(channel.loop_starts, nullptr);
    if (!record.idle) {
      playing.at(i) = {cue, record.program, std::nullopt};
    }
  }
  StoreMusicStart(state, {});
}

// decomp: SLUS_010.40 Sound_LoadAkaoSequence (src/SLUS_010.40/25AC.c:2548)
void LiveLoadMusicSequence(VS::Audio::AkaoSequenceFile* sequence) {
  VS::Audio::MusicConfig* active = VS::Audio::Seq::activeMusicConfig;
  const std::optional<LiveProgramMemory> memory = SequenceMemory(sequence);
  const std::optional<Samples::InstrumentRecord> first_instrument =
      LiveInstrument(0);
  if (active == nullptr || !memory || !first_instrument) {
    ReportRefusal("LoadMusicSequence",
                  "the track lies outside the sequence data");
    return;
  }
  MusicStartState state = LoadMusicStart(*memory);
  const LoadResult result =
      LoadMusicSequence(state, memory->View(), *first_instrument);
  if (result.status == LoadStatus::kHeaderOutside) {
    ReportRefusal("LoadMusicSequence",
                  "the sequence ends inside its header or channel offsets");
    return;
  }
  StoreMusicStart(state, *memory);
  LiveSequences().playing.fill({});
  active->sequence_base = reinterpret_cast<std::uintptr_t>(sequence);
  active->patch_table = TableAt<VS::Audio::AkaoSequenceFile>(
      result.tables.patch_table, *memory, "LoadMusicSequence");
  active->keymap_table = TableAt<std::uint16_t>(result.tables.keymap_table,
                                                *memory, "LoadMusicSequence");
  if (result.channels_outside != 0) {
    ReportRefusal("LoadMusicSequence",
                  "a channel's program starts outside the sequence");
  }
}

// decomp: SLUS_010.40 Sound_KillMusicContext (src/SLUS_010.40/25AC.c:2678; was
// Sound_KillMusicConfig)
void LiveReleaseMusicConfiguration(VS::Audio::MusicConfig* config,
                                   VS::Audio::SeqChannel* channels,
                                   unsigned music_id_filter) {
  if (config == nullptr || channels == nullptr) {
    ReportRefusal("ReleaseMusicConfiguration", "no music layer or channels");
    return;
  }
  std::uint32_t owned = 0;
  for (std::size_t voice = 0; voice < std::size(VS::Audio::Mixer::voiceOwners);
       ++voice) {
    if (VS::Audio::Mixer::voiceOwners[voice] == config) owned |= 1U << voice;
  }
  const LiveProgramMemory unchanged;
  MusicLayerState layer = LoadMusicLayer(*config);
  MusicChannels records;
  for (std::size_t i = 0; i < kMusicChannelCount; ++i) {
    records[i] = LoadSequenceChannel(channels[i], unchanged);
  }
  const std::optional<std::uint32_t> released =
      ReleaseMusicConfiguration(layer, records, owned, music_id_filter);
  if (!released) return;
  if (channels == std::data(musicChannels)) LiveSequences().playing.fill({});
  if (channels == std::data(savedMusicChannels)) LiveSequences().saved.fill({});
  StoreMusicLayer(*config, layer);
  for (std::size_t i = 0; i < kMusicChannelCount; ++i) {
    StoreSequenceChannel(channels[i], records[i], unchanged);
  }
  for (std::size_t voice = 0; voice < std::size(VS::Audio::Mixer::voiceOwners);
       ++voice) {
    if ((*released & (1U << voice)) == 0) continue;
    VS::Audio::Mixer::voiceOwners[voice] = nullptr;
    Driver::SetLiveVoiceReleaseRateAndMode(static_cast<int>(voice),
                                           kReleaseRate, kReleaseMode);
  }
}

// decomp: SLUS_010.40 Sound_SetMusicSequence (src/SLUS_010.40/25AC.c:3016)
// The original moves every program pointer of the restored track by the
// distance between the old and new sequence; here each pointer into the old
// sequence moves to the same offset in the new one, and pointers elsewhere
// keep their value.
void LiveRestoreMusicSequence(VS::Audio::AkaoSequenceFile* sequence,
                              int swap_with_saved) {
  RestoreProgram(sequence, {}, swap_with_saved != 0);
}

namespace {
void RestoreProgram(VS::Audio::AkaoSequenceFile* sequence,
                    const Content::AudioSequenceOwner& cue,
                    bool swap_with_saved) {
  const auto memory =
      cue ? LiveProgramMemory{}
          : SequenceMemory(sequence).value_or(LiveProgramMemory{});
  const auto header = cue && cue->program.music
                          ? std::optional{MusicHeader(*cue->program.music)}
                          : ReadSequenceHeader(memory.View());
  if (VS::Audio::Seq::activeMusicConfig == nullptr || !header) {
    ReportRefusal("RestoreMusicSequence",
                  "the track lies outside the sequence data");
    return;
  }
  if (cue) {
    const auto& saved = LiveSequences().saved;
    const auto mask = Same<std::uint32_t>(savedMusicConfig.active_channels);
    for (std::size_t i = 0; i < saved.size(); ++i) {
      if ((mask & (1U << i)) &&
          (!saved.at(i).owner || saved.at(i).owner->id != cue->id)) {
        ReportRefusal("RestoreMusicSequence",
                      "saved channel does not belong to the selected cue");
        return;
      }
    }
  }
  VS::Audio::RestoreMusicSnapshot(swap_with_saved ? 1 : 0);
  VS::Audio::MusicConfig* active = VS::Audio::Seq::activeMusicConfig;
  const LiveProgramMemory previous{
      reinterpret_cast<std::uint8_t*>(
          VS::Audio::Seq::primaryMusicConfig.sequence_base),
      memory.size};
  const auto playing = Same<std::uint32_t>(active->active_channels);
  const LiveProgramMemory unchanged;
  MusicStartState state = LoadMusicStart(unchanged);
  for (std::size_t i = 0; i < kMusicChannelCount; ++i) {
    if ((playing & (1U << i)) == 0) continue;
    SequenceChannel& record = state.channels[i];
    if (cue) {
      record.program = LiveSequences().playing.at(i).position;
      continue;
    }
    record = LoadSequenceChannel(VS::Audio::Seq::musicChannels[i], previous);
    if (!record.idle && record.program.counter == kOutsideProgram) {
      ReportRefusal("RestoreMusicSequence",
                    "a channel's program lies outside the restored track");
      record.idle = true;
    }
  }
  if (!cue) {
    Rebase(active->patch_table, previous, memory);
    Rebase(active->keymap_table, previous, memory);
    active->sequence_base = reinterpret_cast<std::uintptr_t>(sequence);
  }
  const std::uint32_t remapped =
      RestoreMusicSequence(state, *header, swap_with_saved);
  VS::Audio::Seq::savedMusicConfig.music_id = state.saved_music_id;
  StoreMusicLayer(*active, state.layer);
  for (std::size_t i = 0; i < kMusicChannelCount; ++i) {
    VS::Audio::SeqChannel& channel = VS::Audio::Seq::musicChannels[i];
    const bool moved = (playing & (1U << i)) != 0;
    StoreSequenceChannel(channel, state.channels[i],
                         moved ? memory : unchanged);
    if (moved && !cue) Rebase(channel.keymap, previous, memory);
    if (!moved) LiveSequences().playing.at(i) = {};
  }
  if (!swap_with_saved) LiveSequences().saved.fill({});
  StoreVoiceScheduler(VS::Audio::Mixer::voiceScheduler, state.scheduler);
  VS::Audio::Driver::controlLatches.update_flags = state.driver_update_flags;
  for (std::size_t i = 0; i < kMusicChannelCount; ++i) {
    if ((remapped & (1U << i)) != 0) {
      Samples::LiveMapInstrumentToAlternateBank(
          Same<std::uint32_t>(active->status_flags),
          &VS::Audio::Seq::musicChannels[i]);
    }
  }
}

}  // namespace

// decomp: SLUS_010.40 Sound_Cmd_10_StartFieldMusic
// (src/SLUS_010.40/25AC.c:3136)
void LiveStartOrResumeMusic(VS::Audio::CommandParams* params) {
  RunCommand("StartOrResumeMusic", params, &StartOrResumeMusic);
}

// decomp: SLUS_010.40 Sound_Cmd_40_PushMusicState (src/SLUS_010.40/25AC.c:3147)
void LiveSaveCurrentMusic(VS::Audio::CommandParams* params) {
  if (VS::Audio::Seq::activeMusicConfig == nullptr) {
    ReportRefusal("SaveCurrentMusic", "no active music layer");
    return;
  }
  LiveMusicHost host(params);
  MusicCommandState state = LoadMusicCommand();
  SaveCurrentMusic(state, host);
  StoreMusicCommand(state);
}

// decomp: SLUS_010.40 Sound_Cmd_19_SetMusicLevelImmediate
// (src/SLUS_010.40/25AC.c:3162; was Sound_Cmd_19_Unk)
void LiveStartMusicLayer(VS::Audio::CommandParams* params) {
  RunCommand("StartMusicLayer", params, &StartMusicLayer);
}

// decomp: SLUS_010.40 Sound_Cmd_1A_StartMasterAndMusicVolumeFade
// (src/SLUS_010.40/25AC.c:3181; was Sound_Cmd_1A_Unk)
void LiveCrossfadeMusicLayers(VS::Audio::CommandParams* params) {
  RunCommand("CrossfadeMusicLayers", params, &CrossfadeMusicLayers);
}

// decomp: SLUS_010.40 Sound_Cmd_12_PlayFieldMusicLooped
// (src/SLUS_010.40/25AC.c:3216; was Sound_Cmd_12_unk)
void LiveStartMusicWithLoopCounter(VS::Audio::CommandParams* params) {
  RunCommand("StartMusicWithLoopCounter", params, &StartMusicWithLoopCounter);
}

// decomp: SLUS_010.40 Sound_Cmd_C0_SetMasterVolumeByMusicId
// (src/SLUS_010.40/25AC.c:3304; was Sound_Cmd_C0_unk)
void LiveSetMusicVolume(VS::Audio::CommandParams* params) {
  RunCommand("SetMusicVolume", params, &SetMusicVolume);
}

// decomp: SLUS_010.40 Sound_Cmd_C1_FadeMasterVolumeByMusicId
// (src/SLUS_010.40/25AC.c:3328; was Sound_Cmd_C1_unk)
void LiveFadeMusicVolume(VS::Audio::CommandParams* params) {
  RunCommand("FadeMusicVolume", params, &FadeMusicVolume);
}

// decomp: SLUS_010.40 Sound_Cmd_C2_FadeMasterVolumeFromByMusicId
// (src/SLUS_010.40/25AC.c:3365; was Sound_Cmd_C2_unk)
void LiveFadeMusicVolumeFrom(VS::Audio::CommandParams* params) {
  RunCommand("FadeMusicVolumeFrom", params, &FadeMusicVolumeFrom);
}

// decomp: SLUS_010.40 Sound_Cmd_C8_SetCdVolume (src/SLUS_010.40/25AC.c:3398;
// was Sound_Cmd_C8_unk)
void LiveSetDiscVolume(VS::Audio::CommandParams* params) {
  RunCommand("SetDiscVolume", params, &SetDiscVolume);
}

// decomp: SLUS_010.40 Sound_Cmd_C9_FadeCdVolume (src/SLUS_010.40/25AC.c:3405;
// was Sound_Cmd_C9_unk)
void LiveFadeDiscVolume(VS::Audio::CommandParams* params) {
  RunCommand(
      "FadeDiscVolume", params,
      [](MusicCommandState& state, MusicHost& /*host*/,
         const MusicCommand& command) { FadeDiscVolume(state, command); });
}

// decomp: SLUS_010.40 Sound_Cmd_CA_FadeCdVolumeFrom
// (src/SLUS_010.40/25AC.c:3419; was Sound_Cmd_CA_unk)
void LiveFadeDiscVolumeFrom(VS::Audio::CommandParams* params) {
  RunCommand(
      "FadeDiscVolumeFrom", params,
      [](MusicCommandState& state, MusicHost& /*host*/,
         const MusicCommand& command) { FadeDiscVolumeFrom(state, command); });
}
}  // namespace VS::Audio::Seq
