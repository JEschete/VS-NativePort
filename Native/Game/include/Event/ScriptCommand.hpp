#pragma once
// Hand-maintained (tools/port/owned.csv).
// One typed event script instruction (#202): its opcode and its arguments in
// the operation's catalog order (Content/EventOpcodeCatalog.hpp). Handlers
// read an argument by its catalog slot and never see the original byte layout;
// a branch argument holds its target's instruction index.
#include <array>
#include <cstddef>
#include <cstdint>

#include "Content/EventOpcodeCatalog.hpp"
#include "Content/EventScript.hpp"

namespace VS::Event {

using Content::EventArgumentSlot;
using Content::EventOperationSlots;

struct ScriptCommand {
  std::uint8_t opcode = 0;
  std::array<std::int32_t, Content::kMaximumEventArguments> arguments{};

  // The argument in catalog slot `slot`; 0 past the arguments.
  [[nodiscard]] constexpr std::int32_t operator[](std::size_t slot) const {
    return slot < arguments.size() ? arguments[slot] : 0;
  }
  friend constexpr bool operator==(const ScriptCommand&,
                                   const ScriptCommand&) = default;
};

[[nodiscard]] constexpr ScriptCommand CommandOf(
    const Content::EventInstruction& instruction) {
  return {.opcode = instruction.opcode, .arguments = instruction.arguments};
}

}  // namespace VS::Event
