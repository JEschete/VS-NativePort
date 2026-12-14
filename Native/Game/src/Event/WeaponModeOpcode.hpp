#pragma once
// Hand-maintained (tools/port/owned.csv).
// The event VM opcode slot of VS::Event::ScriptSetAshleyBattleMode
// (Event/WeaponMode.hpp). The typed opcode tables
// (ScriptOpcodeTables.cpp) hold this adapter; it reads typed arguments by
// catalog slot and binds the core to the live event, battle and model state.
#include "Event/ScriptVm.hpp"

namespace VS::Event {

ScriptFlow ScriptSetAshleyBattleModeOpcode(const ScriptInstruction& instruction,
                                           ScriptVmHost& vm);

}  // namespace VS::Event
