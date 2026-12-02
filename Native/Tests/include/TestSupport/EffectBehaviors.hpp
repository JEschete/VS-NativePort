#pragma once

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string_view>

#include <catch2/catch_test_macros.hpp>

#include "Core/Memory/HeapLive.hpp"
#include "Effects/BehaviorId.hpp"
#include "Effects/Behaviors.hpp"
#include "Effects/EffectInstances.hpp"

namespace VS::test_support {
// The catalog behavior `name`. When the catalog lacks it the check fails and
// the invalid id, which RunBehavior refuses, is returned.
inline Effects::BehaviorId Behavior(std::string_view name) {
  const std::optional<Effects::BehaviorId> found = Effects::FindBehavior(name);
  CHECK(found.has_value());
  return found.value_or(Effects::BehaviorId{});
}

// Runs `command`, any value a renderer could be sent, of the catalog behavior
// `name` over `slot`.
inline bool RunBehavior(std::string_view name, Effects::LiveRendererSlot& slot,
                        std::uint32_t command, std::int32_t packed) {
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
  const auto sent = static_cast<Effects::RendererCommand>(command);
  return Effects::RunBehavior(Behavior(name), slot, sent, packed);
}

// The slot's `State`. A slot holding no state of that type throws, which
// fails the test.
template <class State>
State* SlotState(Effects::LiveRendererSlot& slot) {
  State* state = slot.state.As<State>();
  if (state == nullptr) {
    throw std::logic_error("the renderer slot holds no state of that type");
  }
  return state;
}

// Frees the slot's state when the game heap holds it and forgets state the
// test owns, as a test's cleanup.
inline void ReleaseTestState(Effects::LiveRendererSlot& slot) {
  if (Core::Memory::LivePayloadCapacity(slot.state.Payload()).has_value()) {
    slot.state.Release();
  }
  slot.state.Forget();
}
}  // namespace VS::test_support
