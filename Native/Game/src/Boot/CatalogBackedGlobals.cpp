// Checks the catalogs Content::LoadModuleData needs before the battle code
// runs. The action rules, their named effects and their names are read from
// the store itself, so only the catalog's presence is checked here.
#include "Content/DataStore.hpp"
#include "Content/ModuleData.hpp"
#include "Core/Log.hpp"

int VS::Content::LoadCatalogBackedGlobals(const DataStore& store) {
  if (store.Actions() == nullptr) {
    Core::LogError("content",
                   "action catalog not published (run VS.Extract actions "
                   "<dir>)");
    return 1;
  }
  return 0;
}
