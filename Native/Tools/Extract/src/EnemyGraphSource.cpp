#include "Extract/EnemyGraphSource.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Content/EnemyCatalogLoading.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/SpeciesCatalog.hpp"
#include "Content/WepModelFiles.hpp"
#include "Extract/EnemyEquipmentSource.hpp"

namespace VS::Extract {
namespace {

using SourceKey = std::pair<std::string, std::uint32_t>;
using Rows = std::vector<enemy_source::Cells>;
using Tables = std::map<std::string, Rows>;
using Strings = std::map<std::string, std::string, std::less<>>;
constexpr std::size_t kSpeciesArchetypeColumn = 4;

// NOLINTNEXTLINE(bugprone-exception-escape): std::map's noexcept move.
struct EnemyRows {
  Tables tables;
  Strings strings;
  bool operator==(const EnemyRows&) const = default;
};

std::expected<void, std::string> MergeStrings(Strings& into,
                                              const Strings& from) {
  for (const auto& [id, text] : from) {
    const auto [found, added] = into.emplace(id, text);
    if (!added && found->second != text) {
      return std::unexpected(id + ": conflicting imported text");
    }
  }
  return {};
}

std::expected<EnemyRows, std::string> DefinitionRows(
    const ImportedEnemyDefinition& definition,
    const ImportedEnemyEquipment& equipment, std::string_view archetype) {
  EnemyRows result;
  result.strings = equipment.strings;
  if (auto merged = MergeStrings(result.strings, definition.strings); !merged) {
    return std::unexpected(merged.error());
  }
  for (const auto tables :
       {std::span(equipment.tables), std::span(definition.tables)}) {
    for (const auto& table : tables) {
      if (table.source.spec.name == Content::EnemyImportTableSpec().name) {
        continue;
      }
      auto rows = table.rows;
      if (table.source.spec.name == Content::EnemyTableSpec().name) {
        const auto columns = table.source.spec.columns;
        const auto column =
            std::ranges::find(columns, "archetype", &Content::ColumnSpec::name);
        if (column == columns.end()) {
          return std::unexpected("enemy graph: missing archetype column");
        }
        const auto at = static_cast<std::size_t>(column - columns.begin());
        for (auto& row : rows) row.at(at) = archetype;
      }
      result.tables.emplace(table.source.spec.name, std::move(rows));
    }
  }
  return result;
}

class GraphImporter {
 public:
  GraphImporter(const EnemySourceCollection& sources,
                const EnemyGraphResources& resources)
      : sources_(sources), resources_(resources) {}

  std::expected<ImportedEnemyGraph, std::string> Run(
      std::span<const EnemyGraphIdentity> identities) {
    if (auto checked = Index(identities); !checked) {
      return std::unexpected(checked.error());
    }
    for (const auto& [key, record] : records_) {
      if (auto added = Record(*record, *identities_.at(key)); !added) {
        return std::unexpected(std::format("{} record {}: {}", key.first,
                                           key.second, added.error()));
      }
    }
    ImportedEnemyGraph result;
    for (const auto& source : Content::EnemyCatalogGraphSources()) {
      EnemySourceTable table{.source = source, .rows = {}};
      for (auto& [id, row] : rows_[std::string(source.spec.name)]) {
        table.rows.push_back(std::move(row));
      }
      result.tables.push_back(std::move(table));
    }
    result.strings = std::move(strings_);
    result.dependencies.assign(dependencies_.begin(), dependencies_.end());
    return result;
  }

 private:
  std::expected<void, std::string> Index(
      std::span<const EnemyGraphIdentity> identities) {
    for (const auto& identity : identities) {
      const SourceKey key{identity.source, identity.template_index};
      if (!identities_.emplace(key, &identity).second) {
        return std::unexpected(
            std::format("{} record {}: duplicate enemy identity binding",
                        key.first, key.second));
      }
    }
    for (const auto& record : sources_.records) {
      const SourceKey key{record.import.source, record.import.template_index};
      if (!records_.emplace(key, &record).second) {
        return std::unexpected(std::format(
            "{} record {}: duplicate original enemy", key.first, key.second));
      }
      if (!identities_.contains(key)) {
        return std::unexpected(
            std::format("{} record {}: missing semantic enemy identity",
                        key.first, key.second));
      }
    }
    if (records_.size() != identities_.size()) {
      return std::unexpected(
          "enemy graph: identity binding has no source record");
    }
    std::vector<std::shared_ptr<const Content::ActorArchetypeDefinition>>
        archetypes;
    for (const auto& [id, archetype] : sources_.archetypes) {
      if (!archetype || id != archetype->id) {
        return std::unexpected(id + ": inconsistent source archetype key");
      }
      archetypes.push_back(archetype);
      dependencies_.insert(archetype->source);
    }
    auto canonical = CanonicalEnemyArchetypes(archetypes);
    if (!canonical) return std::unexpected(canonical.error());
    if (*canonical != sources_.canonical_archetypes) {
      return std::unexpected("enemy graph: inconsistent archetype sharing map");
    }
    for (const auto& zone : sources_.zones) dependencies_.insert(zone.source);
    dependencies_.insert(resources_.battle.path);
    dependencies_.insert(resources_.executable.path);
    return {};
  }

  std::expected<void, std::string> Add(const Content::TableSpec& spec,
                                       const enemy_source::Cells& row) {
    if (spec.key.size() != 1 || spec.key.front() != spec.columns.front().name) {
      return std::unexpected(std::string(spec.name) +
                             ": unsupported enemy graph key");
    }
    if (auto checked = Content::ReadTableRow(spec, row, spec.name, 1);
        !checked) {
      return std::unexpected(checked.error());
    }
    auto& table = rows_[std::string(spec.name)];
    const auto [found, added] = table.emplace(row.front(), row);
    if (!added && found->second != row) {
      return std::unexpected(std::format("{} {}: conflicting shared definition",
                                         spec.name, row.front()));
    }
    return {};
  }

  std::expected<void, std::string> Body(
      const Content::BodyPlanDefinition& body) {
    const auto [found, added] = bodies_.emplace(body.id, body);
    if (!added && found->second != body) {
      return std::unexpected(body.id + ": conflicting complete body plans");
    }
    if (auto added = Add(Content::BodyPlanTableSpec(), {body.id}); !added) {
      return added;
    }
    for (const auto& part : body.parts) {
      if (auto added =
              Add(Content::BodyPartTableSpec(),
                  {part.id, body.id, part.part, std::to_string(part.order),
                   std::to_string(part.bone), part.name});
          !added) {
        return added;
      }
    }
    return {};
  }

  std::expected<void, std::string> Species(
      const EnemyGraphIdentity& identity,
      const enemy_source::SourceFields& fields,
      const Content::EnemyImportProvenance& original,
      std::string_view archetype) {
    const auto name = "text." + identity.species + ".name";
    enemy_source::Cells row{identity.species,
                            name,
                            fields.enemy.at("enemy_class").text,
                            identity.body_plan,
                            std::string(archetype),
                            std::to_string(original.sub_type)};
    auto& species = rows_[std::string(Content::SpeciesTableSpec().name)];
    if (const auto found = species.find(identity.species);
        found != species.end()) {
      // Each enemy keeps its own appearance override. The first original in
      // source/slot order supplies the species' default name and appearance.
      row.at(kSpeciesArchetypeColumn) =
          found->second.at(kSpeciesArchetypeColumn);
    } else {
      const Strings text{{name, fields.enemy.at("name").text}};
      if (auto merged = MergeStrings(strings_, text); !merged) {
        return merged;
      }
    }
    return Add(Content::SpeciesTableSpec(), row);
  }

  std::expected<void, std::string> Merge(
      const EnemyGraphIdentity& identity, EnemyRows rows,
      const ImportedEnemyDefinition& definition) {
    const auto [found, added] = enemies_.emplace(identity.enemy, rows);
    if (!added && found->second != rows) {
      return std::unexpected(identity.enemy +
                             ": conflicting complete enemy definitions");
    }
    if (added) {
      if (auto merged = MergeStrings(strings_, rows.strings); !merged) {
        return merged;
      }
      for (const auto& source : Content::EnemyCatalogGraphSources()) {
        const auto table = rows.tables.find(std::string(source.spec.name));
        if (table == rows.tables.end()) continue;
        for (const auto& row : table->second) {
          if (auto merged = Add(source.spec, row); !merged) {
            return merged;
          }
        }
      }
    }
    for (const auto& table : definition.tables) {
      if (table.source.spec.name != Content::EnemyImportTableSpec().name) {
        continue;
      }
      for (const auto& row : table.rows) {
        if (auto merged = Add(table.source.spec, row); !merged) {
          return merged;
        }
      }
    }
    dependencies_.insert(definition.dependencies.begin(),
                         definition.dependencies.end());
    return {};
  }

  std::expected<void, std::string> Record(const EnemySourceRecord& record,
                                          const EnemyGraphIdentity& identity) {
    auto fields = enemy_source::ReadSourceFields(record.fields);
    if (!fields) return std::unexpected(fields.error());
    const auto& id = fields->enemy.at("archetype").text;
    const auto resource = sources_.archetypes.find(id);
    if (resource == sources_.archetypes.end()) {
      return std::unexpected(id + ": missing collected archetype");
    }
    const auto& archetype = *resource->second;
    auto body = ImportEnemyBodyPlan(identity.body_plan, *archetype.body,
                                    resources_.limb_names);
    if (!body) return std::unexpected(body.error());
    if (auto added = Body(*body); !added) {
      return added;
    }
    const auto& canonical = sources_.canonical_archetypes.at(id);
    if (auto added = Species(identity, *fields, record.import, canonical);
        !added) {
      return added;
    }
    auto equipment = ImportEnemyEquipment(
        record.fields,
        {identity.enemy, archetype.weapon ? archetype.weapon->id : "",
         archetype.shield ? archetype.shield->id : ""},
        *body, resources_.items);
    if (!equipment) return std::unexpected(equipment.error());
    auto definition = ImportEnemyDefinition(
        record.fields,
        {identity.enemy, identity.species, equipment->loadout, equipment->loot,
         record.import},
        *body,
        {resources_.battle, resources_.executable, resources_.files, archetype,
         resources_.actions});
    if (!definition) return std::unexpected(definition.error());
    auto rows = DefinitionRows(*definition, *equipment, canonical);
    if (!rows) return std::unexpected(rows.error());
    return Merge(identity, std::move(*rows), *definition);
  }

  const EnemySourceCollection& sources_;
  const EnemyGraphResources& resources_;
  std::map<SourceKey, const EnemyGraphIdentity*> identities_;
  std::map<SourceKey, const EnemySourceRecord*> records_;
  std::map<std::string, std::map<std::string, enemy_source::Cells>> rows_;
  std::map<std::string, EnemyRows> enemies_;
  std::map<std::string, Content::BodyPlanDefinition> bodies_;
  Strings strings_;
  std::set<std::string> dependencies_;
};

}  // namespace

std::expected<ImportedEnemyGraph, std::string> ImportEnemyGraph(
    const EnemySourceCollection& sources,
    std::span<const EnemyGraphIdentity> identities,
    const EnemyGraphResources& resources) {
  return GraphImporter(sources, resources).Run(identities);
}

}  // namespace VS::Extract
