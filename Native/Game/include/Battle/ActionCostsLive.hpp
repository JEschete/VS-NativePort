#pragma once

#include <cstdint>
#include <optional>

#include "Battle/Action.hpp"

namespace VS::Battle {

struct ActorStats;
[[nodiscard]] std::uint32_t LiveActionCostAndAvailability(
    std::uint32_t action, VS::Battle::ActorStats* actor, int update);
// Reads the chain step from captured queue inputs instead of the live action
// state; an empty value refuses where a missing action state would.
[[nodiscard]] std::uint32_t CapturedActionCostAndAvailability(
    std::uint32_t action, VS::Battle::ActorStats* actor, int update,
    const std::optional<ActionQueueInputs>& queue);
void LivePreviewActorActionCost(int action, int slot);
void LiveAddActionRecoveryDelay(std::uint32_t action,
                                VS::Battle::ActorStats* actor, int execute);
[[nodiscard]] int LiveActorActionRestrictionFlags(int slot, int action);
}  // namespace VS::Battle
