#pragma once
// Hand-maintained (tools/port/owned.csv).
// The event VM opcode slots of the typed dialog commands
// (Event/ScriptDialogCommands.hpp). The typed opcode tables
// (ScriptOpcodeTables.cpp) hold these adapters; each hands its instruction,
// sized by the opcode's length, to the typed command with the live dialog state
// (ScriptDialogCommandsLive.cpp).

#include "Event/ScriptVm.hpp"

namespace VS::Event {
ScriptFlow ScriptInitDialogBoxOpcode(const ScriptInstruction& instruction,
                                     ScriptVmHost& vm);
ScriptFlow ScriptShowDialogTextOpcode(const ScriptInstruction& instruction,
                                      ScriptVmHost& vm);
ScriptFlow ScriptDismissDialogBoxOpcode(const ScriptInstruction& instruction,
                                        ScriptVmHost& vm);
ScriptFlow ScriptInitActorDialogBoxOpcode(const ScriptInstruction& instruction,
                                          ScriptVmHost& vm);
ScriptFlow ScriptWaitForDialogDismissalOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow ScriptSetDialogIntegerOpcode(const ScriptInstruction& instruction,
                                        ScriptVmHost& vm);
ScriptFlow ScriptSetDialogTransitionDurationOpcode(
    const ScriptInstruction& instruction, ScriptVmHost& vm);
ScriptFlow ScriptSelectDialogChoiceOpcode(const ScriptInstruction& instruction,
                                          ScriptVmHost& vm);
ScriptFlow ScriptSetDialogSpeakerOpcode(const ScriptInstruction& instruction,
                                        ScriptVmHost& vm);
}  // namespace VS::Event
