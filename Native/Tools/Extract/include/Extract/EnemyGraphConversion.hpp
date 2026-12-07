#pragma once

#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Extract/EnemyGraphSource.hpp"
#include "Extract/WorkshopRecipeConversion.hpp"

namespace VS::Extract {
inline constexpr std::string_view kEnemyGraphImportPath{
    "catalogs/enemies/import/graph.json",
};

[[nodiscard]] const Content::TableSpec& EnemyGraphIdentityTableSpec();
[[nodiscard]] std::expected<std::vector<EnemyGraphIdentity>, std::string>
ParseEnemyGraphIdentities(std::string_view csv, std::string_view file);

// Reads explicit source bindings with their matching .schema.json sidecar,
// acquires original sources/base shared catalogs and publishes the graph.
// Does not assign names, canonicalize distinct enemy IDs or change active data.
[[nodiscard]] std::expected<TableConversionReport, std::string>
ConvertDiscEnemies(const std::filesystem::path& root,
                   const std::filesystem::path& bindings, bool force);

// Composes explicit identities, authenticates the complete source closure and
// validates pending tables/text/resources with current layers before one
// rollback publication. Does not publish a DataStore or SQL cache.
// Unchanged generation retains authored files. Changed generation/source claims
// require force; changed row identities or bindings require an explicit
// migration and are refused even with force. Use a fresh resource store for
// each call.
[[nodiscard]] std::expected<TableConversionReport, std::string>
ConvertEnemyGraph(const Content::DataStore& store,
                  const EnemySourceCollection& sources,
                  std::span<const EnemyGraphIdentity> identities,
                  const EnemyGraphResources& resources, bool force);
}  // namespace VS::Extract
