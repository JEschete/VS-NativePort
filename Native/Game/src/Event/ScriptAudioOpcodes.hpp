#pragma once
// Hand-maintained (tools/port/owned.csv).
// The event VM opcode slots of the typed sound commands
// (Event/ScriptAudioCommands.hpp). The typed opcode tables
// (ScriptOpcodeTables.cpp) hold these adapters; each hands its instruction,
// sized by the opcode's length, to the typed command with the live sound state
// (ScriptAudioCommandsLive.cpp).

#include "Event/ScriptVm.hpp"

namespace VS::Event {
ScriptFlow ScriptPlaySoundCommandOpcode(const ScriptInstruction& instruction,
                                        ScriptVmHost& vm);
ScriptFlow CommandPlayActorSfxOpcode(const ScriptInstruction& instruction,
                                     ScriptVmHost& vm);
ScriptFlow CommandSlideSfxVolumeOpcode(const ScriptInstruction& instruction,
                                       ScriptVmHost& vm);
ScriptFlow CommandStopAllSfxOpcode(const ScriptInstruction& instruction,
                                   ScriptVmHost& vm);
ScriptFlow CommandStopSfxOpcode(const ScriptInstruction& instruction,
                                ScriptVmHost& vm);
ScriptFlow CommandLoadSfxSlotOpcode(const ScriptInstruction& instruction,
                                    ScriptVmHost& vm);
ScriptFlow CommandWaitSfxSlotReleaseOpcode(const ScriptInstruction& instruction,
                                           ScriptVmHost& vm);
ScriptFlow CommandFreeSfxOpcode(const ScriptInstruction& instruction,
                                ScriptVmHost& vm);
ScriptFlow CommandSelectSfxBankOpcode(const ScriptInstruction& instruction,
                                      ScriptVmHost& vm);
ScriptFlow CommandLoadEventMusicOpcode(const ScriptInstruction& instruction,
                                       ScriptVmHost& vm);
ScriptFlow CommandCrossfadeMusicOpcode(const ScriptInstruction& instruction,
                                       ScriptVmHost& vm);
ScriptFlow CommandLoadMusicSlotOpcode(const ScriptInstruction& instruction,
                                      ScriptVmHost& vm);
ScriptFlow CommandFreeMusicOpcode(const ScriptInstruction& instruction,
                                  ScriptVmHost& vm);
ScriptFlow CommandPlayMusicOpcode(const ScriptInstruction& instruction,
                                  ScriptVmHost& vm);
ScriptFlow CommandSlideMusicVolumeOpcode(const ScriptInstruction& instruction,
                                         ScriptVmHost& vm);
ScriptFlow CommandSlideMusicTempoOpcode(const ScriptInstruction& instruction,
                                        ScriptVmHost& vm);
ScriptFlow CommandSlideMusicPitchOpcode(const ScriptInstruction& instruction,
                                        ScriptVmHost& vm);
ScriptFlow CommandStopMusicOpcode(const ScriptInstruction& instruction,
                                  ScriptVmHost& vm);
ScriptFlow CommandWaitMusicSlotOpcode(const ScriptInstruction& instruction,
                                      ScriptVmHost& vm);
ScriptFlow CommandPushMusicStateOpcode(const ScriptInstruction& instruction,
                                       ScriptVmHost& vm);
ScriptFlow CommandWaitMusicSlotLoadOpcode(const ScriptInstruction& instruction,
                                          ScriptVmHost& vm);
ScriptFlow CommandLoadSoundFileOpcode(const ScriptInstruction& instruction,
                                      ScriptVmHost& vm);
ScriptFlow CommandWaitSoundQueueOpcode(const ScriptInstruction& instruction,
                                       ScriptVmHost& vm);
ScriptFlow CommandWaitMusicTimerOpcode(const ScriptInstruction& instruction,
                                       ScriptVmHost& vm);
ScriptFlow CommandSlideSfxPitchOpcode(const ScriptInstruction& instruction,
                                      ScriptVmHost& vm);
ScriptFlow CommandSlideSfxPanOpcode(const ScriptInstruction& instruction,
                                    ScriptVmHost& vm);
ScriptFlow CommandResumeMusicSlotOpcode(const ScriptInstruction& instruction,
                                        ScriptVmHost& vm);
ScriptFlow CommandSetMusicJumpThresholdOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow CommandPlayMenuSelectSfxOpcode(const ScriptInstruction& instruction,
                                          ScriptVmHost& vm);
}  // namespace VS::Event
