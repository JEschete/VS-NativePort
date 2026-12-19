#include "Battle/ActionCatalogLive.hpp"

#include <cstdlib>

#include "Content/DataStore.hpp"
#include "Core/Diagnostics.hpp"

namespace VS::Battle {

const Content::ActionRule* LiveActionRule(int legacy_action) {
  const auto* store = Content::DataStore::Get();
  const auto* catalog = store != nullptr ? store->Actions() : nullptr;
  return catalog != nullptr ? catalog->Rule(legacy_action) : nullptr;
}

const Content::ActionRule& RequireLiveActionRule(int legacy_action) {
  const auto* rule = LiveActionRule(legacy_action);
  if (rule == nullptr) {
    Core::Errorf("battle", "Action %d has no published native rule",
                 legacy_action);
    std::abort();
  }
  return *rule;
}

}  // namespace VS::Battle
