#pragma once
// Typed event script commands for tests (#202): the command an original
// instruction's bytes decode to, and programs built from commands or bytes.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "Content/EventScript.hpp"
#include "Event/ScriptCommand.hpp"
#include "Event/ScriptProgram.hpp"

namespace VS::test_support {

// The typed command for one original instruction: each catalog argument read
// from `bytes` (zero past their end). Branch arguments keep their original
// displacement, which handler tests compare directly.
inline Event::ScriptCommand CommandFromBytes(
    std::span<const std::uint8_t> bytes) {
  Event::ScriptCommand command;
  if (bytes.empty()) return command;
  command.opcode = bytes.front();
  const Content::EventOpcodeSpec* spec = Content::FindEventOpcode(bytes[0]);
  if (spec == nullptr) return command;
  std::vector<std::byte> padded(
      std::max<std::size_t>(spec->length, bytes.size()));
  std::ranges::transform(bytes, padded.begin(), [](std::uint8_t value) {
    return static_cast<std::byte>(value);
  });
  for (std::size_t slot = 0; slot < spec->arguments.size(); ++slot) {
    const Content::EventArgumentSpec& argument = spec->arguments[slot];
    std::int32_t value = Content::ReadEventArgument(argument, padded);
    if (argument.kind == Content::EventArgumentKind::kBoolean) {
      value = value != 0 ? 1 : 0;
    }
    command.arguments.at(slot) = value;
  }
  return command;
}

inline Event::ScriptCommand CommandFromBytes(
    std::initializer_list<std::uint8_t> bytes) {
  return CommandFromBytes(
      std::span<const std::uint8_t>{bytes.begin(), bytes.size()});
}

// A program running `commands`, with no dialog, frames or vibrations.
inline std::shared_ptr<const Event::ScriptProgram> ProgramOf(
    std::vector<Event::ScriptCommand> commands) {
  auto program = std::make_shared<Event::ScriptProgram>();
  program->commands = std::move(commands);
  return program;
}

// A program from original code bytes: instructions up to the outermost
// finish, with branch displacements resolved to instruction indices. Null
// when the bytes do not decode.
inline std::shared_ptr<const Event::ScriptProgram> ProgramFromCode(
    std::span<const std::uint8_t> code) {
  const auto decoded =
      Content::DecodeEventCode(std::as_bytes(code), "test program");
  if (!decoded) return nullptr;
  std::vector<Event::ScriptCommand> commands;
  commands.reserve(decoded->instructions.size());
  for (const Content::EventInstruction& instruction : decoded->instructions) {
    commands.push_back(Event::CommandOf(instruction));
  }
  return ProgramOf(std::move(commands));
}

}  // namespace VS::test_support
