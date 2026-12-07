#pragma once

#include <expected>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <vector>

#include "Content/BodyPlanCatalog.hpp"
#include "Extract/EnemySource.hpp"

namespace VS::Extract {

struct EnemyDefinitionBinding {
  std::string enemy;
  std::string species;
  std::string loadout;
  std::string loot;
  Content::EnemyImportProvenance import;
};

struct EnemyDefinitionResources {
  const SourceFile& battle;
  const SourceFile& executable;
  std::span<const Content::DataStore::Entry> files;
  const Content::ActorArchetypeDefinition& archetype;
  const Content::ActionCatalog& actions;
};

// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct ImportedEnemyDefinition {
  std::vector<EnemySourceTable> tables;
  std::map<std::string, std::string, std::less<>> strings;
  std::vector<std::string> dependencies;
};

// Emits schema-checked base rows in validated body-plan order. The caller
// authenticates source provenance, hashes all returned dependencies, validates
// the complete graph/resources and publishes tables/text transactionally.
[[nodiscard]] std::expected<ImportedEnemyDefinition, std::string>
ImportEnemyDefinition(const Content::ZoneEnemyFields& source,
                      const EnemyDefinitionBinding& binding,
                      const Content::BodyPlanDefinition& body,
                      const EnemyDefinitionResources& resources);

}  // namespace VS::Extract
