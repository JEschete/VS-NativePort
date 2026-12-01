#pragma once
// The event script VM's actor state: the actors a script command has taken
// over. ScriptActors.cpp defines it; the cutscene skip state is part of the
// live host's ScriptExecution (Event/ScriptVmLive.hpp).

#include "Event/ScriptVm.hpp"

namespace VS::Event {
// Nonzero for each actor slot a script command controls.
// decomp: D_800F4B70 (D_800F4B70@BATTLE/BATTLE.PRG)
extern char scriptControlledActors[kScriptControlledActorCount];
}  // namespace VS::Event
