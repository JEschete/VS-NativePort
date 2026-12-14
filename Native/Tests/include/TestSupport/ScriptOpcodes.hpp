#pragma once

#include <cstdint>
#include <span>

#include "Event/ScriptVm.hpp"
#include "Event/ScriptVmLive.hpp"
#include "TestSupport/ScriptCommands.hpp"

namespace VS::test_support {
// Runs one typed opcode adapter on the command `bytes` decode to with the
// live VM host and returns its flow kind as the dispatch status (0 advance,
// 1 hold, 3 stop, ...).
inline int RunLiveOpcode(Event::ScriptOpcode opcode,
                         std::span<const std::uint8_t> bytes, int thread = 0) {
  const Event::ScriptInstruction instruction{.command = CommandFromBytes(bytes),
                                             .thread = thread};
  return static_cast<int>(opcode(instruction, Event::LiveScriptVm()).kind);
}

// The live VM's opcode tables, for tests that patch an entry and restore the
// registrations afterwards (RestoreLiveScriptOpcodes).
inline Event::ScriptOpcodeTable& NormalOpcodes() {
  return Event::LiveScriptOpcodes(Event::ScriptDispatch::kNormal);
}
inline Event::ScriptOpcodeTable& SkipOpcodes() {
  return Event::LiveScriptOpcodes(Event::ScriptDispatch::kSkip);
}
}  // namespace VS::test_support
