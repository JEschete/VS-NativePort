// Hand-maintained (tools/port/owned.csv).
// Live binding for SoundPlayback.hpp: the sound driver, D_800378C0 and
// func_80018C30, the active, secondary and saved music layers, the voice
// scheduler, the sound-effect channels, the cutscene stream's voices, the
// music sample bank ids and the shared sound-effect tables.
#include "Audio/SoundPlaybackLive.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <variant>

#include "Audio/Control/SoundControl.hpp"
#include "Audio/Cutscene/Stream.hpp"
#include "Audio/Driver/SoundDriver.hpp"
#include "Audio/MixControlLive.hpp"
#include "Audio/Mixer/VoiceMixer.hpp"
#include "Audio/Playback/SoundPlayback.hpp"
#include "Audio/Samples/SampleBanks.hpp"
#include "Audio/Seq/Channel.hpp"
#include "Audio/SeqControlCommands.hpp"
#include "Audio/SeqRecordsLive.hpp"
#include "Audio/SequenceSlots.hpp"
#include "Audio/SoundControlLive.hpp"
#include "Audio/SoundDriverLive.hpp"
#include "Audio/SoundEffectBank.hpp"
#include "Audio/SoundEffects/SoundEffects.hpp"
#include "Audio/SoundPlayback.hpp"
#include "Legacy/Psx.hpp"

namespace VS::Audio::Playback {
namespace {
static_assert(std::size(VS::Audio::SoundEffects::channels) >=
              kEffectVoiceCount);
static_assert(sizeof(*VS::Audio::Playback::soundEffectProgramOffsets) ==
              sizeof(std::uint32_t));
static_assert(sizeof(*VS::Audio::Playback::soundEffectBankSelectors) ==
              sizeof(std::uint16_t));

// The bound shared sound-effect tables (BindLiveEffectTables).
std::optional<LiveEffectTables> boundTables;

const char* RefusalReason(PlaybackRefusal refusal) {
  switch (refusal) {
    case PlaybackRefusal::kEffectTablesUnbound:
      return "no shared sound-effect tables are bound";
    case PlaybackRefusal::kEffectOutOfRange:
      return "the effect id lies past the bound sound-effect tables";
    case PlaybackRefusal::kProgramUnreadable:
      return "the effect program lies outside the sequence memory";
    case PlaybackRefusal::kBlobTooSmall:
      return "the sound-effect blob is shorter than its tables";
    case PlaybackRefusal::kBlobMisaligned:
      return "the sound-effect blob's tables are not word aligned";
  }
  return "refused";
}

std::uint8_t* Pointer(DataRef data) {
  return std::bit_cast<std::uint8_t*>(static_cast<std::uintptr_t>(data));
}

DataRef Reference(const void* data) {
  return static_cast<DataRef>(std::bit_cast<std::uintptr_t>(data));
}

// The memory from `start` to the end of the sequence memory it lies in.
std::span<std::byte> SequenceBytes(std::uint8_t* start) {
  const std::optional<Seq::LiveProgramMemory> region =
      Seq::LiveProgramRegion(start);
  if (!region) return {};
  const Seq::LiveProgramMemory from = region->From(start);
  return {reinterpret_cast<std::byte*>(from.base), from.size};
}

template <typename Element>
bool Aligned(std::span<std::byte> bytes) {
  return std::bit_cast<std::uintptr_t>(bytes.data()) % alignof(Element) == 0;
}

template <typename Element>
std::span<Element> Elements(std::span<std::byte> bytes) {
  return {reinterpret_cast<Element*>(bytes.data()),
          bytes.size() / sizeof(Element)};
}

class LivePlayback final : public PlaybackHost {
 public:
  explicit LivePlayback(const char* operation) : operation_(operation) {}

  void StartDriver() override { Driver::LiveStart(); }
  void StopDriver() override { Driver::LiveStop(); }

  CommandResult Dispatch(Command command,
                         const CommandArguments& arguments) override {
    VS::Audio::DriverArguments& words = VS::Audio::Driver::commandArguments;
    LiveWriteCommandArguments(arguments);
    const auto code = static_cast<unsigned>(command);
    CommandResult result;
    if (arguments.second_sequence != DataRef::kNone) {
      words.param2 = 0;
      result.value =
          Mixer::LiveDispatchCommand(code, Pointer(arguments.second_sequence));
    } else {
      result.value = Mixer::LiveDispatchCommand(code);
    }
    result.first = static_cast<std::uint32_t>(ArgumentWord(words.first));
    result.second = static_cast<std::uint32_t>(words.param2);
    return result;
  }

  void SetMusicVolume(std::uint32_t music_id, std::int32_t volume) override {
    Control::LiveSetMusicVolume(music_id, volume);
  }

  PlaybackStatus Status() override {
    PlaybackStatus status;
    if (VS::Audio::Seq::activeMusicConfig != nullptr) {
      status.active = Seq::LoadMusicLayer(*VS::Audio::Seq::activeMusicConfig);
    } else {
      Seq::ReportRefusal(operation_, "no music layer is active");
    }
    if (VS::Audio::Seq::secondaryMusicConfig != nullptr) {
      status.secondary =
          Seq::LoadMusicLayer(*VS::Audio::Seq::secondaryMusicConfig);
    }
    status.transition_queued = VS::Audio::Seq::pendingMusicData.param1 != 0;
    status.active_voices = VS::Audio::Mixer::voiceScheduler.active_voices;
    status.stream_voices = VS::Audio::Cutscene::streamState.voice_mask;
    status.tempo_slide_length = VS::Audio::Mixer::tempoScaleSlideLength;
    status.pitch_slide_length = VS::Audio::Mixer::musicPitchScaleSlideLength;
    return status;
  }

  EffectVoice EffectVoiceAt(std::size_t voice) override {
    if (voice >= kEffectVoiceCount) return {};
    const VS::Audio::SeqChannel& channel =
        VS::Audio::SoundEffects::channels[voice];
    return {.tags = channel.effect_tags,
            .effect = static_cast<EffectSelector>(
                static_cast<std::intptr_t>(channel.effect_id))};
  }

  std::span<const std::byte> ProgramBytes(DataRef data) override {
    return SequenceBytes(Pointer(data));
  }

  std::optional<EffectTables> Tables() override {
    const std::optional<LiveEffectTables> tables = BoundLiveEffectTables();
    if (!tables) return std::nullopt;
    return EffectTables{.program_offsets = tables->program_offsets,
                        .bank_selectors = tables->bank_selectors};
  }

  bool BindTables(const EffectProgramBlob& blob) override {
    if (!Aligned<std::uint32_t>(blob.program_offsets) ||
        !Aligned<std::uint16_t>(blob.bank_selectors)) {
      return false;
    }
    BindLiveEffectTables(
        {.program_offsets = Elements<std::uint32_t>(blob.program_offsets),
         .bank_selectors = Elements<std::uint16_t>(blob.bank_selectors),
         .program_data = Elements<std::uint8_t>(blob.program_data)});
    return true;
  }

  void ClearSavedMusicId() override {
    VS::Audio::Seq::savedMusicConfig.music_id = 0;
    if (VS::Audio::Seq::secondaryMusicConfig !=
        &VS::Audio::Seq::savedMusicConfig) {
      LiveSequences().saved.fill({});
    }
  }

  MusicBankIds MusicBanks() override {
    return {
        .bank = VS::Audio::Samples::musicSampleBankIds.bank_id,
        .alternate = VS::Audio::Samples::musicSampleBankIds.alternate_bank_id};
  }

  void Refuse(PlaybackRefusal refusal) override {
    Seq::ReportRefusal(operation_, RefusalReason(refusal));
  }

 private:
  const char* operation_;
};
}  // namespace

void BindLiveEffectTables(const LiveEffectTables& tables) {
  boundTables = tables;
  VS::Audio::Playback::soundEffectProgramOffsets =
      tables.program_offsets.data();
  VS::Audio::Playback::soundEffectBankSelectors = tables.bank_selectors.data();
  VS::Audio::Playback::soundEffectProgramData = tables.program_data.data();
}

std::optional<LiveEffectTables> BoundLiveEffectTables() {
  if (!boundTables || boundTables->program_offsets.data() == nullptr ||
      boundTables->program_offsets.data() !=
          VS::Audio::Playback::soundEffectProgramOffsets ||
      boundTables->bank_selectors.data() !=
          VS::Audio::Playback::soundEffectBankSelectors) {
    return std::nullopt;
  }
  return boundTables;
}

ScopedLiveEffectTables::ScopedLiveEffectTables(const LiveEffectTables& tables)
    : saved_binding_(boundTables),
      saved_offsets_(VS::Audio::Playback::soundEffectProgramOffsets),
      saved_selectors_(VS::Audio::Playback::soundEffectBankSelectors),
      saved_program_data_(VS::Audio::Playback::soundEffectProgramData) {
  BindLiveEffectTables(tables);
}

ScopedLiveEffectTables::~ScopedLiveEffectTables() {
  boundTables = saved_binding_;
  VS::Audio::Playback::soundEffectProgramOffsets = saved_offsets_;
  VS::Audio::Playback::soundEffectBankSelectors = saved_selectors_;
  VS::Audio::Playback::soundEffectProgramData = saved_program_data_;
}

// decomp: SLUS_010.40 InitSound (src/SLUS_010.40/25AC.c:196)
int LiveInitialize() {
  LivePlayback host("Initialize");
  return Initialize(host);
}

// decomp: SLUS_010.40 TeardownSound (src/SLUS_010.40/25AC.c:202)
int LiveShutdown() {
  LivePlayback host("Shutdown");
  return Shutdown(host);
}

// decomp: SLUS_010.40 Sound_BindAkaoSfxBlob (src/SLUS_010.40/25AC.c:208)
int LiveBindSoundEffectPrograms(void* blob) {
  LivePlayback host("BindSoundEffectPrograms");
  return BindSoundEffectPrograms(
      host, SequenceBytes(static_cast<std::uint8_t*>(blob)));
}

// decomp: SLUS_010.40 Sound_GetMusicVolumeById (src/SLUS_010.40/25AC.c:244; was
// func_80011EBC)
int LiveMusicVolume(unsigned music_id) {
  LivePlayback host("MusicVolume");
  return MusicVolume(host, music_id);
}

// decomp: SLUS_010.40 Sound_GetLoadedMusicBankIds (src/SLUS_010.40/25AC.c:257;
// was func_80011F08)
int LivePackedMusicSampleBankIds() {
  LivePlayback host("PackedMusicSampleBankIds");
  return PackedMusicSampleBankIds(host);
}

// decomp: SLUS_010.40 Sound_GetMusicPosition (src/SLUS_010.40/25AC.c:279; was
// func_80011F90)
int LiveMusicPosition() {
  LivePlayback host("MusicPosition");
  return MusicPosition(host);
}

// decomp: SLUS_010.40 Sound_StartFieldMusic (src/SLUS_010.40/25AC.c:287; was
// func_80011FB4)
unsigned LiveStartMusic(void* sequence) {
  LivePlayback host("StartMusic");
  return StartMusic(host, Reference(sequence));
}

// decomp: SLUS_010.40 Sound_StopMusicById (src/SLUS_010.40/25AC.c:293; was
// func_80011FDC)
void LiveStopMusic(unsigned music_id) {
  LivePlayback host("StopMusic");
  StopMusic(host, music_id);
}

// decomp: SLUS_010.40 Sound_PushMusicState (src/SLUS_010.40/25AC.c:299; was
// func_80012004)
void LiveSaveMusicState() {
  LivePlayback host("SaveMusicState");
  SaveMusicState(host);
}

// decomp: SLUS_010.40 Sound_ClearSuspendedMusic (src/SLUS_010.40/25AC.c:301;
// was func_80012024)
int LiveInvalidateSavedMusicId() {
  LivePlayback host("InvalidateSavedMusicId");
  return InvalidateSavedMusicId(host);
}

// decomp: SLUS_010.40 Sound_StartMasterAndMusicVolumeFade
// (src/SLUS_010.40/25AC.c:319; was func_80012080)
unsigned LiveCrossfadeMusic(void* sequence, unsigned fade_ticks,
                            int target_volume) {
  LivePlayback host("CrossfadeMusic");
  return CrossfadeMusic(host, Reference(sequence), fade_ticks, target_volume);
}

// decomp: SLUS_010.40 Sound_QueueMusic (src/SLUS_010.40/25AC.c:334; was
// func_800120E8)
unsigned LiveQueueMusicTransition(void* sequence) {
  LivePlayback host("QueueMusicTransition");
  return QueueMusicTransition(host, Reference(sequence));
}

// decomp: SLUS_010.40 Sound_PlaySfx (src/SLUS_010.40/25AC.c:353; was
// func_8001217C)
int LivePlaySoundEffect(std::uint32_t effect_id, int effect_tag, int pan,
                        int volume) {
  LivePlayback host("PlaySoundEffect");
  if (LiveSequences().shared) {
    const auto id = effect_id & kEffectIdMask;
    const auto cue = SharedSound(id);
    if (!cue.sound) return -1;
    host.Dispatch(
        Command::kPlaySoundEffect,
        {.first = static_cast<std::intptr_t>(id),
         .second = static_cast<std::uint32_t>(effect_tag) & kEffectTagMask,
         .third = static_cast<std::uint32_t>(pan) & kPanMask,
         .fourth = static_cast<std::uint32_t>(volume) & kVolumeMask});
    return static_cast<int>(id);
  }
  return PlaySoundEffect(host, static_cast<std::uint32_t>(effect_id),
                         effect_tag, pan, volume);
}

// decomp: SLUS_010.40 Sound_PlaySfxFromPointer (src/SLUS_010.40/25AC.c:366; was
// func_800121F0)
std::uintptr_t LivePlaySoundEffectBlob(void* program, int effect_tag, int pan,
                                       int volume) {
  LivePlayback host("PlaySoundEffectBlob");
  if (BoundSound(Reference(program)).sound) {
    host.Dispatch(
        Command::kPlaySoundEffectProgram,
        {.first = Reference(program),
         .second = static_cast<std::uint32_t>(effect_tag) & kEffectTagMask,
         .third = static_cast<std::uint32_t>(pan) & kPanMask,
         .fourth = static_cast<std::uint32_t>(volume) & kVolumeMask});
    return static_cast<std::uintptr_t>(Reference(program));
  }
  const std::optional<DataRef> played =
      PlaySoundEffectBlob(host, Reference(program), effect_tag, pan, volume);
  if (!played) return static_cast<std::uintptr_t>(-1);
  return static_cast<std::uintptr_t>(*played);
}

// decomp: SLUS_010.40 Sound_EvictSfx (src/SLUS_010.40/25AC.c:382; was
// func_80012288)
void LiveStopSoundEffects(std::intptr_t selector, int effect_tag_mask) {
  LivePlayback host("StopSoundEffects");
  StopSoundEffects(host, static_cast<EffectSelector>(selector),
                   effect_tag_mask);
}

// decomp: SLUS_010.40 Sound_GetPlayingSfxByGroup (src/SLUS_010.40/25AC.c:422;
// was func_80012358)
std::intptr_t LiveSoundEffectIdForTag(int effect_tag) {
  LivePlayback host("SoundEffectIdForTag");
  return static_cast<std::intptr_t>(SoundEffectIdForTag(host, effect_tag));
}

// decomp: SLUS_010.40 Sound_SfxHasVoiceFlag (src/SLUS_010.40/25AC.c:440; was
// func_800123C8)
int LiveSharedEffectUsesTags(std::int32_t effect_id) {
  if (LiveSequences().shared) {
    const auto cue = SharedSound(static_cast<std::uint32_t>(effect_id));
    return cue.sound && cue.sound->uses_tags ? 1 : 0;
  }
  LivePlayback host("UsesSoundEffectTags");
  return UsesSoundEffectTags(
      host, SharedEffect{.id = static_cast<std::uint32_t>(effect_id)});
}

// decomp: SLUS_010.40 Sound_SfxHasVoiceFlag (src/SLUS_010.40/25AC.c:440; was
// func_800123C8)
int LiveProgramUsesTags(void* program) {
  if (auto cue = BoundSound(Reference(program)); cue.sound) {
    return cue.sound->uses_tags ? 1 : 0;
  }
  LivePlayback host("UsesSoundEffectTags");
  return UsesSoundEffectTags(host, Reference(program));
}

// decomp: SLUS_010.40 Sound_SetSpeakerMode (src/SLUS_010.40/25AC.c:451; was
// vs_sound_setMonoSound)
void LiveSetMonoOutput(int mono_enabled) {
  LivePlayback host("SetMonoOutput");
  SetMonoOutput(host, mono_enabled);
}

void LiveWriteCommandArguments(const CommandArguments& arguments) {
  VS::Audio::DriverArguments& words = VS::Audio::Driver::commandArguments;
  if (!std::holds_alternative<std::monostate>(arguments.first)) {
    words.first = arguments.first;
  }
  if (arguments.second) words.param2 = static_cast<int>(*arguments.second);
  if (arguments.third) words.param3 = static_cast<int>(*arguments.third);
  if (arguments.fourth) words.param4 = static_cast<int>(*arguments.fourth);
}
}  // namespace VS::Audio::Playback
