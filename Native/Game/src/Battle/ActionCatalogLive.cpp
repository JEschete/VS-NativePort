#include "Battle/ActionCatalogLive.hpp"

#include <algorithm>
#include <cstdlib>

#include "Battle/ActionTable.hpp"
#include "Content/DataStore.hpp"
#include "Core/Diagnostics.hpp"
#include "Core/Log.hpp"
#include "State/Progress.hpp"

namespace VS::Battle {

const Content::ActionRule* LiveActionRule(int runtime_index) {
  const auto* store = Content::DataStore::Get();
  const auto* catalog = store != nullptr ? store->Actions() : nullptr;
  return catalog != nullptr ? catalog->RuleByRuntimeIndex(runtime_index)
                            : nullptr;
}

const Content::ActionNameBytes* LiveActionName(int runtime_index) {
  const auto* store = Content::DataStore::Get();
  return store != nullptr ? store->ActionName(runtime_index) : nullptr;
}

std::optional<int> LiveActionRuntimeIndex(std::string_view identity) {
  const auto* store = Content::DataStore::Get();
  const auto* catalog = store != nullptr ? store->Actions() : nullptr;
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

namespace {
void ProjectActionUnlock(int runtime_index, bool unlocked) {
  if (runtime_index < 0) return;
  if (static_cast<std::size_t>(runtime_index) < Content::kActionCount) {
    const auto index = static_cast<std::size_t>(runtime_index);
    auto& byte = VS::State::learnedActionFlags[index / 8];
    const auto mask = static_cast<std::uint8_t>(0x80u >> (index % 8));
    byte = unlocked ? static_cast<std::uint8_t>(byte | mask)
                    : static_cast<std::uint8_t>(byte & ~mask);
  }
  if (auto* definition =
          ActionDefinitionAt(static_cast<std::size_t>(runtime_index));
      definition != nullptr) {
    definition->unlocked = unlocked ? 1 : 0;
  }
}
}  // namespace

void SetLiveActionUnlocked(int runtime_index, bool unlocked) {
  const auto* rule = LiveActionRule(runtime_index);
  if (rule == nullptr) {
    Core::Errorf("battle", "Action runtime index %d has no published rule",
                 runtime_index);
    return;
  }
  VS::State::SetActionUnlocked(rule->id, unlocked);
  ProjectActionUnlock(runtime_index, unlocked);
}

void SyncLiveActionUnlockCompatibility() {
  const auto* store = Content::DataStore::Get();
  const auto* catalog = store != nullptr ? store->Actions() : nullptr;
  if (catalog == nullptr) {
    Core::LogWarn("battle", "cannot sync action unlocks without catalog");
    return;
  }
  std::ranges::fill(VS::State::learnedActionFlags, 0);
  for (auto& action : actionDefinitions) action.unlocked = 0;
  for (auto& action : nativeActionDefinitions) action.unlocked = 0;
  for (std::size_t index = 0; index < catalog->actions.size(); ++index) {
    ProjectActionUnlock(
        static_cast<int>(index),
        VS::State::IsActionUnlocked(catalog->actions[index].id));
  }
  for (std::size_t index = 0; index < catalog->native_actions.size(); ++index) {
    ProjectActionUnlock(
        static_cast<int>(catalog->actions.size() + index),
        VS::State::IsActionUnlocked(catalog->native_actions[index].id));
  }
}

bool InitializeLiveActionUnlocks() {
  const auto* store = Content::DataStore::Get();
  const auto* catalog = store != nullptr ? store->Actions() : nullptr;
  if (catalog == nullptr) {
    Core::LogWarn("battle", "cannot initialize action unlocks without catalog");
    return false;
  }
  VS::State::ClearActionUnlocks();
  for (const auto& action : catalog->actions) {
    if ((action.behavior & Content::kBehaviorStartsUnlocked) != 0) {
      VS::State::SetActionUnlocked(action.id, true);
    }
  }
  for (const auto& action : catalog->native_actions) {
    if ((action.behavior & Content::kBehaviorStartsUnlocked) != 0) {
      VS::State::SetActionUnlocked(action.id, true);
    }
  }
  SyncLiveActionUnlockCompatibility();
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
