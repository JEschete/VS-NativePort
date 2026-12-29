#include "Extract/EnemyGraphConversion.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/ActionCategoryCatalog.hpp"
#include "Content/EnemyCatalogLoading.hpp"
#include "Content/JsonText.hpp"
#include "Content/NativeText.hpp"
#include "Content/RoomDefinition.hpp"
#include "Core/Sha256.hpp"
#include "Extract/AssetLabels.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/EnemyIdentityPolicy.hpp"
#include "Extract/SceneAuthoring.hpp"
#include "Extract/TextContribution.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {
using Texts = std::map<std::string, std::string, std::less<>>;
using Content::JsonDocument;
constexpr std::string_view kImportSchema = "vs.enemy-graph-import";
constexpr std::array kIdentityColumns{
    Content::ColumnSpec{
        .name = "source",
        .type = Content::ColumnType::kText,
        .references = {},
        .description = "Original canonical ZND path; import mapping only."},
    Content::ColumnSpec{
        .name = "template_index",
        .type = Content::ColumnType::kInteger,
        .minimum = 0,
        .maximum = std::numeric_limits<std::uint32_t>::max(),
        .references = {},
        .description =
            "Zero-based original template slot; not a native identity."},
    Content::ColumnSpec{
        .name = "enemy",
        .type = Content::ColumnType::kReference,
        .references = "enemies",
        .description = "Explicit semantic enemy definition ID."},
    Content::ColumnSpec{.name = "species",
                        .type = Content::ColumnType::kReference,
                        .references = "species",
                        .description =
                            "Explicit semantic species ID; intake never infers "
                            "one from a name."},
    Content::ColumnSpec{.name = "body_plan",
                        .type = Content::ColumnType::kReference,
                        .references = "body-plans",
                        .description = "Explicit semantic body-plan ID."},
};
constexpr std::array<std::string_view, 2> kIdentityKey{
    "source",
    "template_index",
};
constexpr Content::TableSpec kIdentitySpec{
    .name = "enemy-source-bindings",
    .description =
        "Explicit import mappings from original records to native enemy "
        "identities.",
    .columns = kIdentityColumns,
    .key = kIdentityKey,
};

std::span<const std::byte> Bytes(std::string_view text) {
  return std::as_bytes(std::span(text));
}

std::expected<std::string, std::string> ReadText(
    const std::filesystem::path& path) {
  auto bytes = ReadFileBytes(path);
  if (!bytes) return std::unexpected(bytes.error());
  return std::string(reinterpret_cast<const char*>(bytes->data()),
                     bytes->size());
}

std::expected<void, std::string> CheckIdentitySchema(
    const std::filesystem::path& bindings) {
  auto path = bindings;
  path.replace_extension(".schema.json");
  auto bytes = ReadFileBytes(path);
  if (!bytes) return std::unexpected(bytes.error());
  auto schema = Content::ParseJsonText(*bytes, Platform::PathText(path));
  if (!schema) return std::unexpected(schema.error());
  const auto expected = Content::FormatTableSchema(kIdentitySpec);
  auto compiled = Content::ParseJsonText(Bytes(expected), kIdentitySpec.name);
  if (!compiled) return std::unexpected(compiled.error());
  if (nlohmann::json(*schema) != nlohmann::json(*compiled)) {
    return std::unexpected(Platform::PathText(path) +
                           ": unsupported enemy-source-bindings schema; use "
                           "the supplied version-1 declaration");
  }
  return {};
}

// Reads the original sources and base shared catalogs, then composes them with
// `use`, which receives the collection and the resources borrowing them.
template <typename Result, typename Use>
std::expected<Result, std::string> WithEnemyInputs(
    const Content::DataStore& store, const Use& use) {
  const auto read = [&store](std::string_view path) {
    return ReadText(store.Root() / Platform::Utf8Path(path));
  };
  auto sources = ReadEnemySources(store, read);
  if (!sources) return std::unexpected(sources.error());
  auto battle = ReadSource(store.Root(), Content::kEnemyCatalogSource);
  auto executable = ReadSource(store.Root(), "SLUS_010.40");
  if (!battle) return std::unexpected(battle.error());
  if (!executable) return std::unexpected(executable.error());
  auto names = ReadLimbDisplayNames(*battle);
  if (!names) return std::unexpected(names.error());
  auto item_csv = read(Content::kItemTablePath);
  auto category_csv = read(Content::kActionCategoriesPath);
  auto action_csv = read(Content::kActionsPath);
  auto hits_csv = read(Content::kActionHitsPath);
  if (!item_csv) return std::unexpected(item_csv.error());
  if (!category_csv) return std::unexpected(category_csv.error());
  if (!action_csv) return std::unexpected(action_csv.error());
  if (!hits_csv) return std::unexpected(hits_csv.error());
  auto items = Content::ParseItems(*item_csv);
  const auto categories = Content::ParseActionCategoryCatalog(*category_csv);
  if (!categories) return std::unexpected(categories.error());
  auto actions =
      Content::ParseActionCatalog(*action_csv, *hits_csv, *categories);
  if (!items) return std::unexpected(items.error());
  if (!actions) return std::unexpected(actions.error());
  const Content::ConversionManifest* const manifest = store.Conversions();
  if (manifest == nullptr) {
    return std::unexpected("enemy graph: missing conversion manifest");
  }
  return use(*sources,
             EnemyGraphResources{*battle, *executable, store.Entries(),
                                 *manifest, *items, *actions, *names});
}

std::expected<std::optional<std::string>, std::string> ExistingText(
    const std::filesystem::path& root, std::string_view file) {
  const auto path = root / Platform::Utf8Path(file);
  std::error_code error;
  const bool exists = std::filesystem::exists(path, error);
  if (error) return std::unexpected(std::string(file) + ": " + error.message());
  if (!exists) return std::nullopt;
  auto bytes = ReadFileBytes(path);
  if (!bytes) return std::unexpected(bytes.error());
  return std::string(reinterpret_cast<const char*>(bytes->data()),
                     bytes->size());
}

JsonDocument ImportSnapshot(const ImportedEnemyGraph& graph,
                            const Texts& generated) {
  auto bindings = JsonDocument::object();
  for (const auto& table : graph.tables) {
    auto rows = JsonDocument::array();
    for (const auto& row : table.rows) {
      auto binding = JsonDocument::object();
      for (std::size_t at = 0; at < table.source.spec.columns.size(); ++at) {
        const auto& column = table.source.spec.columns[at];
        const bool origin =
            table.source.spec.name == Content::EnemyImportTableSpec().name &&
            (column.name == "source" || column.name == "template_index");
        if (column.type == Content::ColumnType::kId ||
            column.type == Content::ColumnType::kReference || origin) {
          binding[std::string(column.name)] = row.at(at);
        }
      }
      rows.push_back(std::move(binding));
    }
    bindings[std::string(table.source.spec.name)] = std::move(rows);
  }
  auto text_ids = JsonDocument::array();
  for (const auto& [id, value] : graph.strings) text_ids.push_back(id);
  bindings["text-ids"] = std::move(text_ids);
  const auto values = Content::FormatJsonText(
      JsonDocument{{"files", generated}, {"strings", graph.strings}});
  const auto references = Content::FormatJsonText(bindings);
  return {{"schema", kImportSchema},
          {"schema_version", 1},
          {"graph_sha256", Core::Sha256Hex(Bytes(values))},
          {"bindings_sha256", Core::Sha256Hex(Bytes(references))}};
}

Texts GenerateTables(const ImportedEnemyGraph& graph);

using PriorIds = std::map<std::string, std::string, std::less<>>;
constexpr std::array<std::string_view, 2> kStatSchemas{
    "catalogs/enemies/enemies.schema.json",
    "catalogs/enemies/enemy-parts.schema.json",
};

// Before #200 the lexical owner of a proven equivalent group was chosen
// by disc-path ID, not by its subsequent display-derived slug.
PriorIds PreviousIds(const Content::ConversionManifest& manifest,
                     const EnemySourceCollection& sources, bool disc) {
  PriorIds aliases;
  for (const auto& output : manifest.outputs) {
    if (output.alias_of.empty()) continue;
    const bool original = output.id.starts_with("model.obj.") ||
                          output.id.starts_with("animation.obj.") ||
                          output.id.starts_with("archetype.map.");
    const bool role = output.id.starts_with("model.character.untitled-") ||
                      output.id.starts_with("model.weapon.untitled-") ||
                      output.id.starts_with("animation.untitled-") ||
                      output.id.starts_with("archetype.untitled-");
    if (disc ? !original : !role) continue;
    const auto* owner = manifest.Find(output.alias_of);
    if (owner && owner->source == output.source &&
        owner->source_sha256 == output.source_sha256) {
      aliases.emplace(owner->id, output.id);
    }
  }
  PriorIds groups;
  for (const auto& [id, canonical] : sources.canonical_archetypes) {
    const auto found = aliases.find(id);
    const auto& previous = found == aliases.end() ? id : found->second;
    auto [entry, inserted] = groups.emplace(canonical, previous);
    if (!inserted && previous < entry->second) entry->second = previous;
  }
  for (const auto& [id, previous] : groups) {
    if (id != previous) aliases[id] = previous;
  }
  return aliases;
}

std::expected<bool, std::string> MatchesPreviousRoles(
    const std::filesystem::path& root, const ImportedEnemyGraph& graph,
    const JsonDocument& previous, const PriorIds& aliases) {
  if (aliases.empty()) return false;
  auto prior = graph;
  bool renamed = false;
  for (auto& table : prior.tables) {
    const auto& columns = table.source.spec.columns;
    for (std::size_t index = 0; index < columns.size(); ++index) {
      const auto& column = columns[index];
      if (column.type != Content::ColumnType::kReference ||
          (column.references != "archetypes" &&
           column.references != "animations" &&
           column.references != "weapon-models" &&
           column.references != "character-models")) {
        continue;
      }
      for (auto& row : table.rows) {
        const auto alias = aliases.find(row.at(index));
        if (alias == aliases.end()) continue;
        row.at(index) = alias->second;
        renamed = true;
      }
    }
  }
  if (!renamed) return false;
  auto generated = GenerateTables(prior);
  // #593 changed two generated schemas. Include their exact previous bytes
  // in the old value fingerprint; no edited CSV participates in this proof.
  for (const auto key : kStatSchemas) {
    auto bytes = ExistingText(root, key);
    if (!bytes) return std::unexpected(bytes.error());
    if (*bytes) generated.at(std::string(key)) = std::move(**bytes);
  }
  return ImportSnapshot(prior, generated) == previous;
}

std::expected<bool, std::string> CheckSnapshot(
    const Content::DataStore& store,
    const Content::ConversionManifest& previous, const JsonDocument& snapshot,
    const ImportedEnemyGraph& graph, const EnemySourceCollection& sources,
    bool force) {
  const auto* old = previous.Find(Content::kEnemyCatalogOutputId);
  if (old == nullptr) return false;
  if (std::ranges::find(old->files, kEnemyGraphImportPath) ==
      old->files.end()) {
    return std::unexpected(
        "enemy graph: existing output has no import snapshot; explicit "
        "authoring migration required");
  }
  auto bytes =
      ReadFileBytes(store.Root() / Platform::Utf8Path(kEnemyGraphImportPath));
  if (!bytes) return std::unexpected(bytes.error());
  auto json = Content::ParseJsonText(*bytes, kEnemyGraphImportPath);
  if (!json) return std::unexpected(json.error());
  const Content::JsonMembers fields(*json, std::string(kEnemyGraphImportPath));
  if (auto valid = Content::CheckJsonSchema(fields, kEnemyGraphImportPath,
                                            kImportSchema, 1);
      !valid) {
    return std::unexpected(valid.error());
  }
  if (auto valid = fields.Only(
          {"schema", "schema_version", "graph_sha256", "bindings_sha256"});
      !valid) {
    return std::unexpected(valid.error());
  }
  for (const auto key : {"bindings_sha256", "graph_sha256"}) {
    auto hash = fields.String(key);
    if (!hash || !Content::IsLowercaseSha256(*hash)) {
      return std::unexpected(fields.Where(key) + ": invalid import hash");
    }
    if (*hash == snapshot.at(key).get_ref<const std::string&>()) continue;
    if (std::string_view(key) == "bindings_sha256") {
      for (const bool disc : {false, true}) {
        auto matched = MatchesPreviousRoles(
            store.Root(), graph, *json, PreviousIds(previous, sources, disc));
        if (!matched) return std::unexpected(matched.error());
        if (*matched) return true;
      }
      return std::unexpected(
          "enemy graph: generated identities or bindings changed; explicit "
          "authoring and persisted-identity migration required");
    }
    if (!force) {
      return std::unexpected(
          "enemy graph: generation changed; preserve authored edits or "
          "explicitly use --force");
    }
  }
  return false;
}

Texts GenerateTables(const ImportedEnemyGraph& graph) {
  Texts generated;
  for (const auto& table : graph.tables) {
    generated.emplace(table.source.file.generic_string(),
                      Content::FormatTable(table.source.spec, table.rows));
    auto schema = table.source.file;
    schema.replace_extension(".schema.json");
    generated.emplace(schema.generic_string(),
                      Content::FormatTableSchema(table.source.spec));
  }
  return generated;
}

struct SelectedFiles {
  std::vector<Content::ImageFile> changed;
  std::vector<Content::PendingCatalogTable> pending;
};

std::expected<SelectedFiles, std::string> SelectFiles(
    const Content::DataStore& store, const Texts& generated, bool force,
    bool migrate_snapshot) {
  SelectedFiles files;
  for (const auto& [path, value] : generated) {
    auto old = ExistingText(store.Root(), path);
    if (!old) return std::unexpected(old.error());
    const bool retain =
        !force && old->has_value() &&
        !(migrate_snapshot && (path == kEnemyGraphImportPath ||
                               std::ranges::contains(kStatSchemas, path)));
    const auto& selected = retain ? **old : value;
    if (path.ends_with(".schema.json") && selected != value) {
      return std::unexpected(
          path + ": generated schema changed; explicitly use --force");
    }
    if (!*old || selected != **old) {
      const auto bytes = Bytes(selected);
      files.changed.push_back({path, {bytes.begin(), bytes.end()}});
    }
    if (path.ends_with(".csv")) {
      files.pending.push_back({Platform::Utf8Path(path), selected});
    }
  }
  return files;
}

std::expected<Content::ConversionOutput, std::string> Registration(
    std::span<const Content::SourceDependency> sources, const Texts& files) {
  Content::ConversionOutput output{
      .id = std::string(Content::kEnemyCatalogOutputId),
      .source = std::string(Content::kEnemyCatalogSource),
      .source_sha256 = {},
      .converter = std::string(Content::kEnemyCatalogConverter.name),
      .files = {},
      .dependencies = {},
      .note = "Complete relational enemy graph; original bindings retained.",
      .alias_of = {}};
  for (const auto& source : sources) {
    if (source.source == output.source) {
      output.source_sha256 = source.source_sha256;
    } else {
      output.dependencies.push_back(source);
    }
  }
  if (output.source_sha256.empty()) {
    return std::unexpected("enemy graph: missing authenticated BATTLE source");
  }
  for (const auto& [path, value] : files) output.files.push_back(path);
  return output;
}

std::expected<void, std::string> ValidatePending(
    const Content::DataStore& store,
    const Content::ConversionManifest& manifest,
    std::span<const Content::PendingCatalogTable> pending,
    std::string_view text) {
  auto tables = Content::DataStore::CatalogSources(manifest);
  if (!tables) return std::unexpected(tables.error());
  auto identities = Content::EnemyCatalogResourceIdentities(store);
  if (!identities) return std::unexpected(identities.error());
  auto database = Content::CatalogDatabase::Preview(store.Root(), *tables,
                                                    pending, *identities);
  if (!database) return std::unexpected(database.error());
  auto names = Content::PreviewNativeTextAssets(store, Bytes(text));
  if (!names) return std::unexpected(names.error());
  auto items = Content::LoadItems(*database);
  if (!items) return std::unexpected(items.error());
  auto materials = Content::LoadMaterials(*database);
  if (!materials) return std::unexpected(materials.error());
  auto actions = Content::LoadActionCatalog(*database);
  if (!actions) return std::unexpected(actions.error());
  auto graph = Content::LoadEnemyCatalogGraph(*database, store, names->catalog,
                                              *items, *materials, *actions);
  if (!graph) return std::unexpected(graph.error());
  return {};
}

std::expected<TableConversionReport, std::string> Publish(
    const Content::DataStore& store, const ImportedEnemyGraph& graph,
    std::span<const Content::SourceDependency> sources,
    const EnemySourceCollection& originals, bool force) {
  const auto* previous = store.Conversions();
  if (previous == nullptr) {
    return std::unexpected("enemy graph: missing conversion manifest");
  }
  auto current = Content::LoadConversionManifest(store.Root());
  if (!current) return std::unexpected(current.error());
  if (!*current || **current != *previous) {
    return std::unexpected(
        "enemy graph: resource snapshot is no longer current");
  }
  auto generated = GenerateTables(graph);
  const auto snapshot = ImportSnapshot(graph, generated);
  const auto migrate =
      CheckSnapshot(store, *previous, snapshot, graph, originals, force);
  if (!migrate) return std::unexpected(migrate.error());
  generated.emplace(kEnemyGraphImportPath,
                    Content::FormatJsonText(snapshot) + "\n");
  auto output = Registration(sources, generated);
  if (!output) return std::unexpected(output.error());
  if (auto owned =
          CheckAuthoringOwnership(*previous, store.Root(), *output, force);
      !owned) {
    return std::unexpected(owned.error());
  }
  auto batch = StartBatch(*previous, Content::kEnemyCatalogConverter.name,
                          Content::kEnemyCatalogConverter.version, force);
  if (!force && previous->Find(output->id) != nullptr && !batch.reuse) {
    return std::unexpected(
        "enemy graph: converter changed; explicit authoring migration "
        "required");
  }
  batch.outputs.push_back(*output);
  auto selected = SelectFiles(store, generated, force, *migrate);
  if (!selected) return std::unexpected(selected.error());
  auto text = PrepareTextContribution(store.Root(), *previous,
                                      {"enemy-graph",
                                       "text.",
                                       {output->source, output->source_sha256},
                                       graph.strings,
                                       output->dependencies},
                                      force);
  if (!text) return std::unexpected(text.error());
  auto manifest = *previous;
  const std::array batches{batch, text->batch};
  for (const auto& part : batches) {
    ReplaceConverterOutputs(manifest, part.name, part.version, part.outputs);
  }
  if (auto valid = ValidatePending(store, manifest, selected->pending,
                                   text->catalog_json);
      !valid) {
    return std::unexpected(valid.error());
  }
  if (selected->changed.empty() && text->files.empty() &&
      manifest == *previous) {
    return TableConversionReport{.unchanged = 1};
  }
  std::vector<OutputBytes> files;
  for (const auto& file : selected->changed) {
    files.push_back({file.name, file.bytes});
  }
  for (const auto& file : text->files) files.push_back({file.name, file.bytes});
  auto published =
      PublishPreparedBatches(store.Root(), *previous, batches, files);
  if (!published) return std::unexpected(published.error());
  return TableConversionReport{.converted = 1, .removed = *published};
}
}  // namespace

const Content::TableSpec& EnemyGraphIdentityTableSpec() {
  return kIdentitySpec;
}

std::expected<std::vector<EnemyGraphIdentity>, std::string>
ParseEnemyGraphIdentities(std::string_view csv, std::string_view file) {
  constexpr std::size_t kSourceColumn = 0, kSlotColumn = 1, kEnemyColumn = 2,
                        kSpeciesColumn = 3, kBodyColumn = 4;
  auto rows = Content::ReadTable(kIdentitySpec, csv, file);
  if (!rows) return std::unexpected(rows.error());
  std::vector<EnemyGraphIdentity> identities;
  for (const auto& row : *rows) {
    if (!Content::IsDataRelativePath(row.cells.at(kSourceColumn))) {
      return std::unexpected(
          Content::CellError(file, row.line, "source",
                             "expected a data-relative original ZND path"));
    }
    identities.push_back(
        {row.cells.at(kSourceColumn),
         static_cast<std::uint32_t>(row.values.at(kSlotColumn)),
         row.cells.at(kEnemyColumn), row.cells.at(kSpeciesColumn),
         row.cells.at(kBodyColumn)});
  }
  return identities;
}

std::expected<TableConversionReport, std::string> ConvertDiscEnemies(
    const std::filesystem::path& root, const std::filesystem::path& bindings,
    bool force) {
  if (auto schema = CheckIdentitySchema(bindings); !schema) {
    return std::unexpected(schema.error());
  }
  auto csv = ReadText(bindings);
  if (!csv) return std::unexpected(csv.error());
  auto identities =
      ParseEnemyGraphIdentities(*csv, Platform::PathText(bindings));
  if (!identities) return std::unexpected(identities.error());
  auto store = Content::DataStore::LoadResources(root);
  if (!store) return std::unexpected(store.error());
  return WithEnemyInputs<TableConversionReport>(
      **store,
      [&store, &identities, force](const EnemySourceCollection& sources,
                                   const EnemyGraphResources& resources) {
        return ConvertEnemyGraph(**store, sources, *identities, resources,
                                 force);
      });
}

std::expected<EnemyBindingReport, std::string> WriteDiscEnemyBindings(
    const std::filesystem::path& root, const std::filesystem::path& bindings,
    bool force) {
  auto store = Content::DataStore::LoadResources(root);
  if (!store) return std::unexpected(store.error());
  auto identities = WithEnemyInputs<std::vector<EnemyGraphIdentity>>(
      **store, [](const EnemySourceCollection& sources,
                  const EnemyGraphResources& resources) {
        return AssignEnemyGraphIdentities(sources, resources);
      });
  if (!identities) return std::unexpected(identities.error());
  std::vector<std::vector<std::string>> rows;
  std::set<std::string_view> enemies;
  std::set<std::string_view> species;
  std::set<std::string_view> body_plans;
  for (const auto& identity : *identities) {
    rows.push_back({identity.source, std::to_string(identity.template_index),
                    identity.enemy, identity.species, identity.body_plan});
    enemies.insert(identity.enemy);
    species.insert(identity.species);
    body_plans.insert(identity.body_plan);
  }
  EnemyBindingReport report{.bindings = rows.size(),
                            .enemies = enemies.size(),
                            .species = species.size(),
                            .body_plans = body_plans.size()};
  std::error_code error;
  const auto csv = std::filesystem::absolute(bindings, error);
  if (error) {
    return std::unexpected(Platform::PathText(bindings) + ": " +
                           error.message());
  }
  auto schema = csv;
  schema.replace_extension(".schema.json");
  const std::array<std::pair<std::string, std::string>, 2> files{{
      {Platform::PathText(csv.filename()),
       Content::FormatTable(kIdentitySpec, rows)},
      {Platform::PathText(schema.filename()),
       Content::FormatTableSchema(kIdentitySpec)},
  }};
  std::vector<OutputBytes> changed;
  for (const auto& [name, text] : files) {
    auto old = ExistingText(csv.parent_path(), name);
    if (!old) return std::unexpected(old.error());
    if (*old && **old == text) continue;
    if (*old && !force) {
      return std::unexpected(
          Platform::PathText(csv.parent_path() / Platform::Utf8Path(name)) +
          ": differs from the generated bindings; explicitly use --force");
    }
    changed.push_back({name, Bytes(text)});
  }
  if (changed.empty()) return report;
  if (auto written = WriteOutputFiles(csv.parent_path(), changed); !written) {
    return std::unexpected(written.error());
  }
  report.written = true;
  return report;
}

std::expected<TableConversionReport, std::string> ConvertEnemyGraph(
    const Content::DataStore& store, const EnemySourceCollection& sources,
    std::span<const EnemyGraphIdentity> identities,
    const EnemyGraphResources& resources, bool force) {
  auto graph = ImportEnemyGraph(sources, identities, resources);
  if (!graph) return std::unexpected(graph.error());
  auto dependencies =
      CollectEnemyGraphDependencies(store, sources, resources, *graph);
  if (!dependencies) return std::unexpected(dependencies.error());
  return Publish(store, *graph, *dependencies, sources, force);
}
namespace {
constexpr std::string_view kPreviousEnemy = "enemy.untitled";
constexpr std::string_view kPreviousSpecies = "species.untitled";
constexpr std::string_view kPreviousBody = "bodyplan.untitled";
constexpr std::string_view kPlaceholder = "player-body-placeholder";
using TextMove = std::pair<std::string_view, std::string_view>;
constexpr std::array kTextMoves{
    TextMove{"text.enemy.untitled.weapon-name",
             "text.enemy.player-body-placeholder.weapon-name"},
    TextMove{"text.species.untitled.name",
             "text.species.player-body-placeholder.name"},
};

std::string EnemyRoleId(const std::string& id) {
  if (id == "enemy-kind.untitled-0") {
    return "enemy-kind.player-body-placeholder";
  }
  for (const auto& [from, to] : kTextMoves) {
    if (id == from) return std::string(to);
  }
  if (id == kPreviousEnemy || id == kPreviousSpecies || id == kPreviousBody ||
      id.starts_with("bodyplan.untitled.") ||
      id.starts_with("part-stats.enemy.untitled.") ||
      id.starts_with("damage-share.enemy.untitled.")) {
    auto result = id;
    constexpr std::string_view kBlank = "untitled";
    result.replace(result.find(kBlank), kBlank.size(), kPlaceholder);
    return result;
  }
  return id;
}

using RoleResult = std::expected<std::size_t, std::string>;

std::expected<void, std::string> MoveEnemyCells(const Content::DataStore& store,
                                                const std::string& path,
                                                const Content::TableSpec& spec,
                                                Texts& pending) {
  auto text = ReadText(store.Root() / Platform::Utf8Path(path));
  if (!text) return std::unexpected(text.error());
  if (!text->contains(".untitled")) return {};
  auto csv = Content::ParseCsv(*text, path);
  if (!csv) return std::unexpected(csv.error());
  if (csv->empty()) return std::unexpected(path + ": missing header");
  const auto& header = csv->front().fields;
  bool changed = false;
  for (const auto& column : spec.columns) {
    if (column.type != Content::ColumnType::kId &&
        column.type != Content::ColumnType::kReference) {
      continue;
    }
    const auto field = std::ranges::find(header, column.name);
    if (field == header.end()) continue;
    const auto at = static_cast<std::size_t>(field - header.begin());
    for (auto& row : std::span(*csv).subspan(1)) {
      if (row.fields.size() != header.size()) {
        return std::unexpected(
            std::format("{}:{}: invalid row width", path, row.line));
      }
      auto next = EnemyRoleId(row.fields[at]);
      if (next == row.fields[at]) continue;
      row.fields[at] = std::move(next);
      changed = true;
    }
  }
  if (!changed) return {};
  auto formatted = FormatEditedRows(*std::move(csv));
  if (auto valid = Content::ReadTable(spec, formatted, path); !valid) {
    return std::unexpected(valid.error());
  }
  pending.emplace(path, std::move(formatted));
  return {};
}

std::expected<void, std::string> MoveEnemyPlacements(
    const Content::DataStore& store,
    const Content::ConversionManifest& manifest, Texts& pending) {
  const JsonDocument::json_pointer placements("/gameplay/placements");
  for (const auto& owner : manifest.outputs) {
    if (owner.converter != Content::kRoomConverterName ||
        !owner.alias_of.empty()) {
      continue;
    }
    const auto dir = Content::RoomDirectoryOf(owner.id);
    if (!dir) return std::unexpected(dir.error());
    const auto path = *dir + "/room.json";
    if (!std::ranges::contains(owner.files, path)) {
      return std::unexpected(owner.id + ": missing room ownership");
    }
    auto text = ReadText(store.Root() / Platform::Utf8Path(path));
    if (!text) return std::unexpected(text.error());
    if (!text->contains(kPreviousEnemy)) continue;
    auto doc = Content::ParseJsonText(Bytes(*text), path);
    if (!doc) return std::unexpected(doc.error());
    if (!doc->contains("id") || doc->at("id") != owner.id ||
        !doc->contains(placements)) {
      return std::unexpected(
          path + ": mismatched room identity or missing placements");
    }
    bool changed = false;
    for (auto& row : doc->at(placements)) {
      if (row.contains("enemy") && row.at("enemy") == "enemy.untitled") {
        row.at("enemy") = EnemyRoleId(std::string(kPreviousEnemy));
        changed = true;
      }
    }
    if (changed) {
      auto selected = owner;
      selected.files = {path};
      if (auto owned =
              CheckAuthoringOwnership(manifest, store.Root(), selected, false);
          !owned) {
        return owned;
      }
      pending.emplace(path, Content::FormatJsonText(*doc) + "\n");
    }
  }
  return {};
}

RoleResult PublishEnemyRoles(const Content::DataStore& store,
                             const ImportedEnemyGraph& graph,
                             const EnemyGraphResources& resources,
                             const EnemySourceCollection& sources) {
  const auto& manifest = resources.manifest;
  auto dependencies =
      CollectEnemyGraphDependencies(store, sources, resources, graph);
  if (!dependencies) return std::unexpected(dependencies.error());
  auto generated = GenerateTables(graph);
  const auto snapshot = ImportSnapshot(graph, generated);
  generated.emplace(kEnemyGraphImportPath,
                    Content::FormatJsonText(snapshot) + "\n");
  auto output = Registration(*dependencies, generated);
  if (!output) return std::unexpected(output.error());
  const auto* registered = manifest.Find(output->id);
  if (!registered || *output != *registered) {
    return std::unexpected("enemy roles: source or registered outputs changed");
  }
  if (auto owned =
          CheckAuthoringOwnership(manifest, store.Root(), *output, false);
      !owned) {
    return std::unexpected(owned.error());
  }
  auto text = PrepareTextContribution(store.Root(), manifest,
                                      {"enemy-graph",
                                       "text.",
                                       {output->source, output->source_sha256},
                                       graph.strings,
                                       output->dependencies,
                                       kTextMoves},
                                      false);
  if (!text) return std::unexpected(text.error());
  Texts pending;
  for (const auto& table : graph.tables) {
    auto moved = MoveEnemyCells(store, table.source.file.generic_string(),
                                table.source.spec, pending);
    if (!moved) return std::unexpected(moved.error());
  }
  std::vector<Content::PendingCatalogTable> tables;
  for (const auto& [path, csv] : pending) {
    tables.push_back({Platform::Utf8Path(path), csv});
  }
  if (auto checked =
          ValidatePending(store, manifest, tables, text->catalog_json);
      !checked) {
    return std::unexpected(checked.error());
  }
  const auto kinds = Content::ZoneTable::kKinds;
  if (auto moved = MoveEnemyCells(store, Content::ZoneTablePath(kinds),
                                  Content::ZoneTableSpec(kinds), pending);
      !moved) {
    return std::unexpected(moved.error());
  }
  if (auto moved =
          MoveEnemyCells(store, std::string(Content::kEnemyBindingsFile),
                         kIdentitySpec, pending);
      !moved) {
    return std::unexpected(moved.error());
  }
  if (auto moved = MoveEnemyPlacements(store, manifest, pending); !moved) {
    return std::unexpected(moved.error());
  }
  pending.emplace(kEnemyGraphImportPath,
                  generated.at(std::string(kEnemyGraphImportPath)));
  std::vector<OutputBytes> files;
  for (const auto& [path, value] : pending) {
    files.push_back({path, Bytes(value)});
  }
  for (const auto& file : text->files) files.push_back({file.name, file.bytes});
  if (auto written = WriteOutputFiles(store.Root(), files); !written) {
    return std::unexpected(written.error());
  }
  return files.size();
}

RoleResult UpgradeGeneratedBindings(const Content::DataStore& store,
                                    const EnemySourceCollection& sources,
                                    const EnemyGraphResources& resources,
                                    std::vector<EnemyGraphIdentity>& bindings) {
  auto before = ImportEnemyGraph(sources, bindings, resources);
  if (!before) return std::unexpected(before.error());
  const auto prior = ImportSnapshot(*before, GenerateTables(*before));
  const auto checked =
      CheckSnapshot(store, resources.manifest, prior, *before, sources, false);
  if (!checked) return std::unexpected(checked.error());
  if (*checked) {
    return std::unexpected(
        "enemy roles: run enemies with the current bindings to upgrade the "
        "import snapshot first");
  }
  for (auto& row : bindings) {
    row.enemy = EnemyRoleId(row.enemy);
    row.species = EnemyRoleId(row.species);
    row.body_plan = EnemyRoleId(row.body_plan);
  }
  const auto generated = AssignEnemyGraphIdentities(sources, resources);
  if (!generated) return std::unexpected(generated.error());
  if (*generated != bindings) {
    return std::unexpected(
        "enemy roles: refusing to rewrite custom source bindings");
  }
  auto graph = ImportEnemyGraph(sources, bindings, resources);
  if (!graph) return std::unexpected(graph.error());
  return PublishEnemyRoles(store, *graph, resources, sources);
}
}  // namespace

RoleResult UpgradeEnemyRoles(const std::filesystem::path& root) {
  const auto path = root / Platform::Utf8Path(Content::kEnemyBindingsFile);
  if (auto valid = CheckIdentitySchema(path); !valid) {
    return std::unexpected(valid.error());
  }
  auto csv = ReadText(path);
  if (!csv) return std::unexpected(csv.error());
  auto bindings = ParseEnemyGraphIdentities(*csv, Platform::PathText(path));
  if (!bindings) return std::unexpected(bindings.error());
  if (!std::ranges::contains(*bindings, kPreviousEnemy,
                             &EnemyGraphIdentity::enemy)) {
    return 0;
  }
  auto store = Content::DataStore::LoadResources(root);
  if (!store) return std::unexpected(store.error());
  return WithEnemyInputs<std::size_t>(
      **store, [&](const EnemySourceCollection& sources,
                   const EnemyGraphResources& resources) {
        return UpgradeGeneratedBindings(**store, sources, resources, *bindings);
      });
}
}  // namespace VS::Extract
