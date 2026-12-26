#pragma once

#include <bit>
#include <cstdint>
#include <optional>
#include <string_view>

#include "Battle/Action.hpp"
#include "Content/ActionCatalog.hpp"

namespace VS::Battle {

// The AI bits of the action's behavior word, in their original order.
[[nodiscard]] inline std::uint16_t ActionAiWord(
    const Content::ActionRule& rule) {
  return static_cast<std::uint16_t>(rule.behavior & Content::kBehaviorAiMask);
}
[[nodiscard]] inline ActionAiFlags ActionAiFlagsOf(
    const Content::ActionRule& rule) {
  return std::bit_cast<ActionAiFlags>(ActionAiWord(rule));
}
inline void SetActionAiFlags(Content::ActionRule& rule, ActionAiFlags flags) {
  rule.behavior =
      (rule.behavior & ~Content::kBehaviorAiMask) |
      (std::bit_cast<std::uint16_t>(flags) & Content::kBehaviorAiMask);
}

[[nodiscard]] const Content::ActionCatalog* LiveActionCatalog();
[[nodiscard]] const Content::ActionRule* LiveActionRule(int runtime_index);
// The active store's encoded name for the action, valid while that store is
// published; null without a catalog or outside it.
[[nodiscard]] const Content::ActionNameBytes* LiveActionName(int runtime_index);
[[nodiscard]] std::uint16_t RequireLiveActionEffect(int runtime_index);
[[nodiscard]] std::optional<int> LiveActionRuntimeIndex(
    std::string_view identity);
[[nodiscard]] bool LiveActionUnlocked(int runtime_index);
void SetLiveActionUnlocked(int runtime_index, bool unlocked);
[[nodiscard]] bool InitializeLiveActionUnlocks();
void SyncLiveActionUnlockCompatibility();
[[nodiscard]] const Content::ActionRule& RequireLiveActionRule(
    int runtime_index);

}  // namespace VS::Battle
