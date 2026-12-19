#pragma once

#include "Content/ActionCatalog.hpp"

namespace VS::Battle {

[[nodiscard]] const Content::ActionRule* LiveActionRule(int legacy_action);
[[nodiscard]] const Content::ActionRule& RequireLiveActionRule(
    int legacy_action);

}  // namespace VS::Battle
