// Hand-maintained (tools/port/owned.csv).
// Binds the typed event script sound commands (ScriptAudioCommands.cpp) to the
// event VM's opcode slots, the sound effect, bank and music mixers and the
// event's music slot and ambience state.
#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include "Audio/ActorSoundLive.hpp"
#include "Audio/MusicLive.hpp"
#include "Audio/SfxLive.hpp"
#include "Audio/SoundBanksLive.hpp"
#include "Core/Diagnostics.hpp"
#include "Event/ScriptAudio.hpp"
#include "Event/ScriptAudioCommands.hpp"
#include "Event/ScriptAudioOpcodes.hpp"
#include "Event/ScriptVmLive.hpp"
#include "Field/RoomLoadingLive.hpp"
#include "Field/RoomLoadingLiveState.hpp"
#include "Legacy/Psx.hpp"

namespace {
namespace event = VS::Event;
namespace audio = VS::Audio;

const char* RefusalText(event::ScriptAudioRefusal refusal) {
  switch (refusal) {
    case event::ScriptAudioRefusal::kSfxSource:
      return "a sound source past the channel groups";
    case event::ScriptAudioRefusal::kShortCommand:
      return "an instruction shorter than its operands";
  }
  return "an unknown request";
}

int Group(std::uint32_t group) { return static_cast<int>(group); }

class LiveScriptAudioHost final : public event::ScriptAudioHost {
 public:
  void Refuse(event::ScriptAudioRefusal refusal, int value) override {
    VS::Core::Warnf("event", "Script sound command refused %s (%d)",
                    RefusalText(refusal), value);
  }

  [[nodiscard]] int ResolveActor(std::uint16_t reference) override {
    return VS::Event::ResolveLiveScriptActorReference(reference);
  }
  [[nodiscard]] bool SkipActive() const override {
    return event::LiveCutsceneSkipping();
  }

  [[nodiscard]] std::uint8_t MusicSlot() const override {
    return static_cast<std::uint8_t>(event::musicSlot);
  }
  void SetMusicSlot(std::uint8_t slot) override {
    event::musicSlot = static_cast<char>(slot);
  }
  [[nodiscard]] bool AmbientSoundSuspended() const override {
    return event::isAmbientSoundSuspended != 0;
  }
  void SetSuspendedAmbientSound(std::int16_t sound) override {
    event::suspendedAmbientSoundId = sound;
  }

  void PlaySfx(std::uint32_t group, int effect, int pan, int volume) override {
    audio::LivePlaySfx(Group(group), effect, pan, volume);
  }
  void PlaySfxCentered(std::uint32_t group, int effect) override {
    audio::LivePlaySfxCentered(Group(group), effect);
  }
  void FadeSfxVolume(std::uint32_t group, int effect, int volume,
                     int ticks) override {
    audio::LiveFadeSfxVolume(Group(group), effect, volume, ticks);
  }
  void FadeSfxPitch(std::uint32_t group, int effect, int pitch_scale,
                    int ticks) override {
    audio::LiveFadeSfxPitch(Group(group), effect, pitch_scale, ticks);
  }
  void FadeSfxPan(std::uint32_t group, int effect, int pan,
                  int ticks) override {
    audio::LiveFadeSfxPan(Group(group), effect, pan, ticks);
  }
  void StopSfx(std::uint32_t group, int effect) override {
    audio::LiveStopSfx(Group(group), effect);
  }
  void StopAllSfx() override { audio::LiveStopAllSfxPlayback(); }
  void PlayActorSound(int actor, int sound) override {
    audio::LivePlayActorScriptSound(actor, sound);
  }

  void LoadSfxBank(int bank, unsigned slot) override {
    audio::LiveLoadSfxBankSlot(bank, slot);
  }
  [[nodiscard]] int PollSfxBankLoad(unsigned slot) override {
    return audio::LivePollSfxBankSlotLoad(slot);
  }
  void FreeSfxBank(unsigned slot) override { audio::LiveFreeSfxBankSlot(slot); }
  void SelectSfxBank(int slot) override { audio::LiveSelectSfxBankSlot(slot); }
  void LoadWaveBank(int bank) override { audio::LiveLoadMappedWaveBank(bank); }
  [[nodiscard]] int UpdateWaveBankLoad() override {
    return audio::LiveUpdateWaveBankLoad();
  }
  [[nodiscard]] int ZoneSoundFile() override {
    return VS::Field::LiveZoneSoundFileId();
  }

  void LoadMusic(int music, int slot) override {
    audio::LiveLoadMusicSlot(music, slot);
  }
  [[nodiscard]] int PollMusicLoad(unsigned slot) override {
    return audio::LivePollMusicSlotLoad(slot);
  }
  void FreeMusic(int slot) override { audio::LiveFreeMusicSlot(slot); }
  void PlayMusic(int slot, int volume, int ticks) override {
    audio::LivePlayMusicSlot(slot, volume, ticks);
  }
  void CrossfadeMusic(int slot, int volume, unsigned ticks) override {
    audio::LiveCrossfadeMusicSlot(slot, volume, ticks);
  }
  void ResumeMusic(int slot) override { audio::LiveResumeMusicSlot(slot); }
  void FadeMusicVolume(int slot, int volume, int ticks) override {
    audio::LiveFadeMusicSlotVolume(slot, volume, ticks);
  }
  void FadeMusicTempo(int slot, int scale, int ticks) override {
    audio::LiveFadeMusicSlotTempo(slot, scale, ticks);
  }
  void FadeMusicPitch(int slot, int scale, int ticks) override {
    audio::LiveFadeMusicSlotPitch(slot, scale, ticks);
  }
  void StopMusic(int slot) override { audio::LiveStopMusicSlotPlayback(slot); }
  [[nodiscard]] int QueryMusicVolume(int slot) override {
    return audio::LiveQueryMusicSlotVolume(slot);
  }
  [[nodiscard]] int MusicVolume(int slot) override {
    return audio::LiveMusicSlotVolume(slot);
  }
  [[nodiscard]] int MusicBeatPosition() override {
    return audio::LiveMusicBeatPosition();
  }
  void SaveMusicState() override { audio::LiveSaveMusicPlaybackState(); }
  void SetMusicJumpThreshold(int threshold) override {
    audio::LiveSetMusicJumpThreshold(threshold);
  }
};

using Handler = event::ScriptStep (*)(event::ScriptCommand,
                                      event::ScriptAudioHost&);

event::ScriptFlow RunCommand(Handler handler,
                             const event::ScriptInstruction& instruction,
                             std::size_t length, event::ScriptVmHost& vm) {
  const auto operands = event::InstructionOperands(instruction, length, vm);
  if (!operands) {
    return event::ScriptFlow::Of(event::ScriptFlowKind::kStop);
  }
  LiveScriptAudioHost host;
  return event::FlowOf(handler(*operands, host));
}
}  // namespace

// decomp: vs_battle_script_80_playSfx (src/BATTLE/BATTLE.PRG/4DEA8.c:2928; was
// func_800BA2E0), opcode 0x80
VS::Event::ScriptFlow VS::Event::ScriptPlaySoundCommandOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::ScriptPlaySoundCommand, instruction,
                    event::kPlaySoundLength, vm);
}

// decomp: vs_battle_script_81 (src/BATTLE/BATTLE.PRG/4DEA8.c:2940; was
// func_800BA35C), opcode 0x81
VS::Event::ScriptFlow VS::Event::CommandPlayActorSfxOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandPlayActorSfx, instruction,
                    event::kPlayActorSfxLength, vm);
}

// decomp: vs_battle_script_82_fadeSfxVolume
// (src/BATTLE/BATTLE.PRG/4DEA8.c:2946; was func_800BA39C), opcode 0x82
VS::Event::ScriptFlow VS::Event::CommandSlideSfxVolumeOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandSlideSfxVolume, instruction,
                    event::kSlideSfxVolumeLength, vm);
}

// decomp: vs_battle_script_83_stopAllSfx (src/BATTLE/BATTLE.PRG/4DEA8.c:2952;
// was func_800BA3E4), opcode 0x83
VS::Event::ScriptFlow VS::Event::CommandStopAllSfxOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandStopAllSfx, instruction,
                    event::kStopAllSfxLength, vm);
}

// decomp: vs_battle_script_84_evictSfx (src/BATTLE/BATTLE.PRG/4DEA8.c:2958; was
// func_800BA404), opcode 0x84
VS::Event::ScriptFlow VS::Event::CommandStopSfxOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandStopSfx, instruction, event::kStopSfxLength,
                    vm);
}

// decomp: vs_battle_script_85_loadSfxSlot (src/BATTLE/BATTLE.PRG/4DEA8.c:2964;
// was vs_battle_script_loadSfxSlot), opcode 0x85
VS::Event::ScriptFlow VS::Event::CommandLoadSfxSlotOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandLoadSfxSlot, instruction,
                    event::kLoadSfxSlotLength, vm);
}

// decomp: vs_battle_script_86_freeSfxSlot (src/BATTLE/BATTLE.PRG/4DEA8.c:2970;
// was vs_battle_script_freeSfxSlot), opcode 0x86
VS::Event::ScriptFlow VS::Event::CommandWaitSfxSlotReleaseOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandWaitSfxSlotRelease, instruction,
                    event::kWaitSfxSlotReleaseLength, vm);
}

// decomp: vs_battle_script_87_freeSfx (src/BATTLE/BATTLE.PRG/4DEA8.c:2975; was
// vs_battle_script_freeSfx), opcode 0x87
VS::Event::ScriptFlow VS::Event::CommandFreeSfxOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandFreeSfx, instruction, event::kFreeSfxLength,
                    vm);
}

// decomp: vs_battle_script_88_setCurrentSfx
// (src/BATTLE/BATTLE.PRG/4DEA8.c:2981; was vs_battle_script_setCurrentSfx),
// opcode 0x88
VS::Event::ScriptFlow VS::Event::CommandSelectSfxBankOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandSelectSfxBank, instruction,
                    event::kSelectSfxBankLength, vm);
}

// decomp: vs_battle_script_89_loadSoundFile
// (src/BATTLE/BATTLE.PRG/4DEA8.c:2987; was vs_battle_script_loadSoundFile),
// opcode 0x89
VS::Event::ScriptFlow VS::Event::CommandLoadEventMusicOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandLoadEventMusic, instruction,
                    event::kLoadEventMusicLength, vm);
}

// decomp: vs_battle_script_8F_crossfadeMusic
// (src/BATTLE/BATTLE.PRG/4DEA8.c:2995; was func_800BA52C), opcode 0x8F
VS::Event::ScriptFlow VS::Event::CommandCrossfadeMusicOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandCrossfadeMusic, instruction,
                    event::kCrossfadeMusicLength, vm);
}

// decomp: vs_battle_script_90_loadMusicSlot
// (src/BATTLE/BATTLE.PRG/4DEA8.c:3002; was vs_battle_script_loadMusicSlot),
// opcode 0x90
VS::Event::ScriptFlow VS::Event::CommandLoadMusicSlotOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandLoadMusicSlot, instruction,
                    event::kLoadMusicSlotLength, vm);
}

// decomp: vs_battle_script_91_freeMusic (src/BATTLE/BATTLE.PRG/4DEA8.c:3008;
// was vs_battle_script_freeMusic), opcode 0x91
VS::Event::ScriptFlow VS::Event::CommandFreeMusicOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandFreeMusic, instruction,
                    event::kFreeMusicLength, vm);
}

// decomp: vs_battle_script_92_playMusic (src/BATTLE/BATTLE.PRG/4DEA8.c:3014;
// was func_800BA5E8), opcode 0x92
VS::Event::ScriptFlow VS::Event::CommandPlayMusicOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandPlayMusic, instruction,
                    event::kPlayMusicLength, vm);
}

// decomp: vs_battle_script_93_fadeMusicVolume
// (src/BATTLE/BATTLE.PRG/4DEA8.c:3020; was func_800BA61C), opcode 0x93
VS::Event::ScriptFlow VS::Event::CommandSlideMusicVolumeOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandSlideMusicVolume, instruction,
                    event::kSlideMusicVolumeLength, vm);
}

// decomp: vs_battle_script_94_fadeMusicTempo
// (src/BATTLE/BATTLE.PRG/4DEA8.c:3026; was func_800BA650), opcode 0x94
VS::Event::ScriptFlow VS::Event::CommandSlideMusicTempoOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandSlideMusicTempo, instruction,
                    event::kSlideMusicTempoLength, vm);
}

// decomp: vs_battle_script_95_fadeMusicPitch
// (src/BATTLE/BATTLE.PRG/4DEA8.c:3032; was func_800BA684), opcode 0x95
VS::Event::ScriptFlow VS::Event::CommandSlideMusicPitchOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandSlideMusicPitch, instruction,
                    event::kSlideMusicPitchLength, vm);
}

// decomp: vs_battle_script_96_stopMusic (src/BATTLE/BATTLE.PRG/4DEA8.c:3038;
// was func_800BA6B8), opcode 0x96
VS::Event::ScriptFlow VS::Event::CommandStopMusicOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandStopMusic, instruction,
                    event::kStopMusicLength, vm);
}

// decomp: vs_battle_script_97_waitMusicSilent
// (src/BATTLE/BATTLE.PRG/4DEA8.c:3044; was func_800BA6E0), opcode 0x97
VS::Event::ScriptFlow VS::Event::CommandWaitMusicSlotOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandWaitMusicSlot, instruction,
                    event::kWaitMusicSlotLength, vm);
}

// decomp: vs_battle_script_98_pushMusicState
// (src/BATTLE/BATTLE.PRG/4DEA8.c:3056; was func_800BA72C), opcode 0x98
VS::Event::ScriptFlow VS::Event::CommandPushMusicStateOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandPushMusicState, instruction,
                    event::kPushMusicStateLength, vm);
}

// decomp: vs_battle_script_99_clearMusicLoadSlot
// (src/BATTLE/BATTLE.PRG/4DEA8.c:3062; was
// vs_battle_script_clearMusicLoadSlot), opcode 0x99
VS::Event::ScriptFlow VS::Event::CommandWaitMusicSlotLoadOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandWaitMusicSlotLoad, instruction,
                    event::kWaitMusicSlotLoadLength, vm);
}

// decomp: vs_battle_script_9D_loadSoundFile2
// (src/BATTLE/BATTLE.PRG/4DEA8.c:3067; was vs_battle_script_loadSoundFile2),
// opcode 0x9D
VS::Event::ScriptFlow VS::Event::CommandLoadSoundFileOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandLoadSoundFile, instruction,
                    event::kLoadSoundFileLength, vm);
}

// decomp: vs_battle_script_9E_processSoundQueue
// (src/BATTLE/BATTLE.PRG/4DEA8.c:3073; was vs_battle_script_processSoundQueue),
// opcode 0x9E
VS::Event::ScriptFlow VS::Event::CommandWaitSoundQueueOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandWaitSoundQueue, instruction,
                    event::kWaitSoundQueueLength, vm);
}

// decomp: vs_battle_script_9A_waitMusicBar (src/BATTLE/BATTLE.PRG/4DEA8.c:3078;
// was func_800BA7BC), opcode 0x9A
VS::Event::ScriptFlow VS::Event::CommandWaitMusicTimerOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandWaitMusicTimer, instruction,
                    event::kWaitMusicTimerLength, vm);
}

// decomp: vs_battle_script_9B_fadeSfxPitch (src/BATTLE/BATTLE.PRG/4DEA8.c:3084;
// was func_800BA800), opcode 0x9B
VS::Event::ScriptFlow VS::Event::CommandSlideSfxPitchOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandSlideSfxPitch, instruction,
                    event::kSlideSfxPitchLength, vm);
}

// decomp: vs_battle_script_9C_fadeSfxPan (src/BATTLE/BATTLE.PRG/4DEA8.c:3090;
// was func_800BA848), opcode 0x9C
VS::Event::ScriptFlow VS::Event::CommandSlideSfxPanOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandSlideSfxPan, instruction,
                    event::kSlideSfxPanLength, vm);
}

// decomp: vs_battle_script_9F_queueMusic (src/BATTLE/BATTLE.PRG/4DEA8.c:3096;
// was func_800BA890), opcode 0x9F
VS::Event::ScriptFlow VS::Event::CommandResumeMusicSlotOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandResumeMusicSlot, instruction,
                    event::kResumeMusicSlotLength, vm);
}

// decomp: vs_battle_script_A8_setMusicJumpThreshold
// (src/BATTLE/BATTLE.PRG/4DEA8.c:3163; was func_800BAAF0), opcode 0xA8
VS::Event::ScriptFlow VS::Event::CommandSetMusicJumpThresholdOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandSetMusicJumpThreshold, instruction,
                    event::kSetMusicJumpThresholdLength, vm);
}

// decomp: vs_battle_script_F2_playMenuSelectSfx
// (src/BATTLE/BATTLE.PRG/4DEA8.c:3523; was vs_battle_script_playMenuSelectSfx),
// opcode 0xF2
VS::Event::ScriptFlow VS::Event::CommandPlayMenuSelectSfxOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm) {
  return RunCommand(event::CommandPlayMenuSelectSfx, instruction,
                    event::kPlayMenuSelectSfxLength, vm);
}
