#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Content/BodyPlanCatalog.hpp"
#include "Content/ConversionManifest.hpp"
#include "Extract/EnemySource.hpp"
#include "Extract/RoomNaming.hpp"

namespace VS::Extract {

// Import-only sharing of already validated recipes. Ignores only the root
// archetype's id/source/hash; every header and owned/referenced resource value
// must match. The lexically first existing id owns each group. No asset is
// modified, and all original roots must remain source dependencies.
[[nodiscard]] std::expected<std::map<std::string, std::string>, std::string>
CanonicalEnemyArchetypes(
    std::span<const std::shared_ptr<const Content::ActorArchetypeDefinition>>
        archetypes);

struct EnemySourceRecord {
  Content::ZoneEnemyFields fields;
  Content::EnemyImportProvenance import;
  Content::ZndTemplate original{};
};

// Authenticates the original zone filename/selector and derives hashes and
// offsets from the decoded source, never from authored provenance or CSVs.
// Names each ZUD by its id in `archetypes` (ReadArchetypeIdentities).
[[nodiscard]] std::expected<std::vector<EnemySourceRecord>, std::string>
ReadEnemySourceRecords(const SourceFile& source, std::uint32_t zone_index,
                       std::span<const Content::DataStore::Entry> files,
                       const PathIdentities& archetypes,
                       const Content::ZoneTableReader& read);

// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct EnemySourceCollection {
  std::vector<Content::SourceDependency> zones;
  std::vector<EnemySourceRecord> records;
  std::map<std::string,
           std::shared_ptr<const Content::ActorArchetypeDefinition>>
      archetypes;
  std::map<std::string, std::string> canonical_archetypes;
};

// All raw ZND inputs in source/slot order, including hashes for empty zones.
// Resolves every original archetype through its typed producer; accepts a
// resource-only store and reads only the supplied action table and, when the
// store has no item catalog, the item table. Publishes nothing. The final graph
// must add all transitive/non-zone dependencies.
[[nodiscard]] std::expected<EnemySourceCollection, std::string>
ReadEnemySources(const Content::DataStore& store,
                 const Content::ZoneTableReader& read);

// First low-limb bone match and native bone/name-zero fallback, in source
// limb order. Keys derive from actual labels; unlabeled parts remain present.
// The caller retains the BATTLE label and body sources as dependencies.
[[nodiscard]] std::expected<Content::BodyPlanDefinition, std::string>
ImportEnemyBodyPlan(std::string_view id, const Content::ShpModelDocument& body,
                    std::span<const std::string> limb_names);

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
  // The model and bank outputs the bindings name.
  const Content::ConversionManifest& manifest;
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
