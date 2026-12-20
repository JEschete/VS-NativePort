// Globals the module table cannot fill because a published catalog owns their
// data. Content::LoadModuleData calls this after the module copies.
#include <expected>
#include <string>

#include "Battle/ActionTable.hpp"
#include "Content/DataStore.hpp"
#include "Content/EffectPackageLoading.hpp"
#include "Content/EffectPackages.hpp"
#include "Content/ModuleData.hpp"
#include "Core/Log.hpp"

int VS::Content::LoadCatalogBackedGlobals(const DataStore& store) {
  const auto* actions = store.Actions();
  if (actions == nullptr) {
    Core::LogError("content",
                   "action catalog not published (run VS.Extract actions "
                   "<dir>)");
    return 1;
  }
  // The catalog loaded only with every effect it names published.
  const auto* manifest = store.Conversions();
  const auto effects = manifest != nullptr
                           ? PublishedEffectIds(*manifest)
                           : std::expected<EffectIds, std::string>(EffectIds{});
  if (!effects) {
    Core::LogError("content", "effect ids: {}", effects.error());
    return 1;
  }
  if (const auto built = Battle::BuildActionTable(
          *actions, *effects, Battle::actionDefinitions,
          Battle::nativeActionDefinitions);
      !built) {
    Core::LogError("content", "action table: {}", built.error());
    return 1;
  }
  return 0;
}
