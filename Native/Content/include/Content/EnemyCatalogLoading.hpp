#pragma once

#include <expected>
#include <string>
#include <vector>

#include "Content/EnemyCatalog.hpp"

namespace VS::Content {

class DataStore;

// All enemy-owned tables; items, materials and actions remain shared catalogs.
[[nodiscard]] std::vector<CatalogTableSource> EnemyCatalogGraphSources();

// Registered archetypes, animations and weapon models.
// Typed graph loading separately validates each referenced resource payload.
[[nodiscard]] std::expected<std::vector<CatalogIdentitySource>, std::string>
EnemyCatalogResourceIdentities(const DataStore& store);

// Loads the complete immutable graph without publishing its SQL cache.
[[nodiscard]] std::expected<EnemyCatalog, std::string> LoadEnemyCatalogGraph(
    const CatalogDatabase& database, const DataStore& store,
    const NativeTextCatalog& names, const ItemCatalog& items,
    const MaterialCatalog& materials, const ActionCatalog& actions);

}  // namespace VS::Content
