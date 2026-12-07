#pragma once

#include <expected>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "Content/BodyPlanCatalog.hpp"
#include "Content/CatalogDatabase.hpp"
#include "Content/ItemCatalog.hpp"
#include "Content/ZoneTables.hpp"

namespace VS::Extract {

struct EnemySourceTable {
  Content::CatalogTableSource source;
  std::vector<std::vector<std::string>> rows;
};

struct EnemyEquipmentBinding {
  std::string enemy;
  std::string weapon_model;
  std::string shield_model;
};

// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct ImportedEnemyEquipment {
  std::string loadout;
  std::string loot;
  std::vector<EnemySourceTable> tables;
  std::map<std::string, std::string, std::less<>> strings;
};

// Emits complete base rows with semantic identities supplied by the graph
// importer. The original six parts map to body-plan order; appearances are
// explicit resource bindings, not derived from item identity. The caller
// must validate the assembled graph/resources and publish its text contribution
// transactionally. No files or runtime instances are created here.
[[nodiscard]] std::expected<ImportedEnemyEquipment, std::string>
ImportEnemyEquipment(const Content::ZoneEnemyFields& source,
                     const EnemyEquipmentBinding& binding,
                     const Content::BodyPlanDefinition& body,
                     const Content::ItemCatalog& items);

}  // namespace VS::Extract
