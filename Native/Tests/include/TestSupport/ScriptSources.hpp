#pragma once

#include <memory>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "Event/ScriptProgram.hpp"
#include "Event/ScriptVmLive.hpp"
#include "TestSupport/ScriptCommands.hpp"

namespace VS::test_support {

class LiveScriptRuntimeScope {
 public:
  LiveScriptRuntimeScope() { Event::ResetLiveScriptRuntime(); }
  ~LiveScriptRuntimeScope() { Event::ResetLiveScriptRuntime(); }
  LiveScriptRuntimeScope(const LiveScriptRuntimeScope&) = delete;
  LiveScriptRuntimeScope& operator=(const LiveScriptRuntimeScope&) = delete;
};

// Mounts `program` as the live event script and returns its first
// instruction.
inline Event::ScriptLocation MountLiveEventScript(
    std::shared_ptr<const Event::ScriptProgram> program,
    std::weak_ptr<const Event::ScriptProgram>* lifetime = nullptr) {
  if (lifetime != nullptr) {
    *lifetime = program;
  }
  REQUIRE(Event::MountLiveScriptSource(Event::ScriptRegion::kEventScript,
                                       std::move(program)));
  const auto source =
      Event::LeaseLiveScriptSource(Event::ScriptRegion::kEventScript);
  REQUIRE(source);
  REQUIRE(source->At(0));
  return *source->At(0);
}

// Mounts a program of `commands` as the live event script.
inline Event::ScriptLocation MountLiveEventScript(
    std::vector<Event::ScriptCommand> commands,
    std::weak_ptr<const Event::ScriptProgram>* lifetime = nullptr) {
  return MountLiveEventScript(ProgramOf(std::move(commands)), lifetime);
}

}  // namespace VS::test_support
