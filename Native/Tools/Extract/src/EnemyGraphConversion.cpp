#include "Extract/EnemyGraphConversion.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Content/EnemyCatalogLoading.hpp"
#include "Content/JsonText.hpp"
#include "Content/NativeText.hpp"
#include "Core/Sha256.hpp"
#include "Extract/ConversionManifestWriter.hpp"
#include "Extract/TextContribution.hpp"
#include "Platform/Paths.hpp"

namespace VS::Extract {
namespace {
using Texts = std::map<std::string, std::string, std::less<>>;
using Content::JsonDocument;
constexpr std::string_view kImportSchema = "vs.enemy-graph-import";

std::span<const std::byte> Bytes(std::string_view text) {
  return std::as_bytes(std::span(text));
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

std::expected<void, std::string> CheckSnapshot(
    const Content::DataStore& store,
    const Content::ConversionManifest& previous, const JsonDocument& snapshot,
    bool force) {
  const auto* old = previous.Find(Content::kEnemyCatalogOutputId);
  if (old == nullptr) return {};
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
    return valid;
  }
  if (auto valid = fields.Only(
          {"schema", "schema_version", "graph_sha256", "bindings_sha256"});
      !valid) {
    return valid;
  }
  for (const auto key : {"bindings_sha256", "graph_sha256"}) {
    auto hash = fields.String(key);
    if (!hash || !Content::IsLowercaseSha256(*hash)) {
      return std::unexpected(fields.Where(key) + ": invalid import hash");
    }
    if (*hash == snapshot.at(key).get_ref<const std::string&>()) continue;
    if (std::string_view(key) == "bindings_sha256") {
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
  return {};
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
    const Content::DataStore& store, const Texts& generated, bool force) {
  SelectedFiles files;
  for (const auto& [path, value] : generated) {
    auto old = ExistingText(store.Root(), path);
    if (!old) return std::unexpected(old.error());
    const bool retain = !force && old->has_value();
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
    std::span<const Content::SourceDependency> sources, bool force) {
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
  if (auto checked = CheckSnapshot(store, *previous, snapshot, force);
      !checked) {
    return std::unexpected(checked.error());
  }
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
  auto selected = SelectFiles(store, generated, force);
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

std::expected<TableConversionReport, std::string> ConvertEnemyGraph(
    const Content::DataStore& store, const EnemySourceCollection& sources,
    std::span<const EnemyGraphIdentity> identities,
    const EnemyGraphResources& resources, bool force) {
  auto graph = ImportEnemyGraph(sources, identities, resources);
  if (!graph) return std::unexpected(graph.error());
  auto dependencies =
      CollectEnemyGraphDependencies(store, sources, resources, *graph);
  if (!dependencies) return std::unexpected(dependencies.error());
  return Publish(store, *graph, *dependencies, force);
}
}  // namespace VS::Extract
