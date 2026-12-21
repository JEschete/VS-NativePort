#pragma once

#include <optional>
#include <string_view>

#include "Content/ActionCatalog.hpp"

namespace VS::Battle {

[[nodiscard]] const Content::ActionRule* LiveActionRule(int runtime_index);
// The active store's encoded name for the action, valid while that store is
// published; null without a catalog or outside it.
[[nodiscard]] const Content::ActionNameBytes* LiveActionName(int runtime_index);
[[nodiscard]] std::optional<int> LiveActionRuntimeIndex(
    std::string_view identity);
[[nodiscard]] bool LiveActionUnlocked(int runtime_index);
void SetLiveActionUnlocked(int runtime_index, bool unlocked);
[[nodiscard]] bool InitializeLiveActionUnlocks();
void SyncLiveActionUnlockCompatibility();
[[nodiscard]] const Content::ActionRule& RequireLiveActionRule(
    int runtime_index);

}  // namespace VS::Battle
