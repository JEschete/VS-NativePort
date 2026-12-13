#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <vector>

#include "Content/ItemCatalog.hpp"
#include "Extract/EnemyDefinitionSource.hpp"

namespace VS::Extract {

struct EnemyGraphIdentity {
  std::string source;
  std::uint32_t template_index = 0;
  std::string enemy;
  std::string species;
  std::string body_plan;

  bool operator==(const EnemyGraphIdentity&) const = default;
};

struct EnemyGraphResources {
  const SourceFile& battle;
  const SourceFile& executable;
  std::span<const Content::DataStore::Entry> files;
  // The model and bank outputs the bindings name.
  const Content::ConversionManifest& manifest;
  const Content::ItemCatalog& items;
  const Content::ActionCatalog& actions;
  std::span<const std::string> limb_names;
};

// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct ImportedEnemyGraph {
  std::vector<EnemySourceTable> tables;
  std::map<std::string, std::string, std::less<>> strings;
  std::vector<std::string> dependencies;
};

// Composes every source record using explicit semantic identities. Repeated
// enemy IDs require identical complete emitted definitions and equipment;
// each original remains a separate provenance row. Publishes nothing.
// Variants extend their species' most frequent original definition; equal
// equipment/loadouts and ordered action, mobility and loot tables share
// immutable owners. Mutable actor instances are constructed separately.
// The caller authenticates transitive dependencies and validates the complete
// pending graph/text/resources before transactional publication.
[[nodiscard]] std::expected<ImportedEnemyGraph, std::string> ImportEnemyGraph(
    const EnemySourceCollection& sources,
    std::span<const EnemyGraphIdentity> identities,
    const EnemyGraphResources& resources);

// Opt-in sharing of complete definitions within supplied species. Ignores only
// generated local identities and original-record provenance, never payloads or
// external resource identities. Selects the lexical first supplied enemy ID,
// retaining every source binding in source/slot order. Does not invent names.
[[nodiscard]] std::expected<std::vector<EnemyGraphIdentity>, std::string>
CanonicalEnemyGraphIdentities(const EnemySourceCollection& sources,
                              std::span<const EnemyGraphIdentity> identities,
                              const EnemyGraphResources& resources);

// Authenticates original snapshots and the resource closure actually referenced
// by the composed graph. Includes shared item/action/material registrations,
// never old zone/enemy outputs or the shared text output being replaced.
// Sorted unique source hashes; no publication or whole-graph validation.
[[nodiscard]] std::expected<std::vector<Content::SourceDependency>, std::string>
CollectEnemyGraphDependencies(const Content::DataStore& store,
                              const EnemySourceCollection& sources,
                              const EnemyGraphResources& resources,
                              const ImportedEnemyGraph& graph);

}  // namespace VS::Extract
