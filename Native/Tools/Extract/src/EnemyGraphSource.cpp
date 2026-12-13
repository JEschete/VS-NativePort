#include "Extract/EnemyGraphSource.hpp"

#include <algorithm>
#include <array>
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
#include "Content/EnemyLootCatalog.hpp"
#include "Content/EquipmentTemplateCatalog.hpp"
#include "Content/ShpModelFiles.hpp"
#include "Content/SpeciesCatalog.hpp"
#include "Content/TextCatalogRegistration.hpp"
#include "Content/WepModelFiles.hpp"
#include "Extract/EnemyEquipmentSource.hpp"

namespace VS::Extract {
namespace {

using SourceKey = std::pair<std::string, std::uint32_t>;
using Rows = std::vector<enemy_source::Cells>;
using Tables = std::map<std::string, Rows>;
using Strings = std::map<std::string, std::string, std::less<>>;
using IndexedRows = std::map<std::string, enemy_source::Cells>;
using GraphRows = std::map<std::string, IndexedRows>;
using Aliases = std::map<std::string, std::string>;
using EnemyValue = std::pair<Tables, Strings>;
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

std::expected<EnemyValue, std::string> ComparisonValue(
    const EnemyRows& source) {
  // Producer-order IDs are comparison-only; they are never emitted.
  std::map<std::string, Aliases, std::less<>> ids;
  for (const auto& [table, rows] : source.tables) {
    for (std::size_t at = 0; at < rows.size(); ++at) {
      ids[table].emplace(rows[at].front(), std::to_string(at));
    }
  }
  auto& text_ids = ids[std::string(Content::kNativeTextCatalogId)];
  Strings text;
  for (const auto& [id, value] : source.strings) {
    const auto key = std::to_string(text_ids.size());
    text_ids.emplace(id, key);
    text.emplace(key, value);
  }
  auto tables = source.tables;
  for (const auto& table : Content::EnemyCatalogGraphSources()) {
    const auto found = tables.find(std::string(table.spec.name));
    if (found == tables.end()) continue;
    for (auto& row : found->second) {
      row.front() = ids.at(found->first).at(row.front());
      for (std::size_t at = 1; at < table.spec.columns.size(); ++at) {
        const auto& column = table.spec.columns[at];
        auto& cell = row.at(at);
        if (column.type != Content::ColumnType::kReference || cell.empty() ||
            Content::IsExplicitNoneReference(column, cell)) {
          continue;
        }
        const auto targets = ids.find(column.references);
        if (targets == ids.end()) continue;
        const auto target = targets->second.find(cell);
        if (target == targets->second.end()) {
          return std::unexpected(
              std::format("{}: unowned comparison reference {} in {}",
                          table.spec.name, cell, column.name));
        }
        cell = target->second;
      }
    }
  }
  return EnemyValue{std::move(tables), std::move(text)};
}

std::map<std::string_view, std::size_t> Columns(
    const Content::TableSpec& spec) {
  std::map<std::string_view, std::size_t> columns;
  for (std::size_t at = 0; at < spec.columns.size(); ++at) {
    columns.emplace(spec.columns[at].name, at);
  }
  return columns;
}

class GraphReduction {
 public:
  GraphReduction(GraphRows& tables, const Strings& strings)
      : tables_(tables), strings_(strings) {}

  std::expected<void, std::string> Run() {
    if (auto done = Equipment(); !done) {
      return done;
    }
    if (auto done = ShareGroups(Content::EnemyActionSetTableSpec(),
                                Content::EnemyActionTableSpec(), "set");
        !done) {
      return done;
    }
    if (auto done = ShareGroups(Content::EnemyMobilitySetTableSpec(),
                                Content::EnemyMobilityPartTableSpec(), "set");
        !done) {
      return done;
    }
    if (auto done = ShareGroups(Content::EnemyLootTableSpec(),
                                Content::EnemyLootRollTableSpec(), "loot");
        !done) {
      return done;
    }
    SelectParents();
    Scalars();
    constexpr std::array<std::string_view, 1> kParts{"part"};
    constexpr std::array<std::string_view, 2> kShares{"source_part",
                                                      "target_part"};
    Joined(Content::EnemyPartTableSpec(), kParts);
    Joined(Content::EnemyDamageShareTableSpec(), kShares);
    Actors();
    return {};
  }

 private:
  IndexedRows& Of(const Content::TableSpec& spec) {
    return tables_[std::string(spec.name)];
  }

  std::expected<enemy_source::Cells, std::string> Payload(
      const Content::TableSpec& spec, const enemy_source::Cells& row,
      std::string_view owner = {}) const {
    enemy_source::Cells payload;
    for (std::size_t at = 0; at < spec.columns.size(); ++at) {
      const auto& column = spec.columns[at];
      if (column.name == "id" || column.name == owner) continue;
      auto value = row.at(at);
      if (column.references == Content::kNativeTextCatalogId &&
          !value.empty() && !Content::IsExplicitNoneReference(column, value)) {
        const auto text = strings_.find(value);
        if (text == strings_.end()) {
          return std::unexpected(std::format("{} {}: missing imported text {}",
                                             spec.name, row.front(), value));
        }
        value = "text:" + text->second;
      }
      payload.push_back(std::move(value));
    }
    return payload;
  }

  std::expected<void, std::string> ShareRows(const Content::TableSpec& spec) {
    std::map<enemy_source::Cells, std::string> owners;
    Aliases aliases;
    for (const auto& [id, row] : Of(spec)) {
      auto payload = Payload(spec, row);
      if (!payload) return std::unexpected(payload.error());
      const auto [found, added] = owners.emplace(std::move(*payload), id);
      aliases.emplace(id, found->second);
    }
    std::erase_if(Of(spec), [&aliases](const auto& entry) {
      return aliases.at(entry.first) != entry.first;
    });
    return ReferencesTo(spec.name, aliases);
  }

  std::expected<void, std::string> Equipment() {
    const std::array components{
        Content::BladeTemplateTableSpec(), Content::GripTemplateTableSpec(),
        Content::GemTemplateTableSpec(), Content::ArmorTemplateTableSpec()};
    for (const auto& spec : components) {
      if (auto done = ShareRows(spec); !done) {
        return done;
      }
    }
    const auto tables = Content::EquipmentTemplateCatalogSources();
    enum Table : std::size_t { kWeapons, kShields, kGemSets, kSockets };
    if (auto done =
            ShareGroups(tables[kGemSets].spec, tables[kSockets].spec, "set");
        !done) {
      return done;
    }
    for (const auto table : {kWeapons, kShields}) {
      if (auto done = ShareRows(tables[table].spec); !done) {
        return done;
      }
    }
    return ShareGroups(Content::LoadoutTableSpec(),
                       Content::LoadoutArmorTableSpec(), "loadout");
  }

  std::expected<void, std::string> ShareGroups(
      const Content::TableSpec& sets, const Content::TableSpec& members,
      std::string_view owner) {
    const auto columns = Columns(members);
    const auto owner_at = columns.at(owner);
    std::map<std::string, Rows> payloads;
    for (const auto& [id, row] : Of(members)) {
      auto payload = Payload(members, row, owner);
      if (!payload) return std::unexpected(payload.error());
      payloads[row.at(owner_at)].push_back(std::move(*payload));
    }
    std::map<Rows, std::string> owners;
    Aliases aliases;
    for (const auto& [id, row] : Of(sets)) {
      auto& payload = payloads[id];
      std::ranges::sort(payload);
      auto header = Payload(sets, row);
      if (!header) return std::unexpected(header.error());
      payload.insert(payload.begin(), std::move(*header));
      const auto [found, added] = owners.emplace(payload, id);
      aliases.emplace(id, found->second);
    }
    std::erase_if(Of(sets), [&aliases](const auto& entry) {
      return aliases.at(entry.first) != entry.first;
    });
    std::erase_if(Of(members), [&aliases, owner_at](const auto& entry) {
      const auto& id = entry.second.at(owner_at);
      return aliases.at(id) != id;
    });
    return ReferencesTo(sets.name, aliases);
  }

  std::expected<void, std::string> ReferencesTo(std::string_view table,
                                                const Aliases& aliases) {
    for (const auto& source : Content::EnemyCatalogGraphSources()) {
      for (const auto& column : source.spec.columns) {
        if (column.type != Content::ColumnType::kReference ||
            column.references != table) {
          continue;
        }
        if (auto done = References(source.spec, column.name, aliases); !done) {
          return done;
        }
      }
    }
    return {};
  }

  std::expected<void, std::string> References(const Content::TableSpec& spec,
                                              std::string_view column,
                                              const Aliases& aliases) {
    const auto at = Columns(spec).at(column);
    for (auto& [id, row] : Of(spec)) {
      auto& value = row.at(at);
      if (value.empty() ||
          Content::IsExplicitNoneReference(spec.columns[at], value)) {
        continue;
      }
      const auto found = aliases.find(value);
      if (found == aliases.end()) {
        return std::unexpected(std::format("{} {}: missing imported {} {}",
                                           spec.name, id, column, value));
      }
      value = found->second;
    }
    return {};
  }

  void SelectParents() {
    const auto columns = Columns(Content::EnemyTableSpec());
    const auto import_columns = Columns(Content::EnemyImportTableSpec());
    std::map<std::string, std::size_t> counts;
    for (const auto& [id, row] : Of(Content::EnemyImportTableSpec())) {
      ++counts[row.at(import_columns.at("enemy"))];
    }
    std::map<std::string, std::string> bases;
    const auto& enemies = Of(Content::EnemyTableSpec());
    for (const auto& [id, row] : enemies) {
      const auto& species = row.at(columns.at("species"));
      const auto [base, added] = bases.emplace(species, id);
      if (!added && counts.at(id) > counts.at(base->second)) {
        base->second = id;
      }
    }
    for (const auto& [id, row] : enemies) {
      const auto& base = bases.at(row.at(columns.at("species")));
      if (base != id) parents_.emplace(id, base);
    }
  }

  bool SameName(std::string_view left, std::string_view right) const {
    const auto first = strings_.find(left);
    const auto second = strings_.find(right);
    return first != strings_.end() && second != strings_.end() &&
           first->second == second->second;
  }

  void Scalars() {
    const auto& spec = Content::EnemyTableSpec();
    const auto columns = Columns(spec);
    auto& enemies = Of(spec);
    for (const auto& [child, base] : parents_) {
      auto& row = enemies.at(child);
      const auto& parent = enemies.at(base);
      for (std::size_t at = 0; at < spec.columns.size(); ++at) {
        const auto& column = spec.columns[at];
        if (!column.optional || column.name == "extends") continue;
        if (row[at] == parent[at] ||
            (column.name == "name" && SameName(row[at], parent[at]))) {
          row[at].clear();
        }
      }
      row.at(columns.at("extends")) = base;
    }
  }

  static bool ReduceJoinedRow(const Content::TableSpec& spec,
                              std::span<const std::string_view> keys,
                              const enemy_source::Cells& parent,
                              enemy_source::Cells& row) {
    bool changed = false;
    for (std::size_t at = 0; at < spec.columns.size(); ++at) {
      const auto& column = spec.columns[at];
      if (column.name == "id" || column.name == "enemy" ||
          std::ranges::find(keys, column.name) != keys.end()) {
        continue;
      }
      if (row[at] != parent[at]) {
        changed = true;
      } else if (column.optional) {
        row[at].clear();
      }
    }
    return changed;
  }

  void Joined(const Content::TableSpec& spec,
              std::span<const std::string_view> keys) {
    const auto columns = Columns(spec);
    const auto original = Of(spec);
    std::map<enemy_source::Cells, const enemy_source::Cells*> index;
    for (const auto& [id, row] : original) {
      enemy_source::Cells key{row.at(columns.at("enemy"))};
      for (const auto column : keys) key.push_back(row.at(columns.at(column)));
      index.emplace(std::move(key), &row);
    }
    auto& rows = Of(spec);
    for (auto row = rows.begin(); row != rows.end();) {
      bool keep = true;
      const auto parent = parents_.find(row->second.at(columns.at("enemy")));
      if (parent != parents_.end()) {
        enemy_source::Cells key{parent->second};
        for (const auto column : keys) {
          key.push_back(row->second.at(columns.at(column)));
        }
        const auto base = index.find(key);
        if (base != index.end()) {
          keep = ReduceJoinedRow(spec, keys, *base->second, row->second);
        }
      }
      if (keep) {
        ++row;
      } else {
        row = rows.erase(row);
      }
    }
  }

  void Actors() {
    auto& rows = Of(Content::EnemyActorBindingTableSpec());
    for (const auto& [child, base] : parents_) {
      const auto row = rows.find(child);
      const auto parent = rows.find(base);
      if (row != rows.end() && parent != rows.end() &&
          std::ranges::equal(std::span(row->second).subspan(1),
                             std::span(parent->second).subspan(1))) {
        rows.erase(row);
      }
    }
  }

  GraphRows& tables_;
  const Strings& strings_;
  Aliases parents_;
};

class GraphImporter {
 public:
  GraphImporter(const EnemySourceCollection& sources,
                const EnemyGraphResources& resources)
      : sources_(sources), resources_(resources) {}

  std::expected<ImportedEnemyGraph, std::string> Run(
      std::span<const EnemyGraphIdentity> identities) {
    if (auto checked = Read(identities); !checked) {
      return std::unexpected(checked.error());
    }
    if (auto reduced = GraphReduction(rows_, strings_).Run(); !reduced) {
      return std::unexpected(reduced.error());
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

  std::expected<std::vector<EnemyGraphIdentity>, std::string> Identities(
      std::span<const EnemyGraphIdentity> identities) {
    if (auto checked = Read(identities); !checked) {
      return std::unexpected(checked.error());
    }
    std::map<EnemyValue, std::string> owners;
    Aliases aliases;
    for (const auto& [id, rows] : enemies_) {
      auto value = ComparisonValue(rows);
      if (!value) return std::unexpected(value.error());
      const auto [found, added] = owners.emplace(std::move(*value), id);
      aliases.emplace(id, found->second);
    }
    std::vector<EnemyGraphIdentity> result;
    for (const auto& [key, identity] : identities_) {
      auto copy = *identity;
      copy.enemy = aliases.at(copy.enemy);
      result.push_back(std::move(copy));
    }
    return result;
  }

 private:
  std::expected<void, std::string> Read(
      std::span<const EnemyGraphIdentity> identities) {
    if (auto checked = Index(identities); !checked) {
      return checked;
    }
    for (const auto& [key, record] : records_) {
      if (auto added = Record(*record, *identities_.at(key)); !added) {
        return std::unexpected(std::format("{} record {}: {}", key.first,
                                           key.second, added.error()));
      }
    }
    return {};
  }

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
    if ((archetype.weapon != nullptr) !=
            archetype.weapon_model_id.has_value() ||
        (archetype.shield != nullptr) !=
            archetype.shield_model_id.has_value()) {
      return std::unexpected(id + ": incomplete named equipment bindings");
    }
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
        {identity.enemy, archetype.weapon_model_id.value_or(""),
         archetype.shield_model_id.value_or("")},
        *body, resources_.items);
    if (!equipment) return std::unexpected(equipment.error());
    auto definition = ImportEnemyDefinition(
        record.fields,
        {identity.enemy, identity.species, equipment->loadout, equipment->loot,
         record.import},
        *body,
        {resources_.battle, resources_.executable, resources_.files,
         resources_.manifest, archetype, resources_.actions});
    if (!definition) return std::unexpected(definition.error());
    auto rows = DefinitionRows(*definition, *equipment, canonical);
    if (!rows) return std::unexpected(rows.error());
    return Merge(identity, std::move(*rows), *definition);
  }

  const EnemySourceCollection& sources_;
  const EnemyGraphResources& resources_;
  std::map<SourceKey, const EnemyGraphIdentity*> identities_;
  std::map<SourceKey, const EnemySourceRecord*> records_;
  GraphRows rows_;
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

std::expected<std::vector<EnemyGraphIdentity>, std::string>
CanonicalEnemyGraphIdentities(const EnemySourceCollection& sources,
                              std::span<const EnemyGraphIdentity> identities,
                              const EnemyGraphResources& resources) {
  return GraphImporter(sources, resources).Identities(identities);
}

}  // namespace VS::Extract
