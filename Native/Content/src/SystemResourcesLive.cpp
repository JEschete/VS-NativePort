// Hand-maintained (tools/port/owned.csv).
// Live binding for battle interface art.
#include "Content/SystemResourcesLive.hpp"

#include <expected>
#include <string>

#include "Content/DataStore.hpp"
#include "Content/SystemImages.hpp"

namespace VS::Content {

std::expected<BattleImages, std::string> LoadLiveSystemResources() {
  const auto* store = DataStore::Get();
  if (!store || !store->Conversions()) {
    return std::unexpected("battle art requires an open image catalog");
  }
  return LoadBattleImages(store->Root(), *store->Conversions());
}

}  // namespace VS::Content
