#pragma once
// Hand-maintained (tools/port/owned.csv).
// The event VM opcode slots of the typed effect commands
// (Event/ScriptEffectCommands.hpp). The typed opcode tables
// (ScriptOpcodeTables.cpp) hold these adapters; each hands its instruction,
// sized by the opcode's length, to the typed command with the live effect state
// (ScriptEffectCommandsLive.cpp).

#include "Event/ScriptVm.hpp"

namespace VS::Event {
ScriptFlow CommandPlayActorEffectOpcode(const ScriptInstruction& instruction,
                                        ScriptVmHost& vm);
ScriptFlow CommandAdvanceEffectStageOpcode(const ScriptInstruction& instruction,
                                           ScriptVmHost& vm);
ScriptFlow CommandWaitEffectStateOpcode(const ScriptInstruction& instruction,
                                        ScriptVmHost& vm);
ScriptFlow CommandYieldEffectReleaseOpcode(const ScriptInstruction& instruction,
                                           ScriptVmHost& vm);
ScriptFlow CommandWaitEffectContinuationOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow CommandWaitEffectReleaseOpcode(const ScriptInstruction& instruction,
                                          ScriptVmHost& vm);
ScriptFlow CommandMarkEffectStageReadyOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow CommandPlayVibrationPatternOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow CommandSetActorTrailOpcode(const ScriptInstruction& instruction,
                                      ScriptVmHost& vm);
ScriptFlow CommandWaitScreenEffectLoadOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow CommandSetScreenDistortionOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow CommandLoadScreenEffectsOpcode(const ScriptInstruction& instruction,
                                          ScriptVmHost& vm);
ScriptFlow CommandReservedScreenEffectOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow CommandFreeScreenEffectsOpcode(const ScriptInstruction& instruction,
                                          ScriptVmHost& vm);
ScriptFlow CommandSetScanlineOverlayOpcode(const ScriptInstruction& instruction,
                                           ScriptVmHost& vm);
}  // namespace VS::Event
