#include "Battle/LearningLive.hpp"

#include "Battle/ActionCatalogLive.hpp"
#include "Content/DataStore.hpp"
#include "Core/Log.hpp"

namespace VS::Battle {
namespace {
const Content::LearningCatalog* Catalog() {
  const auto* store = Content::DataStore::Get();
  if (store == nullptr || store->Learning() == nullptr) {
    Core::LogWarn("battle.learning",
                  "learning catalog unavailable; run VS.Extract tables <dir>");
    return nullptr;
  }
  return store->Learning();
}
}  // namespace
std::optional<int> LiveBreakArtRequirement(int category, int learned) {
  const auto* catalog = Catalog();
  auto result = catalog == nullptr
                    ? std::nullopt
                    : catalog->BreakArtRequirement(category, learned);
  if (!result) {
    Core::LogWarn("battle.learning",
                  "Break Art requirement refused: category={} learned={}",
                  category, learned);
  }
  return result;
}
std::optional<int> LiveBreakArtAction(int category, int tier) {
  const auto* store = Content::DataStore::Get();
  const auto* learning = store != nullptr ? store->Learning() : nullptr;
  const auto action = learning != nullptr
                          ? learning->BreakArtAction(category, tier)
                          : std::nullopt;
  const auto result = action ? LiveActionRuntimeIndex(*action) : std::nullopt;
  if (!result) {
    Core::LogWarn("battle.learning",
                  "Break Art action refused: category={} tier={}", category,
                  tier);
  }
  return result;
}
std::optional<int> LiveNextBreakArtAction(int category, int learned) {
  if (!LiveBreakArtRequirement(category, learned)) return std::nullopt;
  return LiveBreakArtAction(category, learned + 1);
}
std::optional<int> LiveBattleAbilityRequirement(int unlocked) {
  const auto* catalog = Catalog();
  auto result =
      catalog == nullptr ? std::nullopt : catalog->AbilityRequirement(unlocked);
  if (!result) {
    Core::LogWarn("battle.learning",
                  "battle ability requirement refused: unlocked={}", unlocked);
  }
  return result;
}
}  // namespace VS::Battle
