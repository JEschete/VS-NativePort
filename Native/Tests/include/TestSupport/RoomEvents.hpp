#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "Content/RoomGameplay.hpp"
#include "Content/RoomGameplayFormat.hpp"
#include "Event/ScriptProgram.hpp"

// A room's trigger and event script records for event tests
// (Event/RoomTriggers.hpp, #198), and the typed programs a room's event lease
// builds from them (#202).
namespace VS::test_support {

inline constexpr std::uint8_t kTagOpcode = 0xF0;  // wait_frames
inline constexpr std::uint8_t kEndOpcode = 0xFF;  // end

// A valid script whose wait_frames instructions carry `tags` in order, then
// end. Tests tell scripts apart by their tags.
[[nodiscard]] inline Content::RoomEventScript TaggedScript(
    const std::vector<std::uint8_t>& tags) {
  Content::RoomEventScript script;
  for (const std::uint8_t tag : tags) {
    Content::EventInstruction instruction{
        .opcode = kTagOpcode, .arguments = {}, .label = {}};
    instruction.arguments[0] = tag;
    script.instructions.push_back(instruction);
  }
  script.instructions.push_back(
      {.opcode = kEndOpcode, .arguments = {}, .label = {}});
  return script;
}

// A valid script of `instructions` wait_frames instructions and its end:
// with 4096 or more it is past the original 6144-byte event limit.
[[nodiscard]] inline Content::RoomEventScript ScriptOfInstructions(
    std::size_t instructions, std::uint8_t tag = 1) {
  return TaggedScript(std::vector<std::uint8_t>(instructions, tag));
}

// The tags of a program built from TaggedScript.
[[nodiscard]] inline std::vector<std::uint8_t> ScriptTags(
    const Event::ScriptProgram& program) {
  std::vector<std::uint8_t> tags;
  for (const Event::ScriptCommand& command : program.commands) {
    if (command.opcode == kTagOpcode) {
      tags.push_back(static_cast<std::uint8_t>(command.arguments[0]));
    }
  }
  return tags;
}

// Door entries 0, 1, ... holding tagged scripts.
[[nodiscard]] inline Content::RoomDoorScripts DoorScripts(
    const std::vector<std::vector<std::uint8_t>>& tags) {
  Content::RoomDoorScripts scripts;
  std::ranges::transform(
      tags, std::back_inserter(scripts),
      [](const auto& tag) { return std::optional{TaggedScript(tag)}; });
  return scripts;
}

[[nodiscard]] inline Content::RoomTriggerCondition If(
    std::uint32_t type, std::vector<std::uint8_t> operands = {}) {
  return {.type = type,
          .negated = false,
          .arguments = Content::room_gameplay::DecodeTriggerArguments(
              type, std::as_bytes(std::span(operands)))};
}

[[nodiscard]] inline Content::RoomTriggerCondition Not(
    std::uint32_t type, std::vector<std::uint8_t> operands = {}) {
  auto condition = If(type, std::move(operands));
  condition.negated = true;
  return condition;
}

// A trigger answering `requests` (by default the actor-state request).
[[nodiscard]] inline Content::RoomTrigger Trigger(
    std::vector<Content::RoomTriggerCondition> conditions,
    std::uint32_t target = 37, std::uint32_t requests = 8,
    Content::RoomTriggerRun run = Content::RoomTriggerRun::kEventFile) {
  return {.requests = requests,
          .run = run,
          .target = target,
          .conditions = std::move(conditions)};
}

}  // namespace VS::test_support
