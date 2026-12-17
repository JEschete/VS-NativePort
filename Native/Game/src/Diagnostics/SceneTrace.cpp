#include "Diagnostics/SceneTrace.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include "Content/EventScript.hpp"
#include "Core/Log.hpp"
#include "nlohmann/json.hpp"

namespace {
// The event-command and event-result record layout version.
constexpr int kTraceSchema = 3;
std::atomic<std::uint64_t> nextCommand{0};

std::string_view FlowName(VS::Event::ScriptFlowKind kind) {
  switch (kind) {
    case VS::Event::ScriptFlowKind::kAdvance:
      return "advance";
    case VS::Event::ScriptFlowKind::kHold:
      return "wait";
    case VS::Event::ScriptFlowKind::kFinish:
      return "return_to_vm";
    case VS::Event::ScriptFlowKind::kStop:
      return "thread_finished";
    case VS::Event::ScriptFlowKind::kAdvanceAndYield:
      return "advance_yield";
    case VS::Event::ScriptFlowKind::kBranch:
      return "branch";
    case VS::Event::ScriptFlowKind::kJumpTo:
      return "jump_to";
  }
  throw std::invalid_argument("Invalid scene diagnostic flow");
}

void TraceFailure(std::string_view reason) noexcept {
  try {
    VS::Core::LogWrite(VS::Core::LogLevel::Error, "diagnostics", reason);
  } catch (...) {
    std::fputs("Scene diagnostic failure could not be logged\n", stderr);
  }
}
}  // namespace

std::string_view VS::Game::ScriptRegionName(Event::ScriptRegion region) {
  switch (region) {
    case Event::ScriptRegion::kNone:
      return "none";
    case Event::ScriptRegion::kEventScript:
      return "event_script";
    case Event::ScriptRegion::kDoorEvents:
      return "door_events";
    case Event::ScriptRegion::kSubroutine:
      return "subroutine";
  }
  throw std::invalid_argument("Invalid scene diagnostic script region");
}

std::uint64_t VS::Game::RecordSceneCommand(
    std::int32_t event_id, Event::EventSource source,
    const Event::ScriptInstruction& instruction,
    Event::CutsceneSkip skip_state) {
  if (!VS::Core::IsLogEnabled(VS::Core::LogLevel::Debug, "event-command")) {
    return 0;
  }
  try {
    const auto command = ++nextCommand;
    const auto* spec = Content::FindEventOpcode(instruction.command.opcode);
    auto arguments = nlohmann::json::object();
    if (spec != nullptr) {
      for (std::size_t slot = 0; slot < spec->arguments.size(); ++slot) {
        arguments[std::string(spec->arguments[slot].name)] =
            instruction.command[slot];
      }
    }
    nlohmann::json record{
        {"schema", kTraceSchema},
        {"command", command},
        {"event", event_id},
        {"source", static_cast<std::uint16_t>(source)},
        {"thread", instruction.thread},
        {"region", ScriptRegionName(instruction.location.region)},
        {"index", instruction.location.index},
        {"generation", instruction.location.generation},
        {"opcode", instruction.command.opcode},
        {"op", spec == nullptr ? std::string_view{} : spec->name},
        {"skip_state", static_cast<std::uint8_t>(skip_state)},
        {"arguments", std::move(arguments)}};
    VS::Core::LogWrite(VS::Core::LogLevel::Debug, "event-command",
                       record.dump());
    return command;
  } catch (...) {
    TraceFailure("Scene command diagnostic serialization failed");
    return 0;
  }
}

void VS::Game::RecordSceneResult(std::uint64_t command,
                                 Event::ScriptFlow result) {
  if (command == 0 ||
      !VS::Core::IsLogEnabled(VS::Core::LogLevel::Debug, "event-result")) {
    return;
  }
  try {
    nlohmann::json record{{"schema", kTraceSchema},
                          {"command", command},
                          {"flow", FlowName(result.kind)}};
    if (result.kind == Event::ScriptFlowKind::kBranch) {
      record["index"] = result.index;
    } else if (result.kind == Event::ScriptFlowKind::kJumpTo) {
      record["target"] = {{"region", ScriptRegionName(result.target.region)},
                          {"index", result.target.index},
                          {"generation", result.target.generation}};
    } else {
      record["result"] = static_cast<std::uint8_t>(result.kind);
    }
    VS::Core::LogWrite(VS::Core::LogLevel::Debug, "event-result",
                       record.dump());
  } catch (...) {
    TraceFailure("Scene result diagnostic serialization failed");
  }
}

void VS::Game::RecordScriptFlagWrite(std::int32_t flag, std::uint8_t before,
                                     std::uint8_t after) {
  if (!VS::Core::IsLogEnabled(VS::Core::LogLevel::Debug, "state-flag")) return;
  try {
    VS::Core::LogWrite(VS::Core::LogLevel::Debug, "state-flag",
                       nlohmann::json{{"flag", flag},
                                      {"before", before},
                                      {"after", after},
                                      {"changed", before != after}}
                           .dump());
  } catch (...) {
    TraceFailure("Script flag diagnostic serialization failed");
  }
}
