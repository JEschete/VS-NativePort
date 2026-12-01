// The event script VM's module state (ScriptVmLiveState.hpp).
#include "Event/ScriptVmLiveState.hpp"

#include <cstdint>

namespace VS::Event {
// decomp: D_800E9C30 (D_800E9C30@BATTLE/BATTLE.PRG)
// Contents: the module image (ModuleData.cpp).
std::uint8_t opcodeSizes[kScriptOpcodeCount];

// decomp: D_800EB588 (D_800EB588@BATTLE/BATTLE.PRG)
// Contents: the module image, relocated (ModulePointers.cpp).
std::uint8_t* textBoxFrameStyles[kTextBoxFrameStyleCount];

// decomp: D_800F4BB6 (D_800F4BB6@BATTLE/BATTLE.PRG)
std::int16_t isFieldCameraRestoreScripted;

// decomp: D_800F4BB8 (D_800F4BB8@BATTLE/BATTLE.PRG)
std::uint8_t isStartConfirmed;

// decomp: D_800F4BE0 (D_800F4BE0@BATTLE/BATTLE.PRG)
std::uint16_t eventSource;

// decomp: D_800F4BE2 (D_800F4BE2@BATTLE/BATTLE.PRG)
std::int16_t roomChangeState;

// decomp: D_800F4BE4 (D_800F4BE4@BATTLE/BATTLE.PRG)
std::uint8_t isScanlineOverlayEnabled;

// decomp: D_800F4BF8 (D_800F4BF8@BATTLE/BATTLE.PRG)
std::uint8_t isMenuTransitionActive;

// decomp: vs_battle_textBoxStatuses
// (vs_battle_textBoxStatuses@BATTLE/BATTLE.PRG)
std::uint8_t isTextBoxAwaitingClose[kTextBoxCount];

// decomp: D_800F4C34 (D_800F4C34@BATTLE/BATTLE.PRG)
std::uint8_t playbackPhase;

// decomp: D_800F4C4E (D_800F4C4E@BATTLE/BATTLE.PRG)
std::uint8_t weaponTransitionPending;

// decomp: _evtFile (_evtFile@BATTLE/BATTLE.PRG)
std::int16_t eventId;

// decomp: D_800F4C54 (D_800F4C54@BATTLE/BATTLE.PRG)
std::int16_t isChainedEventLoaded;

// decomp: _textBoxSelectionPending (_textBoxSelectionPending@BATTLE/BATTLE.PRG)
std::uint8_t isTextSelectionActive;

// decomp: D_800F4C6A (D_800F4C6A@BATTLE/BATTLE.PRG)
std::uint8_t isScriptBackdropEnabled;

}  // namespace VS::Event
