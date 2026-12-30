#include "Battle/ActionCatalogLive.hpp"

#include <cstdlib>
#include <utility>

#include "Battle/ActionOutcomesLive.hpp"
#include "Content/DataStore.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Log.hpp"
#include "State/Progress.hpp"

namespace VS::Battle {

const Content::ActionCatalog* LiveActionCatalog() {
  const auto* store = Content::DataStore::Get();
  return store != nullptr ? store->Actions() : nullptr;
}
const Content::ActionRule* LiveActionRule(int runtime_index) {
  const auto* catalog = LiveActionCatalog();
  return catalog != nullptr ? catalog->RuleByRuntimeIndex(runtime_index)
                            : nullptr;
}

std::uint16_t RequireLiveActionEffect(int runtime_index) {
  const auto* store = Content::DataStore::Get();
  const auto effect = store ? store->ActionEffect(runtime_index) : std::nullopt;
  if (!effect) {
    Core::Errorf("battle", "No presentation binding for action %d",
                 runtime_index);
    std::abort();
  }
  return *effect;
}

std::optional<int> LiveActionRuntimeIndex(std::string_view identity) {
  const auto* catalog = LiveActionCatalog();
  return catalog != nullptr ? catalog->RuntimeIndex(identity) : std::nullopt;
}

bool LiveActionUnlocked(int runtime_index) {
  const auto* rule = LiveActionRule(runtime_index);
  if (rule == nullptr) {
    Core::Errorf("battle", "Action runtime index %d has no published rule",
                 runtime_index);
    return false;
  }
  return VS::State::IsActionUnlocked(rule->id);
}

void SetLiveActionUnlocked(int runtime_index, bool unlocked) {
  const auto* rule = LiveActionRule(runtime_index);
  if (rule == nullptr) {
    Core::Errorf("battle", "Action runtime index %d has no published rule",
                 runtime_index);
    return;
  }
  VS::State::SetActionUnlocked(rule->id, unlocked);
}

bool InitializeLiveActionUnlocks() {
  const auto* catalog = LiveActionCatalog();
  if (catalog == nullptr) {
    Core::LogWarn("battle", "cannot initialize action unlocks without catalog");
    return false;
  }
  State::ActionUnlocks learned;
  const auto collect = [&](const auto& actions) {
    for (const auto& action : actions) {
      if ((action.behavior & Content::kBehaviorStartsUnlocked) != 0) {
        learned.insert(action.id);
      }
    }
  };
  collect(catalog->actions);
  collect(catalog->native_actions);
  ApplyLearnedActionUnlocks(std::move(learned));
  return true;
}

const Content::ActionRule& RequireLiveActionRule(int runtime_index) {
  const auto* rule = LiveActionRule(runtime_index);
  if (rule == nullptr) {
    Core::Errorf("battle", "Action runtime index %d has no published rule",
                 runtime_index);
    std::abort();
  }
  return *rule;
}

}  // namespace VS::Battle
