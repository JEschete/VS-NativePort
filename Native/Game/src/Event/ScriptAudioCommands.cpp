// Hand-maintained (tools/port/owned.csv).
#include "Event/ScriptAudioCommands.hpp"

#include <cstdint>
#include <optional>

namespace VS::Event {
namespace {

// The beat counter's whole beats sit above its 16-bit fraction.
constexpr unsigned kBeatShift = 16;
// A music fade that silences the slot it leaves.
constexpr int kSilent = 0;
// A slot poll result that reads as still loading.
constexpr int kStillLoading = 1;

// The channel group a source byte names, refusing one past the groups.
[[nodiscard]] std::optional<std::uint32_t> ChannelGroup(std::uint8_t source,
                                                        ScriptAudioHost& host) {
  if (source < kScriptSfxChannelGroups.size()) {
    return kScriptSfxChannelGroups[source];
  }
  host.Refuse(ScriptAudioRefusal::kSfxSource, source);
  return std::nullopt;
}

[[nodiscard]] ScriptStep HoldWhile(bool busy) {
  return busy ? ScriptStep::kHold : ScriptStep::kAdvance;
}

// A release ends the thread's frame while a cutscene skip runs.
[[nodiscard]] ScriptStep AfterRelease(const ScriptAudioHost& host) {
  return host.SkipActive() ? ScriptStep::kAdvanceAndYield
                           : ScriptStep::kAdvance;
}

}  // namespace

ScriptStep ScriptPlaySoundCommand(const ScriptCommand& command,
                                  ScriptAudioHost& host) {
  const auto source = static_cast<std::uint8_t>(
      command[EventArgumentSlot("play_sound", "source")]);
  const auto group = ChannelGroup(source, host);
  if (!group) {
    return ScriptStep::kAdvance;
  }
  const int effect = command[EventArgumentSlot("play_sound", "sound")];
  if (source == kAmbientSfxSource) {
    if (!host.AmbientSoundSuspended()) {
      return ScriptStep::kAdvance;
    }
    host.SetSuspendedAmbientSound(static_cast<std::int16_t>(effect));
  }
  host.PlaySfx(*group, effect, command[EventArgumentSlot("play_sound", "pan")],
               command[EventArgumentSlot("play_sound", "volume")]);
  return ScriptStep::kAdvance;
}

ScriptStep CommandPlayActorSfx(const ScriptCommand& command,
                               ScriptAudioHost& host) {
  const auto reference = static_cast<std::uint16_t>(
      command[EventArgumentSlot("play_actor_sound", "actor")]);
  host.PlayActorSound(host.ResolveActor(reference),
                      command[EventArgumentSlot("play_actor_sound", "sound")]);
  return ScriptStep::kAdvance;
}

ScriptStep CommandSlideSfxVolume(const ScriptCommand& command,
                                 ScriptAudioHost& host) {
  const auto source = static_cast<std::uint8_t>(
      command[EventArgumentSlot("slide_sound_volume", "source")]);
  if (const auto group = ChannelGroup(source, host)) {
    host.FadeSfxVolume(
        *group, command[EventArgumentSlot("slide_sound_volume", "sound")],
        command[EventArgumentSlot("slide_sound_volume", "volume")],
        command[EventArgumentSlot("slide_sound_volume", "duration")]);
  }
  return ScriptStep::kAdvance;
}

ScriptStep CommandStopAllSfx(const ScriptCommand& /*command*/,
                             ScriptAudioHost& host) {
  host.StopAllSfx();
  return ScriptStep::kAdvance;
}

ScriptStep CommandStopSfx(const ScriptCommand& command, ScriptAudioHost& host) {
  const auto source = static_cast<std::uint8_t>(
      command[EventArgumentSlot("stop_sound", "source")]);
  if (const auto group = ChannelGroup(source, host)) {
    host.StopSfx(*group, command[EventArgumentSlot("stop_sound", "sound")]);
  }
  return ScriptStep::kAdvance;
}

ScriptStep CommandLoadSfxSlot(const ScriptCommand& command,
                              ScriptAudioHost& host) {
  host.LoadSfxBank(command[EventArgumentSlot("load_sound_bank", "bank")],
                   static_cast<unsigned>(
                       command[EventArgumentSlot("load_sound_bank", "slot")]));
  return ScriptStep::kAdvance;
}

ScriptStep CommandWaitSfxSlotRelease(const ScriptCommand& command,
                                     ScriptAudioHost& host) {
  return HoldWhile(
      host.PollSfxBankLoad(static_cast<unsigned>(
          command[EventArgumentSlot("wait_for_sound_bank_load", "slot")])) !=
      0);
}

ScriptStep CommandFreeSfx(const ScriptCommand& command, ScriptAudioHost& host) {
  host.FreeSfxBank(static_cast<unsigned>(
      command[EventArgumentSlot("free_sound_bank", "slot")]));
  return AfterRelease(host);
}

ScriptStep CommandSelectSfxBank(const ScriptCommand& command,
                                ScriptAudioHost& host) {
  host.SelectSfxBank(command[EventArgumentSlot("select_sound_bank", "slot")]);
  return ScriptStep::kAdvance;
}

ScriptStep CommandLoadEventMusic(const ScriptCommand& /*command*/,
                                 ScriptAudioHost& host) {
  const auto music = static_cast<std::int16_t>(host.ZoneSoundFile());
  host.LoadMusic(music, kEventMusicSlot);
  host.LoadWaveBank(music);
  return ScriptStep::kAdvance;
}

ScriptStep CommandCrossfadeMusic(const ScriptCommand& command,
                                 ScriptAudioHost& host) {
  host.FadeMusicVolume(
      host.MusicSlot(), kSilent,
      command[EventArgumentSlot("crossfade_music", "fade_out_duration")]);
  const auto slot = static_cast<std::uint8_t>(
      command[EventArgumentSlot("crossfade_music", "slot")]);
  host.SetMusicSlot(slot);
  host.CrossfadeMusic(
      slot, command[EventArgumentSlot("crossfade_music", "volume")],
      static_cast<unsigned>(
          command[EventArgumentSlot("crossfade_music", "fade_in_duration")]));
  return ScriptStep::kAdvance;
}

ScriptStep CommandLoadMusicSlot(const ScriptCommand& command,
                                ScriptAudioHost& host) {
  host.LoadMusic(command[EventArgumentSlot("load_music_slot", "music")],
                 command[EventArgumentSlot("load_music_slot", "slot")]);
  return ScriptStep::kAdvance;
}

ScriptStep CommandFreeMusic(const ScriptCommand& command,
                            ScriptAudioHost& host) {
  host.FreeMusic(command[EventArgumentSlot("free_music_slot", "slot")]);
  return AfterRelease(host);
}

ScriptStep CommandPlayMusic(const ScriptCommand& command,
                            ScriptAudioHost& host) {
  const auto slot = static_cast<std::uint8_t>(
      command[EventArgumentSlot("play_music", "slot")]);
  host.SetMusicSlot(slot);
  host.PlayMusic(slot, command[EventArgumentSlot("play_music", "volume")],
                 command[EventArgumentSlot("play_music", "duration")]);
  return ScriptStep::kAdvance;
}

ScriptStep CommandSlideMusicVolume(const ScriptCommand& command,
                                   ScriptAudioHost& host) {
  host.FadeMusicVolume(
      host.MusicSlot(),
      command[EventArgumentSlot("slide_music_volume", "volume")],
      command[EventArgumentSlot("slide_music_volume", "duration")]);
  return ScriptStep::kAdvance;
}

ScriptStep CommandSlideMusicTempo(const ScriptCommand& command,
                                  ScriptAudioHost& host) {
  host.FadeMusicTempo(
      host.MusicSlot(),
      command[EventArgumentSlot("slide_music_tempo", "tempo_scale")],
      command[EventArgumentSlot("slide_music_tempo", "duration")]);
  return ScriptStep::kAdvance;
}

ScriptStep CommandSlideMusicPitch(const ScriptCommand& command,
                                  ScriptAudioHost& host) {
  host.FadeMusicPitch(
      host.MusicSlot(),
      command[EventArgumentSlot("slide_music_pitch", "pitch_scale")],
      command[EventArgumentSlot("slide_music_pitch", "duration")]);
  return ScriptStep::kAdvance;
}

ScriptStep CommandStopMusic(const ScriptCommand& /*command*/,
                            ScriptAudioHost& host) {
  host.StopMusic(host.MusicSlot());
  return ScriptStep::kAdvance;
}

ScriptStep CommandWaitMusicSlot(const ScriptCommand& command,
                                ScriptAudioHost& host) {
  const int slot = command[EventArgumentSlot("wait_for_music_silence", "slot")];
  if (host.QueryMusicVolume(slot) != 0) {
    if (host.MusicVolume(slot) != 0) {
      return ScriptStep::kHold;
    }
    host.StopMusic(slot);
  }
  return ScriptStep::kAdvance;
}

ScriptStep CommandPushMusicState(const ScriptCommand& /*command*/,
                                 ScriptAudioHost& host) {
  host.SaveMusicState();
  return ScriptStep::kAdvance;
}

ScriptStep CommandWaitMusicSlotLoad(const ScriptCommand& command,
                                    ScriptAudioHost& host) {
  return HoldWhile(
      host.PollMusicLoad(static_cast<unsigned>(
          command[EventArgumentSlot("wait_for_music_load", "slot")])) ==
      kStillLoading);
}

ScriptStep CommandLoadSoundFile(const ScriptCommand& command,
                                ScriptAudioHost& host) {
  host.LoadWaveBank(command[EventArgumentSlot("load_wave_bank", "music")]);
  return ScriptStep::kAdvance;
}

ScriptStep CommandWaitSoundQueue(const ScriptCommand& /*command*/,
                                 ScriptAudioHost& host) {
  return HoldWhile(host.UpdateWaveBankLoad() == kStillLoading);
}

ScriptStep CommandWaitMusicTimer(const ScriptCommand& command,
                                 ScriptAudioHost& host) {
  const int beat = host.MusicBeatPosition() >> kBeatShift;
  return HoldWhile(beat <
                   command[EventArgumentSlot("wait_for_music_beat", "beat")]);
}

ScriptStep CommandSlideSfxPitch(const ScriptCommand& command,
                                ScriptAudioHost& host) {
  const auto source = static_cast<std::uint8_t>(
      command[EventArgumentSlot("slide_sound_pitch", "source")]);
  if (const auto group = ChannelGroup(source, host)) {
    host.FadeSfxPitch(
        *group, command[EventArgumentSlot("slide_sound_pitch", "sound")],
        command[EventArgumentSlot("slide_sound_pitch", "pitch_scale")],
        command[EventArgumentSlot("slide_sound_pitch", "duration")]);
  }
  return ScriptStep::kAdvance;
}

ScriptStep CommandSlideSfxPan(const ScriptCommand& command,
                              ScriptAudioHost& host) {
  const auto source = static_cast<std::uint8_t>(
      command[EventArgumentSlot("slide_sound_pan", "source")]);
  if (const auto group = ChannelGroup(source, host)) {
    host.FadeSfxPan(*group,
                    command[EventArgumentSlot("slide_sound_pan", "sound")],
                    command[EventArgumentSlot("slide_sound_pan", "pan")],
                    command[EventArgumentSlot("slide_sound_pan", "duration")]);
  }
  return ScriptStep::kAdvance;
}

ScriptStep CommandResumeMusicSlot(const ScriptCommand& command,
                                  ScriptAudioHost& host) {
  const auto slot = static_cast<std::uint8_t>(
      command[EventArgumentSlot("resume_music_slot", "slot")]);
  host.SetMusicSlot(slot);
  host.ResumeMusic(slot);
  return ScriptStep::kAdvance;
}

ScriptStep CommandSetMusicJumpThreshold(const ScriptCommand& command,
                                        ScriptAudioHost& host) {
  host.SetMusicJumpThreshold(
      command[EventArgumentSlot("set_music_jump_threshold", "threshold")]);
  return ScriptStep::kAdvance;
}

ScriptStep CommandPlayMenuSelectSfx(const ScriptCommand& /*command*/,
                                    ScriptAudioHost& host) {
  host.PlaySfxCentered(kMenuSfxChannelGroup, kMenuSelectSfx);
  return ScriptStep::kAdvance;
}

}  // namespace VS::Event
