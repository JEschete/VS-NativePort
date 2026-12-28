// Check the action catalog and publish native renderer inputs before battle.
#include <utility>

#include "Content/DataStore.hpp"
#include "Content/EffectStyles.hpp"
#include "Content/EffectTemplates.hpp"
#include "Content/ModuleData.hpp"
#include "Core/Log.hpp"
#include "Effects/EffectScriptLive.hpp"
#include "Effects/Plugins/PluginData.hpp"

int VS::Content::LoadCatalogBackedGlobals(const DataStore& store) {
  if (store.Actions() == nullptr) {
    Core::LogError("content",
                   "action catalog not published (run VS.Extract actions "
                   "<dir>)");
    return 1;
  }
  auto library = LoadEffectTemplates(store);
  if (!library) {
    Core::LogError("content", "effect templates: {}", library.error());
    return 1;
  }
  auto styles = LoadEffectStyles(store);
  if (!styles) {
    Core::LogError("content", "effect styles: {}", styles.error());
    return 1;
  }
  auto bound = Effects::plugins::BindTemplates(std::move(*library));
  if (!bound) {
    Core::LogError("content", "effect templates: {}", bound.error());
    return 1;
  }
  Effects::BindLiveEffectStyles(*styles);
  return 0;
}
