#pragma once

#include <cstdint>
#include <vector>

#include "Event/ScriptCommand.hpp"
#include "Event/ScriptStep.hpp"
#include "TestSupport/ScriptCommands.hpp"

namespace VS::test_support {
// One event script instruction (its original bytes) and the opcode handler
// that runs its typed command on a `Host` interface.
template <typename Host>
struct ScriptStepCase {
  Event::ScriptStep (*handler)(const Event::ScriptCommand&, Host&);
  std::vector<std::uint8_t> bytes;
};

// The result of each instruction, run in order on one host.
template <typename Host>
std::vector<Event::ScriptStep> RunScriptSteps(
    const std::vector<ScriptStepCase<Host>>& steps, Host& host) {
  std::vector<Event::ScriptStep> results;
  results.reserve(steps.size());
  for (const auto& [handler, bytes] : steps) {
    results.push_back(handler(CommandFromBytes(bytes), host));
  }
  return results;
}
}  // namespace VS::test_support
